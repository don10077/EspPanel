#include "HaForecast.h"

#include <string.h>

namespace ha {
namespace {

HaForecast g_fc;

/// Мьютекс один на весь модуль: потокобезопасная инициализация (C++11).
SemaphoreHandle_t mx() {
  static SemaphoreHandle_t m = xSemaphoreCreateMutex();
  return m;
}

}  // namespace

HaForecast& forecast() { return g_fc; }

void HaForecast::setHourly(const FcItem* it, int n) {
  if (n < 0) n = 0;
  if (n > MAX_HOURS) n = MAX_HOURS;
  xSemaphoreTake(mx(), portMAX_DELAY);
  for (int i = 0; i < n; i++) _h[i] = it[i];
  _nh = n;
  _rev++;
  xSemaphoreGive(mx());
}

void HaForecast::setDaily(const FcItem* it, int n) {
  if (n < 0) n = 0;
  if (n > MAX_DAYS) n = MAX_DAYS;
  xSemaphoreTake(mx(), portMAX_DELAY);
  for (int i = 0; i < n; i++) _d[i] = it[i];
  _nd = n;
  _rev++;
  xSemaphoreGive(mx());
}

int HaForecast::hours(FcItem* out, int cap) {
  xSemaphoreTake(mx(), portMAX_DELAY);
  int n = _nh < cap ? _nh : cap;
  if (n < 0) n = 0;
  for (int i = 0; i < n; i++) out[i] = _h[i];
  xSemaphoreGive(mx());
  return n;
}

int HaForecast::days(FcItem* out, int cap) {
  xSemaphoreTake(mx(), portMAX_DELAY);
  int n = _nd < cap ? _nd : cap;
  if (n < 0) n = 0;
  for (int i = 0; i < n; i++) out[i] = _d[i];
  xSemaphoreGive(mx());
  return n;
}

uint32_t HaForecast::rev() {
  xSemaphoreTake(mx(), portMAX_DELAY);
  const uint32_t r = _rev;
  xSemaphoreGive(mx());
  return r;
}

}  // namespace ha
