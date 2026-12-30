/**
 * @file ha_cache.h
 * @brief Локальный кэш состояний сущностей Home Assistant.
 *
 * Главная идея скорости интерфейса: UI никогда не ждёт сеть. Он читает
 * состояние из этого кэша, а фоновая задача HA-клиента его обновляет.
 * Каждое изменение увеличивает счётчик rev — UI перерисовывает только
 * те виджеты, у которых rev изменился.
 */
#pragma once

#include <Arduino.h>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <math.h>

/** Режимы climate в виде битовой маски (EntityState::modes). */
namespace hvac {
constexpr uint8_t Off = 1 << 0;   ///< off
constexpr uint8_t Heat = 1 << 1;  ///< heat
constexpr uint8_t Auto = 1 << 2;  ///< auto
constexpr uint8_t Eco = 1 << 3;   ///< eco
}  // namespace hvac

/** Состояние одной сущности (только то, что нужно интерфейсу). */
struct EntityState {
  /// entity_id, например "light.living_main". 64 байта: в доме есть id длиной
  /// под 60 символов (binary_sensor.kukhnia_sistema_otopleniia_termostat_spalnia),
  /// а с 48 они молча отбрасывались и настройки «не сохранялись».
  char id[64] = {0};
  char state[24] = "unknown"; ///< "on"/"off"/"23.4"/"heat"/"unavailable"
  int16_t brightness = -1;    ///< 0..255, -1 — атрибута нет (или свет выключен)
  float curTemp = NAN;        ///< climate: current_temperature
  float setTemp = NAN;        ///< climate: temperature (уставка)
  char unit[8] = {0};         ///< unit_of_measurement датчика
  uint8_t modes = 0;          ///< climate: маска hvac::Off|Heat|Auto|Eco из hvac_modes
  char action[12] = {0};      ///< climate: hvac_action — "heating"/"idle"/...
  int16_t battery = -1;       ///< vacuum: battery_level 0..100, -1 — атрибута нет
  uint32_t rev = 0;           ///< растёт при каждом реальном изменении
};

/** Потокобезопасный массив сущностей фиксированного размера. */
class HaCache {
 public:
  static constexpr int MAX = 96;

  /**
   * @brief Регистрирует сущность (вызывать до старта HA-клиента).
   * @return Индекс в кэше; для повторного id возвращается прежний индекс.
   */
  int add(const char* id) {
    if (!_mx) _mx = xSemaphoreCreateMutex();
    int i = find(id);
    if (i >= 0) return i;
    if (_n >= MAX) {
      // Молча отбрасывать нельзя: сущность «не работает», а причина не видна
      Serial.printf("[ha] cache full (%d): %s не добавлена\n", MAX, id);
      return -1;
    }
    strlcpy(_e[_n].id, id, sizeof(_e[_n].id));
    return _n++;
  }

  /** Индекс по entity_id или -1. */
  int find(const char* id) const {
    for (int i = 0; i < _n; i++)
      if (strcmp(_e[i].id, id) == 0) return i;
    return -1;
  }

  int count() const { return _n; }
  const char* id(int i) const { return _e[i].id; }

  /** Копия состояния под мьютексом (безопасна для вызова из UI). */
  bool snapshot(int i, EntityState& out) {
    if (i < 0 || i >= _n) return false;
    xSemaphoreTake(_mx, portMAX_DELAY);
    out = _e[i];
    xSemaphoreGive(_mx);
    return true;
  }

  /**
   * @brief Изменяет сущность под мьютексом.
   * @param fn Функция-модификатор; возвращает true, если что-то изменила.
   */
  template <class F>
  void update(int i, F fn) {
    if (i < 0 || i >= _n) return;
    xSemaphoreTake(_mx, portMAX_DELAY);
    if (fn(_e[i])) {
      _e[i].rev++;
      _gen.fetch_add(1, std::memory_order_relaxed);
    }
    xSemaphoreGive(_mx);
  }

  /**
   * @brief Общий счётчик изменений всех сущностей.
   *
   * UI сравнивает его с запомненным значением на каждом проходе (одно чтение
   * без мьютекса) и пересобирает модель сразу, как только из HA что-то пришло, —
   * а не по таймеру раз в 300 мс.
   */
  uint32_t gen() const { return _gen.load(std::memory_order_relaxed); }

 private:
  EntityState _e[MAX];
  int _n = 0;
  SemaphoreHandle_t _mx = nullptr;
  std::atomic<uint32_t> _gen{0};  ///< растёт при любом изменении (см. gen())
};

/** Единственный экземпляр кэша. */
HaCache& haCache();
