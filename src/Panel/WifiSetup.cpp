#include "WifiSetup.h"

#include <WiFi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <algorithm>

namespace panel {
namespace wifisetup {

namespace {

nw::EventBus* g_bus = nullptr;
SemaphoreHandle_t g_mx = nullptr;

// Всё ниже защищено g_mx
Net g_nets[MaxNets];
int g_netCount = 0;
Status g_status;
bool g_reqScan = false;
bool g_reqConnect = false;
char g_reqSsid[33];
char g_reqPass[65];
uint32_t g_scanStartedMs = 0;
uint32_t g_lastPollMs = 0;

/// Скан мог молча не стартовать (WiFiManager занят подключением) — не ждём вечно.
constexpr uint32_t ScanTimeoutMs = 20000;
constexpr uint32_t PollMs = 1000;

struct Lock {
  Lock() { xSemaphoreTake(g_mx, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(g_mx); }
};

bool byRssiDesc(const Net& a, const Net& b) { return a.rssi > b.rssi; }

}  // namespace

void attach(nw::EventBus& bus) {
  g_bus = &bus;
  g_mx = xSemaphoreCreateMutex();

  // Эти обработчики выполняются в главном цикле (eventBus.loop())
  bus.subscribe(nw::EventType::ScanCompleted, [](const nw::Event& e) {
    Lock l;
    int n = 0;
    for (const nw::NetworkInfo& info : e.networks) {
      if (n >= MaxNets) break;
      if (info.ssid.length() == 0 || info.ssid.length() > 32) continue;  // скрытые не показываем
      bool dup = false;  // одна сеть на нескольких точках — берём первую (самую сильную после сортировки)
      for (int i = 0; i < n; i++)
        if (info.ssid == g_nets[i].ssid) { dup = true; break; }
      if (dup) continue;
      strlcpy(g_nets[n].ssid, info.ssid.c_str(), sizeof(g_nets[n].ssid));
      g_nets[n].rssi = (int8_t)info.rssi;
      g_nets[n].secure = info.encryption != WIFI_AUTH_OPEN;
      n++;
    }
    std::sort(g_nets, g_nets + n, byRssiDesc);
    g_netCount = n;
    g_status.scanning = false;
    g_status.scanRev++;
  });

  bus.subscribe(nw::EventType::WiFiConnected, [](const nw::Event&) {
    Lock l;
    g_status.attempt = Attempt::None;
  });
  bus.subscribe(nw::EventType::WiFiConnectFailed, [](const nw::Event&) {
    Lock l;
    if (g_status.attempt == Attempt::Connecting) g_status.attempt = Attempt::Failed;
  });
}

void pump() {
  if (!g_mx) return;
  bool scan = false, connect = false;
  char ssid[33], pass[65];
  {
    Lock l;
    scan = g_reqScan;
    g_reqScan = false;
    connect = g_reqConnect;
    g_reqConnect = false;
    if (connect) {
      strlcpy(ssid, g_reqSsid, sizeof(ssid));
      strlcpy(pass, g_reqPass, sizeof(pass));
      memset(g_reqPass, 0, sizeof(g_reqPass));  // пароль в памяти не держим
    }
    if (g_status.scanning && millis() - g_scanStartedMs > ScanTimeoutMs) g_status.scanning = false;
  }

  if (scan) g_bus->publish(nw::Event(nw::EventType::ScanRequested));
  if (connect) {
    // Порядок подписчиков в библиотеке: WiFiManager запоминает SSID/пароль,
    // затем ModeController переводит прибор в CONNECTING. Успешные данные
    // WiFiManager сохраняет в config.json сам.
    nw::Event ev(nw::EventType::WiFiConnectRequested);
    ev.ssid = ssid;
    ev.password = pass;
    g_bus->publish(std::move(ev));
    memset(pass, 0, sizeof(pass));
  }

  // Состояние соединения: опрашиваем раз в секунду, чтобы не дёргать драйвер
  const uint32_t now = millis();
  if (now - g_lastPollMs >= PollMs) {
    g_lastPollMs = now;
    const bool up = WiFi.status() == WL_CONNECTED;
    char curSsid[33] = {0}, curIp[16] = {0};
    if (up) {
      strlcpy(curSsid, WiFi.SSID().c_str(), sizeof(curSsid));
      strlcpy(curIp, WiFi.localIP().toString().c_str(), sizeof(curIp));
    }
    Lock l;
    g_status.connected = up;
    memcpy(g_status.ssid, curSsid, sizeof(g_status.ssid));
    memcpy(g_status.ip, curIp, sizeof(g_status.ip));
  }
}

void requestScan() {
  if (!g_mx) return;
  Lock l;
  g_reqScan = true;
  g_status.scanning = true;
  g_scanStartedMs = millis();
}

void requestConnect(const char* ssid, const char* password) {
  if (!g_mx || !ssid || !*ssid) return;
  Lock l;
  strlcpy(g_reqSsid, ssid, sizeof(g_reqSsid));
  strlcpy(g_reqPass, password ? password : "", sizeof(g_reqPass));
  g_reqConnect = true;
  g_status.attempt = Attempt::Connecting;
}

Status status() {
  if (!g_mx) return Status();
  Lock l;
  return g_status;
}

int networks(Net* out, int max) {
  if (!g_mx) return 0;
  Lock l;
  const int n = g_netCount < max ? g_netCount : max;
  for (int i = 0; i < n; i++) out[i] = g_nets[i];
  return n;
}

}  // namespace wifisetup
}  // namespace panel
