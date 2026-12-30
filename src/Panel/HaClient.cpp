#include "HaClient.h"

#include <ArduinoJson.h>
#include <WebSocketsClient.h>
#include <WiFi.h>
#include <freertos/queue.h>

#include "HaCache.h"
#include "HaForecast.h"

// Единственный кэш состояний (объявлен в HaCache.h)
static HaCache g_cache;
HaCache& haCache() { return g_cache; }

namespace ha {
namespace {

/// Вид команды, уходящей в HA.
enum CmdKind : uint8_t {
  CmdToggle, CmdBrightness, CmdTemp, CmdHvac, CmdVacuum, CmdPress, CmdTurnOn, CmdTurnOff, CmdSegments,
  CmdSelectNext
};

/// Команда из UI. Очередь копирует структуры, поэтому только простые поля.
struct Cmd {
  uint8_t kind;
  int16_t idx;  ///< индекс сущности в кэше
  float val;
  uint8_t code;  ///< HvAC: бит hvac::*; Vac: порядковый Vac; CmdSegments: число id
  uint8_t seg[MaxSegments];  ///< CmdSegments: номера сегментов уборки
};

WebSocketsClient g_ws;
QueueHandle_t g_queue = nullptr;
volatile Link g_link = Link::Down;

String g_host;
uint16_t g_port = 8123;
String g_token;
bool g_wsStarted = false;
uint32_t g_msgId = 1;  ///< сквозной счётчик id сообщений HA
/// Сущностей в одной подписке subscribe_entities. Первый ответ подписки несёт
/// полные атрибуты всех её сущностей одним сообщением, а буфер WebSocket ограничен
/// WEBSOCKETS_MAX_DATA_SIZE: порциями каждое такое сообщение в разы меньше.
constexpr int SubChunk = 32;
uint32_t g_subIds[(HaCache::MAX + SubChunk - 1) / SubChunk];  ///< id наших подписок
int g_subN = 0;                                               ///< сколько их сейчас
/// Пауза переподключения после неверного токена: иначе попытка каждые 3 с,
/// и HA с ip_ban_enabled блокирует адрес панели — даже после исправления токена.
constexpr uint32_t AuthRetryMs = 5u * 60u * 1000u;
uint32_t g_authRetryAt = 0;  ///< когда снова пробовать (millis), см. clientTask
bool g_dropLink = false;     ///< разорвать соединение после выхода из g_ws.loop()
uint32_t g_fcHourId = 0;  ///< id запроса hourly-прогноза (0 — не запрашивали)
uint32_t g_fcDayId = 0;   ///< id запроса daily-прогноза
JsonDocument g_filter; ///< фильтр ArduinoJson: оставляем только нужные поля
JsonDocument g_fcFilter;  ///< фильтр ответа weather.get_forecasts (только поля экрана «Погода»)

/// Команда, ждущая связи с HA (обрыв на пару секунд не должен терять нажатие).
struct Pending {
  Cmd c;
  uint32_t atMs;  ///< когда команда пришла из UI
};
/// Сколько команда может ждать связи. Дольше — выбрасываем: включить свет через
/// 10 минут после нажатия (когда Wi-Fi вернулся) хуже, чем не включить вовсе.
constexpr uint32_t CmdTtlMs = 3000;
constexpr int MaxPending = 16;
Pending g_pend[MaxPending];
int g_pendN = 0;

/// Добавляет в фильтр атрибуты, которые интересуют интерфейс.
void addAttrFilter(JsonObject attrs) {
  attrs["brightness"] = true;
  attrs["current_temperature"] = true;
  attrs["temperature"] = true;
  attrs["unit_of_measurement"] = true;
  attrs["hvac_modes"] = true;     ///< climate: список доступных режимов
  attrs["hvac_action"] = true;    ///< climate: греет/ждёт
  attrs["battery_level"] = true;  ///< vacuum: заряд в процентах
}

/// Фильтр отсекает всё лишнее ещё на разборе: события HA тяжёлые
/// (списки режимов, иконки, имена), а ESP32 нужны единицы полей.
void buildFilter() {
  g_filter["type"] = true;
  g_filter["id"] = true;
  // Первое событие после подписки: полные состояния в "a"
  JsonObject added = g_filter["event"]["a"]["*"].to<JsonObject>();
  added["s"] = true;
  addAttrFilter(added["a"].to<JsonObject>());
  // Дальнейшие события: изменения в "c" -> "+" (изменённые поля)
  JsonObject changed = g_filter["event"]["c"]["*"]["+"].to<JsonObject>();
  changed["s"] = true;
  addAttrFilter(changed["a"].to<JsonObject>());

  // Ответ прогноза: result.response.<entity>.forecast[] — только поля экрана «Погода».
  // Почасовой прогноз HA — десятки часов со всеми полями (ветер, давление, точка росы…);
  // без фильтра весь он разбирался в кучу.
  g_fcFilter["id"] = true;
  g_fcFilter["type"] = true;
  JsonObject item = g_fcFilter["result"]["response"]["*"]["forecast"][0].to<JsonObject>();
  item["datetime"] = true;
  item["temperature"] = true;
  item["templow"] = true;
  item["precipitation_probability"] = true;
  item["precipitation"] = true;
  item["condition"] = true;
}

void sendDoc(JsonDocument& d) {
  String s;
  serializeJson(d, s);
  g_ws.sendTXT(s);
}

void sendAuth() {
  JsonDocument d;
  d["type"] = "auth";
  d["access_token"] = g_token;
  sendDoc(d);
  g_link = Link::Auth;
}

/// Подписка на состояния только наших сущностей (а не всего дома), порциями по SubChunk.
void subscribe() {
  g_subN = 0;
  for (int from = 0; from < g_cache.count(); from += SubChunk) {
    JsonDocument d;
    const uint32_t id = ++g_msgId;
    g_subIds[g_subN++] = id;
    d["id"] = id;
    d["type"] = "subscribe_entities";
    JsonArray ids = d["entity_ids"].to<JsonArray>();
    for (int i = from; i < from + SubChunk && i < g_cache.count(); i++) ids.add(g_cache.id(i));
    sendDoc(d);
  }
}

/// Событие пришло по одной из наших подписок.
bool isOurSub(uint32_t id) {
  for (int k = 0; k < g_subN; k++)
    if (g_subIds[k] == id) return true;
  return false;
}

/// Индекс первой weather.* сущности в кэше (-1 — нет).
int weatherEntity() {
  for (int i = 0; i < g_cache.count(); i++)
    if (strncmp(g_cache.id(i), "weather.", 8) == 0) return i;
  return -1;
}

/// Запрашивает прогноз (hourly + daily) у weather.get_forecasts с ответом.
/// Ответы приходят на свои id и разбираются в parseForecast().
void requestForecasts() {
  const int i = weatherEntity();
  if (i < 0) return;
  const char* id = g_cache.id(i);
  const char* const types[2] = {"hourly", "daily"};
  uint32_t* const ids[2] = {&g_fcHourId, &g_fcDayId};
  for (int k = 0; k < 2; k++) {
    JsonDocument d;
    *ids[k] = ++g_msgId;
    d["id"] = *ids[k];
    d["type"] = "call_service";
    d["domain"] = "weather";
    d["service"] = "get_forecasts";
    d["service_data"]["type"] = types[k];
    d["target"]["entity_id"] = id;
    d["return_response"] = true;
    sendDoc(d);
  }
}

/// Ответ weather.get_forecasts: result.response.<entity>.forecast[].
/// Разбирается отдельно от подписки (свой фильтр не нужен: payload невелик).
void parseForecast(const uint8_t* payload, size_t len, bool daily) {
  JsonDocument doc;
  if (deserializeJson(doc, payload, len, DeserializationOption::Filter(g_fcFilter))) return;
  JsonObjectConst resp = doc["result"]["response"].as<JsonObjectConst>();
  if (resp.isNull()) {
    Serial.printf("[ha] forecast %s: нет result.response\n", daily ? "daily" : "hourly");
    return;
  }

  const int cap = daily ? HaForecast::MAX_DAYS : HaForecast::MAX_HOURS;
  static_assert(HaForecast::MAX_HOURS >= HaForecast::MAX_DAYS,
                "буфер в parseForecast рассчитан на большее из двух");
  for (JsonPairConst kv : resp) {
    JsonArrayConst fc = kv.value()["forecast"].as<JsonArrayConst>();
    if (fc.isNull()) continue;
    FcItem items[HaForecast::MAX_HOURS];  // вмещает и дни, и часы (часов больше — cap)
    int n = 0;
    for (JsonVariantConst v : fc) {
      if (n >= cap) break;
      FcItem& it = items[n];
      const char* dt = v["datetime"].as<const char*>();
      if (dt) strlcpy(it.time, dt, sizeof(it.time));
      if (!v["temperature"].isNull()) it.temp = v["temperature"].as<float>();
      if (daily && !v["templow"].isNull()) it.low = v["templow"].as<float>();
      if (!v["precipitation_probability"].isNull()) {
        int p = v["precipitation_probability"].as<int>();
        if (p < 0) p = 0;
        if (p > 100) p = 100;
        it.prob = (int8_t)p;
      }
      if (!v["precipitation"].isNull()) it.prec = v["precipitation"].as<float>();
      const char* c = v["condition"].as<const char*>();
      if (c) strlcpy(it.cond, c, sizeof(it.cond));
      n++;
    }
    if (daily) forecast().setDaily(items, n);
    else forecast().setHourly(items, n);
    Serial.printf("[ha] forecast %s: %d значений\n", daily ? "daily" : "hourly", n);
    return;  // в ответе одна сущность
  }
}

bool sameFloat(float a, float b) { return (isnan(a) && isnan(b)) || a == b; }

/// Список hvac_modes -> битовая маска hvac::Off|Heat|Auto|Eco.
uint8_t parseHvacModes(JsonArrayConst modes) {  uint8_t mask = 0;
  for (JsonVariantConst v : modes) {
    const char* m = v.as<const char*>();
    if (!m) continue;
    if (!strcmp(m, "off")) mask |= hvac::Off;
    else if (!strcmp(m, "heat")) mask |= hvac::Heat;
    else if (!strcmp(m, "auto")) mask |= hvac::Auto;
    else if (!strcmp(m, "eco")) mask |= hvac::Eco;
  }
  return mask;
}

/// Применяет к сущности состояние ("s") и атрибуты ("a") из события HA.
/// В диффах "c" атрибутов может быть только часть, поэтому обновляем лишь
/// то, что реально пришло.
void applyState(int idx, JsonVariantConst st) {
  const char* state = st["s"].as<const char*>();
  JsonObjectConst a = st["a"].as<JsonObjectConst>();

  g_cache.update(idx, [&](EntityState& e) -> bool {
    bool ch = false;
    if (state && strcmp(e.state, state) != 0) {
      strlcpy(e.state, state, sizeof(e.state));
      ch = true;
    }
    // containsKey устарел в ArduinoJson 7.4; isUnbound() — точный аналог:
    // ключ отсутствует ⇔ isUnbound(), а null (свет выключен) остаётся «есть ключ».
    if (!a["brightness"].isUnbound()) {
      int16_t b = a["brightness"].isNull() ? -1 : a["brightness"].as<int>();
      if (b != e.brightness) { e.brightness = b; ch = true; }
    }
    if (!a["current_temperature"].isUnbound()) {
      float v = a["current_temperature"].isNull() ? NAN : a["current_temperature"].as<float>();
      if (!sameFloat(v, e.curTemp)) { e.curTemp = v; ch = true; }
    }
    if (!a["temperature"].isUnbound()) {
      float v = a["temperature"].isNull() ? NAN : a["temperature"].as<float>();
      if (!sameFloat(v, e.setTemp)) { e.setTemp = v; ch = true; }
    }
    const char* unit = a["unit_of_measurement"].as<const char*>();
    if (unit && strcmp(e.unit, unit) != 0) {
      strlcpy(e.unit, unit, sizeof(e.unit));
      ch = true;
    }
    if (!a["hvac_modes"].isUnbound()) {
      uint8_t m = a["hvac_modes"].is<JsonArrayConst>()
                      ? parseHvacModes(a["hvac_modes"].as<JsonArrayConst>())
                      : 0;
      if (m != e.modes) { e.modes = m; ch = true; }
    }
    if (!a["hvac_action"].isUnbound()) {
      const char* act = a["hvac_action"].isNull() ? "" : a["hvac_action"].as<const char*>();
      act = act ? act : "";
      if (strcmp(e.action, act) != 0) { strlcpy(e.action, act, sizeof(e.action)); ch = true; }
    }
    if (!a["battery_level"].isUnbound()) {
      int16_t b = a["battery_level"].isNull() ? -1 : a["battery_level"].as<int>();
      if (b != e.battery) { e.battery = b; ch = true; }
    }
    return ch;
  });
}

/// Событие подписки: "a" — добавленные (полные) состояния, "c" — изменения.
void applyEvent(JsonVariantConst ev) {
  for (JsonPairConst kv : ev["a"].as<JsonObjectConst>()) {
    int i = g_cache.find(kv.key().c_str());
    if (i >= 0) applyState(i, kv.value());
  }
  for (JsonPairConst kv : ev["c"].as<JsonObjectConst>()) {
    int i = g_cache.find(kv.key().c_str());
    if (i < 0) continue;
    JsonVariantConst plus = kv.value()["+"];
    if (!plus.isNull()) applyState(i, plus);
  }
}

void onText(const uint8_t* payload, size_t len) {
  JsonDocument doc;
  DeserializationError err =
      deserializeJson(doc, payload, len, DeserializationOption::Filter(g_filter));
  if (err) {
    Serial.printf("[ha] json error: %s (len=%u)\n", err.c_str(), (unsigned)len);
    return;
  }
  const char* type = doc["type"] | "";
  if (strcmp(type, "auth_required") == 0) {
    sendAuth();
  } else if (strcmp(type, "auth_ok") == 0) {
    g_link = Link::Online;
    subscribe();
  } else if (strcmp(type, "auth_invalid") == 0) {
    // Неверный токен: видно в шапке, следующая попытка — через AuthRetryMs
    g_link = Link::Failed;
    g_authRetryAt = millis() + AuthRetryMs;
    g_dropLink = true;  // disconnect() — не изнутри колбэка библиотеки, а после loop()
    Serial.println("[ha] auth_invalid: проверьте токен, повтор через 5 мин");
  } else if (strcmp(type, "event") == 0) {
    if (isOurSub(doc["id"].as<uint32_t>())) applyEvent(doc["event"]);
  } else if (strcmp(type, "result") == 0) {
    // Ответ на запрос прогноза (фильтр event-ов его поля срезает — разбираем сырой JSON)
    const uint32_t id = doc["id"].as<uint32_t>();
    if (id && id == g_fcHourId) parseForecast(payload, len, false);
    else if (id && id == g_fcDayId) parseForecast(payload, len, true);
  }
}

void onWsEvent(WStype_t type, uint8_t* payload, size_t length) {
  switch (type) {
    case WStype_CONNECTED:
      g_link = Link::Auth;  // ждём auth_required от HA
      break;
    case WStype_DISCONNECTED:
    case WStype_ERROR:
      if (g_link != Link::Failed) g_link = Link::Down;
      break;
    case WStype_TEXT: {
      // Самое крупное сообщение — в лог: видно, сколько осталось до лимита буфера
      static size_t maxLen = 0;
      if (length > maxLen) {
        maxLen = length;
#ifdef WEBSOCKETS_MAX_DATA_SIZE
        if (length > (size_t)WEBSOCKETS_MAX_DATA_SIZE * 3 / 4)
          Serial.printf("[ha] WARNING: сообщение %u байт из %u — близко к лимиту буфера\n",
                        (unsigned)length, (unsigned)WEBSOCKETS_MAX_DATA_SIZE);
        else
#endif
          Serial.printf("[ha] max message %u bytes\n", (unsigned)length);
      }
      onText(payload, length);
      break;
    }
    default:
      break;
  }
}

/// Имя hvac-режима для climate.set_hvac_mode.
const char* hvacName(uint8_t bit) {
  switch (bit) {
    case hvac::Heat: return "heat";
    case hvac::Auto: return "auto";
    case hvac::Eco: return "eco";
    default: return "off";
  }
}

/// Имя сервиса vacuum.* по порядковому номеру Vac.
const char* vacName(uint8_t code) {
  switch (static_cast<Vac>(code)) {
    case Vac::Start: return "start";
    case Vac::Dock: return "return_to_base";
    case Vac::Pause: return "pause";
    default: return "stop";
  }
}

/// Отправляет команду управления; вызывается только из задачи клиента.
void sendCommand(const Cmd& c) {
  JsonDocument d;
  d["id"] = ++g_msgId;
  d["type"] = "call_service";
  switch (c.kind) {
    case CmdToggle:  // универсально для light/switch/fan/input_boolean
      d["domain"] = "homeassistant";
      d["service"] = "toggle";
      break;
    case CmdBrightness:
      d["domain"] = "light";
      d["service"] = "turn_on";
      d["service_data"]["brightness_pct"] = (int)c.val;
      break;
    case CmdTemp:
      d["domain"] = "climate";
      d["service"] = "set_temperature";
      d["service_data"]["temperature"] = c.val;
      break;
    case CmdHvac:
      d["domain"] = "climate";
      d["service"] = "set_hvac_mode";
      d["service_data"]["hvac_mode"] = hvacName(c.code);
      break;
    case CmdVacuum:
      d["domain"] = "vacuum";
      d["service"] = vacName(c.code);
      break;
    case CmdPress:
      d["domain"] = "button";
      d["service"] = "press";
      break;
    case CmdTurnOn:  // scene/script: toggle у них нет
      d["domain"] = "homeassistant";
      d["service"] = "turn_on";
      break;
    case CmdTurnOff:  // явное выключение (закрыть кран): toggle по устаревшему состоянию опасен
      d["domain"] = "homeassistant";
      d["service"] = "turn_off";
      break;
    case CmdSelectNext:  // режим котла: следующий вариант select по кругу
      d["domain"] = "select";
      d["service"] = "select_next";
      d["service_data"]["cycle"] = true;
      break;
    case CmdSegments: {  // Roborock: уборка нескольких комнат одной командой
      d["domain"] = "vacuum";
      d["service"] = "send_command";
      d["service_data"]["command"] = "app_segment_clean";
      JsonArray p = d["service_data"]["params"].to<JsonArray>();
      for (int k = 0; k < c.code && k < MaxSegments; k++) p.add(c.seg[k]);
      break;
    }
  }
  d["target"]["entity_id"] = g_cache.id(c.idx);
  sendDoc(d);
}

void enqueue(uint8_t kind, int idx, float val, uint8_t code = 0) {
  if (!g_queue || idx < 0) return;
  Cmd c = {kind, (int16_t)idx, val, code, {0}};
  xQueueSend(g_queue, &c, 0);  // очередь полна — команда теряется, UI не блокируем
}

/**
 * @brief Забирает команды из очереди UI и отправляет их, когда связь есть.
 *
 * Раньше при связи не Online команда молча выбрасывалась, а пока Wi-Fi не было,
 * очередь вообще не читалась: команды копились и уходили разом после
 * переподключения — через сколько угодно минут. Теперь очередь читается всегда,
 * команда ждёт связи не дольше CmdTtlMs, а потом выбрасывается.
 */
void pumpCommands() {
  const uint32_t now = millis();
  Cmd c;
  while (xQueueReceive(g_queue, &c, 0) == pdTRUE) {
    if (g_pendN == MaxPending) {  // переполнение: самую старую — вон
      memmove(&g_pend[0], &g_pend[1], sizeof(Pending) * (MaxPending - 1));
      g_pendN--;
    }
    g_pend[g_pendN++] = Pending{c, now};
  }
  if (g_pendN == 0) return;
  const bool online = (g_link == Link::Online) && WiFi.status() == WL_CONNECTED;
  int keep = 0;
  for (int k = 0; k < g_pendN; k++) {
    if (now - g_pend[k].atMs > CmdTtlMs) continue;  // устарела
    if (online) sendCommand(g_pend[k].c);
    else g_pend[keep++] = g_pend[k];
  }
  g_pendN = online ? 0 : keep;
}

/// Фоновая задача: сеть и разбор JSON живут здесь, а не в потоке интерфейса.
void clientTask(void*) {
  uint32_t lastFc = 0;  ///< время последнего запроса прогноза (0 — ещё не было)
  for (;;) {
    if (WiFi.status() == WL_CONNECTED) {
      if (!g_wsStarted) {
        g_ws.begin(g_host.c_str(), g_port, "/api/websocket");
        g_ws.onEvent(onWsEvent);
        g_ws.setReconnectInterval(3000);
        g_ws.enableHeartbeat(15000, 3000, 2);  // ping/pong, чтобы замечать обрыв
        g_wsStarted = true;
      }
      // После auth_invalid клиент молчит до g_authRetryAt (сравнение без сбоя
      // при переполнении millis); потом loop() сам переподключится
      const bool authPause =
          (g_link == Link::Failed) && (int32_t)(millis() - g_authRetryAt) < 0;
      if (!authPause) g_ws.loop();
      if (g_dropLink) {
        g_dropLink = false;
        g_ws.disconnect();
      }
      // Прогноз погоды: сразу после подключения и далее раз в 30 минут
      if (g_link == Link::Online) {
        const uint32_t now = millis();
        if (lastFc == 0 || now - lastFc >= 30u * 60u * 1000u) {
          lastFc = now;
          requestForecasts();
        }
      } else {
        lastFc = 0;  // связь пропала: после переподключения прогноз берём сразу
      }
    } else if (g_link != Link::Failed) {
      g_link = Link::Down;
      lastFc = 0;
    }
    pumpCommands();
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

}  // namespace

void begin(const char* host, uint16_t port, const char* token) {
  if (!host || !*host) return;  // HA не настроен: панель работает автономно
  g_host = host;
  g_port = port;
  g_token = token ? token : "";
  buildFilter();
  g_queue = xQueueCreate(16, sizeof(Cmd));
  // Ядро 0 вместе с Wi-Fi; интерфейс сидит на ядре 1 и сети не ждёт
  xTaskCreatePinnedToCore(clientTask, "ha", 10240, nullptr, 1, nullptr, 0);
}

Link link() { return g_link; }

void toggle(int idx) { enqueue(CmdToggle, idx, 0); }
void setBrightness(int idx, int pct) { enqueue(CmdBrightness, idx, (float)pct); }
void setTemperature(int idx, float t) { enqueue(CmdTemp, idx, t); }
void setHvacMode(int idx, uint8_t modeBit) { enqueue(CmdHvac, idx, 0, modeBit); }
void vacuumCmd(int idx, Vac cmd) { enqueue(CmdVacuum, idx, 0, static_cast<uint8_t>(cmd)); }
void press(int idx) { enqueue(CmdPress, idx, 0); }
void turnOn(int idx) { enqueue(CmdTurnOn, idx, 0); }
void turnOff(int idx) { enqueue(CmdTurnOff, idx, 0); }
void selectNext(int idx) { enqueue(CmdSelectNext, idx, 0); }

void vacuumSegments(int idx, const uint8_t* ids, int n) {
  if (!g_queue || idx < 0 || !ids || n <= 0) return;
  if (n > MaxSegments) n = MaxSegments;
  Cmd c = {CmdSegments, (int16_t)idx, 0, (uint8_t)n, {0}};
  for (int k = 0; k < n; k++) c.seg[k] = ids[k];
  xQueueSend(g_queue, &c, 0);
}

}  // namespace ha
