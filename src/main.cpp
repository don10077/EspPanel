#include <Arduino.h>
#include <ArduinoOTA.h>
#include <LittleFS.h>
#include <esp_log.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <lvgl.h>

#include <NetworkLib.h>
using namespace nw;

#include "Version.h"
#include "Panel/Display.h"
#include "Panel/HaClient.h"
#include "Panel/PanelConfig.h"
#include "Panel/PanelMqtt.h"
#include "Panel/PanelWeb.h"
#include "Panel/Thermostat.h"
#include "Panel/Ui.h"
#include "Panel/UiModel.h"
#include "Panel/UiShade.h"
#include "Panel/WifiSetup.h"

// Сторожевой таймер для главного цикла (NetworkLib, OTA). Как в IRBlaster:
// самая длинная законная пауза — запись в сокет; OTA кормит таймер в onProgress.
static constexpr uint32_t WdtTimeoutSec = 20;

// ── Сервисы NetworkLib: состав как у остальных приборов ──
EventBus eventBus;
LogManager& logManager = LogManager::getInstance();
ConfigManager configManager(logManager, &eventBus);
WiFiManager wifiManager(eventBus, configManager, logManager);
APManager apManager(eventBus, logManager);
FTPManager ftpManager(configManager, logManager);
PanelMqttManager mqttManager(configManager, logManager);  // + термостат (как Beok)
PanelWebServerManager webServerManager(eventBus, configManager, logManager, apManager);
ModeController modeController(eventBus, configManager, logManager);
NTPManager ntpManager(configManager, logManager);
ServiceManager serviceManager(eventBus, logManager, configManager, ftpManager, ntpManager,
                              &mqttManager);

static panel::PanelCfg g_panelCfg;

/**
 * @brief Задача интерфейса: весь LVGL живёт здесь.
 *
 * Отдельная задача — ключ к плавности: главный цикл (loop) занят NetworkLib,
 * а MQTT/FTP/веб иногда блокируют его на секунды. Интерфейс от этого не зависит.
 */
static void uiTask(void*) {
  if (!panel::display::begin()) {
    ESP_LOGE("ui", "display init failed");
    vTaskDelete(nullptr);
    return;
  }
  panel::ui::begin(g_panelCfg);
  lv_timer_handler();                // первый кадр до включения подсветки
  panel::display::setBacklight(255);
  ESP_LOGI("ui", "backlight on");
  panel::display::debugProbe();  // пусто без -DPANEL_DISPLAY_SELFTEST
  // Под сторожевым таймером: зависший LVGL перезагрузит панель, а не оставит
  // замёрзший экран. Добавляем после begin() — построение экранов долгое.
  esp_task_wdt_add(nullptr);

  bool screenOff = false;
  for (;;) {
    esp_task_wdt_reset();
    if (!panel::thermostat::panelEnabled()) {
      if (!screenOff) panel::display::setBacklight(0);
      screenOff = true;
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }
    if (screenOff) {
      lv_disp_trig_activity(nullptr);
      panel::display::setBacklight(255 * panel::ui::g_model.shade.brightness / 100);
      screenOff = false;
    }
    panel::ui::tick();
    const int64_t t0 = esp_timer_get_time();
    uint32_t wait = lv_timer_handler();
    panel::display::perfAccount((uint32_t)(esp_timer_get_time() - t0));  // пусто без PANEL_PERF_LOG
    if (wait < 2) wait = 2;  // при прокрутке кадр идёт сразу за кадром; 2 мс — отдать ядро loop()
    // В дежурке экран обновляется редко: дольше спим — вебу больше ядра.
    const uint32_t capMs = panel::ui::shade::isDimmed() ? 100 : 30;
    if (wait > capMs) wait = capMs;
    vTaskDelay(pdMS_TO_TICKS(wait));
  }
}

void setup() {
  // Пауза для стабилизации питания (спасает Wi-Fi) и защита от зависания USB-CDC
  delay(1000);
  Serial.begin(115200);
  // Ждём монитор порта недолго: без подключённого ПК USB-CDC «не готов» никогда,
  // и раньше каждый старт панели терял на этом целую секунду
  for (uint32_t waited = 0; !Serial && waited < 300; waited += 10) delay(10);

  esp_reset_reason_t resetReason = esp_reset_reason();
  if (resetReason == ESP_RST_PANIC || resetReason == ESP_RST_INT_WDT ||
      resetReason == ESP_RST_TASK_WDT || resetReason == ESP_RST_WDT) {
    Serial.printf("\n*** Last boot: crash/reset (reason: %d) ***\n", (int)resetReason);
    Serial.flush();
  }

  disableLoopWDT();
  esp_task_wdt_init(WdtTimeoutSec, true);
  esp_task_wdt_add(NULL);

  esp_log_level_set("esp32-hal-cpu", ESP_LOG_NONE);
  esp_log_level_set("timer_group", ESP_LOG_NONE);
  esp_log_level_set("Parsing", ESP_LOG_WARN);
  esp_log_level_set("WebServer", ESP_LOG_WARN);

  esp_task_wdt_reset();

  if (!configManager.begin()) {
    logManager.error("main", "ConfigManager begin() failed");
  }
  logManager.setDebug(configManager.system().debugLog);
  esp_task_wdt_reset();

  // Конфиг панели (/panel.json) -> кэш сущностей -> интерфейс стартует сразу,
  // не дожидаясь Wi-Fi: на экране видно, что панель жива.
  // Термостат — первым из прикладного: реле сразу выключено, регулятор
  // работает в своей задаче и не зависит ни от Wi-Fi, ни от HA, ни от UI.
  panel::thermostat::begin();
  esp_task_wdt_reset();

  panel::load(g_panelCfg);
  panel::registerEntities(g_panelCfg);
  // Ядро 1 с loop(); приоритет выше, чтобы блокировки NetworkLib не тормозили кадры.
  // В дежурном режиме (экран приглушён) приоритет падает до 1 — см. UiShade.cpp.
  xTaskCreatePinnedToCore(uiTask, "ui", 16384, nullptr, 2, nullptr, 1);

  eventBus.subscribe(EventType::ModeChanged, [](const Event& e) {
    ESP_LOGE("EVENT", "Mode: %s", systemModeToString(e.mode));
    if (e.mode == SystemMode::AP_MODE) {
      esp_task_wdt_reset();
      WiFi.setSleep(false);
      esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);
      delay(300);
      esp_task_wdt_reset();
    }
  });
  eventBus.subscribe(EventType::WiFiConnected, [](const Event&) {
    // Питание от сети: modem sleep только добавляет задержки WebSocket и тача
    WiFi.setSleep(false);
    ESP_LOGE("EVENT", "WiFi connected. IP: %s", WiFi.localIP().toString().c_str());
  });
  eventBus.subscribe(EventType::WiFiDisconnected,
                     [](const Event&) { ESP_LOGE("EVENT", "WiFi disconnected"); });

  panel::wifisetup::attach(eventBus);  // до wifiManager.begin(): ловим результаты скана
  wifiManager.begin();
  apManager.begin();
  webServerManager.setServices(&mqttManager, &ntpManager, &ftpManager);
  webServerManager.begin();
  serviceManager.begin();
  modeController.begin();

  // Клиент HA ждёт Wi-Fi сам (в своей задаче) и переподключается при обрыве
  ha::begin(g_panelCfg.ha.host.c_str(), g_panelCfg.ha.port, g_panelCfg.ha.token.c_str());

  ArduinoOTA.setHostname(configManager.wifi().hostname.c_str());
  if (configManager.ota().password.length() > 0) {
    ArduinoOTA.setPassword(configManager.ota().password.c_str());
  } else {
    logManager.warn("OTA", "No password set, update port is open");
  }
  ArduinoOTA.onStart([]() { logManager.info("OTA", "Update started"); });
  ArduinoOTA.onEnd([]() { logManager.info("OTA", "Update completed"); });
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    esp_task_wdt_reset();  // handle() не возвращает управление до конца прошивки
    (void)progress;
    (void)total;
  });
  ArduinoOTA.onError([](ota_error_t error) { logManager.error("OTA", "Error #" + String(error)); });
  ArduinoOTA.begin();

  logManager.info("main", "Panel boot complete v" FW_VERSION);
  eventBus.publish(Event{EventType::Start});
}

void loop() {
  static uint32_t lastWdtFeed = 0;
  if (millis() - lastWdtFeed > 1000) {
    esp_task_wdt_reset();
    lastWdtFeed = millis();
  }

  ArduinoOTA.handle();
  eventBus.loop();
  panel::wifisetup::pump();  // запросы экрана Wi-Fi -> события NetworkLib
  modeController.loop();
  wifiManager.loop();
  apManager.loop();
  webServerManager.loop();
  serviceManager.loop();
  // Отдать ядро: без паузы loop() крутится непрерывно, UI получает ядро только
  // в свои паузы, а в дежурке (тот же приоритет 1) делит его поровну с пустыми
  // проходами; IDLE ядра 1 не запускается вовсе. 1 мс вебу и MQTT незаметна.
  vTaskDelay(1);
}
