/**
 * @file WifiSetup.h
 * @brief Мост между экраном настройки Wi-Fi (задача UI) и NetworkLib (главный цикл).
 *
 * EventBus библиотеки рассчитан на вызовы из одного потока — главного цикла,
 * а интерфейс живёт в своей задаче. Поэтому экран ничего не публикует сам:
 * он кладёт запрос в «ящик», а pump() в loop() превращает его в событие.
 * Результаты скана и состояние подключения идут обратно тем же путём.
 */
#pragma once

#include <Arduino.h>
#include <System/EventBus.h>

namespace panel {
namespace wifisetup {

/** Сеть из результатов скана. */
struct Net {
  char ssid[33];
  int8_t rssi;
  bool secure;  ///< false — открытая сеть, пароль не нужен
};

/** Итог последней попытки подключения, начатой с экрана. */
enum class Attempt : uint8_t { None, Connecting, Failed };

/** Снимок состояния для интерфейса. */
struct Status {
  bool connected = false;
  char ssid[33] = {0};
  char ip[16] = {0};
  bool scanning = false;
  Attempt attempt = Attempt::None;
  uint32_t scanRev = 0;  ///< растёт при каждом новом списке сетей
};

constexpr int MaxNets = 20;

/** Подписывается на события NetworkLib. Вызывать в setup() до wifiManager.begin(). */
void attach(nw::EventBus& bus);

/** Вызывать в loop(): публикует запросы экрана и обновляет статус. */
void pump();

// ── Вызываются из задачи интерфейса ──
void requestScan();
void requestConnect(const char* ssid, const char* password);
Status status();
/** Копирует список сетей (по убыванию уровня сигнала); возвращает их число. */
int networks(Net* out, int max);

}  // namespace wifisetup
}  // namespace panel
