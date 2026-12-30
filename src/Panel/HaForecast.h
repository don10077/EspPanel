/**
 * @file HaForecast.h
 * @brief Кэш прогноза погоды (часы + дни) из weather.get_forecasts.
 *
 * Заполняется задачей HA-клиента при ответе на weather.get_forecasts
 * (hourly/daily, return_response), читается интерфейсом под мьютексом —
 * по той же схеме, что и HaCache состояний: UI никогда не ждёт сеть.
 */
#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <math.h>

namespace ha {

/** Одна точка прогноза: час или день. */
struct FcItem {
  char time[20] = {0};  ///< ISO-время HA (datetime): "2026-10-16T13:00:00+00:00" / "2026-10-16"
  float temp = NAN;     ///< час: температура; день: дневной максимум
  float low = NAN;      ///< день: ночной минимум (NAN — нет данных)
  int8_t prob = -1;     ///< вероятность осадков, %, -1 — интеграция не отдаёт
  float prec = -1;      ///< осадки, мм (hourly/daily), -1 — нет данных
  char cond[16] = {0};  ///< состояние HA (sunny, rainy, snowy-rainy …)
};

/** Потокобезопасный кэш прогноза (единственный экземпляр — forecast()). */
class HaForecast {
 public:
  static constexpr int MAX_HOURS = 8;  ///< сколько часов показывает экран
  static constexpr int MAX_DAYS = 7;   ///< сколько дней показывает экран

  /** Заменяет часовой прогноз (n обрезается до MAX_HOURS). */
  void setHourly(const FcItem* it, int n);

  /** Заменяет дневной прогноз (n обрезается до MAX_DAYS). */
  void setDaily(const FcItem* it, int n);

  /** Копирует часовой прогноз в out (не больше cap); возвращает число точек. */
  int hours(FcItem* out, int cap);

  /** Копирует дневной прогноз в out (не больше cap); возвращает число точек. */
  int days(FcItem* out, int cap);

  /** Версия: растёт при обновлении (UI сравнивает и перерисовывает). */
  uint32_t rev();

 private:
  FcItem _h[MAX_HOURS];
  FcItem _d[MAX_DAYS];
  int _nh = 0;
  int _nd = 0;
  uint32_t _rev = 0;
};

/** Единственный экземпляр кэша прогноза. */
HaForecast& forecast();

}  // namespace ha
