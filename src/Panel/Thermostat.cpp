#include "Thermostat.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <esp_task_wdt.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <time.h>

#include "Sht41.h"

namespace panel {
namespace thermostat {

namespace {

// ── Железо ──
constexpr int RelayPin = 40;  ///< H1: реле нагрева (HIGH = греть)

// ── Константы логики (значения из Beok drv_thermostat.c) ──
constexpr int16_t HardMin10 = 50;          ///< 5.0 °C — абсолютный предел для любых уставок
constexpr int16_t HardMax10 = 450;         ///< 45.0 °C
constexpr int RelayReassertSec = 30;       ///< переподтверждение выхода реле
constexpr int TempStaleSec = 180;          ///< нет свежего замера дольше — нагрев выключить
constexpr int SaveDelaySec = 5;            ///< серия изменений -> одна запись на флеш
constexpr int16_t OffsetLimit10 = 50;      ///< поправка датчика не больше ±5.0 °C
constexpr int16_t HistEmpty = INT16_MIN;
constexpr int InvalidateAfterFails = 3;    ///< подряд неудачных чтений -> «датчик неисправен»
constexpr int RecoverAfterFails = 10;      ///< подряд неудачных чтений -> перезапуск шины
/// Правдоподобный диапазон SHT41 в комнате. CRC ловит ошибки передачи, но не
/// неисправный или перегретый датчик: вне диапазона замер считается неудачным.
constexpr float SensorMinC = -20.0f;
constexpr float SensorMaxC = 70.0f;

const char* const CfgPath = "/thermostat.json";
const char* const CfgTmpPath = "/thermostat.tmp";

/// Всё, что сохраняется на флеш: настройки + режим и ручная уставка.
struct Persist {
  Settings s;
  Mode mode = Mode::Auto;
  Mode lastMode = Mode::Manual;  ///< куда вернуться из «Выкл»
  int16_t manualTemp10 = 230;
};

// ── Состояние (под мьютексом g_mx) ──
SemaphoreHandle_t g_mx = nullptr;
Persist g_p;
Mode g_ecoReturnMode = Mode::Auto;  ///< куда выходить из Эко (только RAM, как в Beok)

int16_t g_cur10 = 0;          ///< последняя температура с поправкой
int16_t g_rh10 = 0;           ///< влажность в 0.1 %
bool g_tempValid = false;
int32_t g_lastTempUpdateSec = -100000;

bool g_relayOn = false;       ///< чего хочет регулятор
int g_relayHw = -1;           ///< что реально выставлено на пине, -1 = неизвестно
int g_relayReassertIn = 0;
/// Сколько секунд подряд регулятор хочет сменить состояние реле. Реле
/// переключается, когда счёт дойдёт до «Паузы реле» (relayMinIntervalSec).
int g_holdSec = 0;

bool g_dirty = false;
uint32_t g_cfgGen = 0;        ///< поколение настроек (см. сохранение)
int g_saveCountdown = 0;

uint32_t g_rev = 0;

int16_t g_histT10[HistorySlots];
uint8_t g_histHeat[(HistorySlots + 7) / 8];
int g_histSlot = -1;
int32_t g_histSum = 0;
int32_t g_histCount = 0;

volatile bool g_serviceReq = false;   ///< запрос сервисного режима (из UI)
bool g_service = false;               ///< применённое состояние (задача термостата)

int32_t g_seconds = 0;                ///< секунды с запуска задачи

/// RAII-захват мьютекса.
struct Lock {
  Lock() { xSemaphoreTake(g_mx, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(g_mx); }
  Lock(const Lock&) = delete;
  Lock& operator=(const Lock&) = delete;
};

// ── Вспомогательные ──

int16_t clamp10(int v, int lo, int hi) { return (int16_t)(v < lo ? lo : (v > hi ? hi : v)); }

/// float -> 0.1 °C без UB на NaN/больших значениях (значение может прийти из сети).
int16_t toTemp10(float c) {
  if (!(c == c)) c = 0.0f;  // NaN
  if (c > 1000.0f) c = 1000.0f;
  if (c < -1000.0f) c = -1000.0f;
  return (int16_t)((c >= 0.0f) ? (c * 10.0f + 0.5f) : (c * 10.0f - 0.5f));
}

int16_t sanitize10(int16_t v, int16_t def) { return (v < HardMin10 || v > HardMax10) ? def : v; }

/// Настройки изменились: запись на флеш через SaveDelaySec, серия — одной записью.
void markDirty() {
  g_cfgGen++;
  g_dirty = true;
  g_saveCountdown = SaveDelaySec;
  g_rev++;
}

/// Значения по умолчанию — как в Beok (типовая программа штатной прошивки).
void resetDefaults(Persist& p) {
  p = Persist{};
  Settings& s = p.s;
  const Period wd[WeekdayPeriods] = {{6, 0, 200}, {8, 0, 150}, {11, 30, 150},
                                     {13, 30, 150}, {17, 0, 220}, {22, 0, 150}};
  const Period we[WeekendPeriods] = {{8, 0, 220}, {23, 0, 150}};
  for (int i = 0; i < WeekdayPeriods; i++) s.weekday[i] = wd[i];
  for (int i = 0; i < WeekendPeriods; i++) s.weekend[i] = we[i];
}

/// Приводит всё к допустимым значениям (Beok Thermostat_SanitizeConfig).
void sanitize(Persist& p) {
  Settings& s = p.s;
  if (p.mode != Mode::Off && p.mode != Mode::Manual && p.mode != Mode::Auto && p.mode != Mode::Eco)
    p.mode = Mode::Auto;
  if (p.lastMode != Mode::Manual && p.lastMode != Mode::Auto && p.lastMode != Mode::Eco)
    p.lastMode = Mode::Manual;
  if ((uint8_t)s.weekType > (uint8_t)WeekType::W7) s.weekType = WeekType::W5_2;

  s.minTemp10 = sanitize10(s.minTemp10, 50);
  s.maxTemp10 = sanitize10(s.maxTemp10, 350);
  if (s.minTemp10 >= s.maxTemp10) {
    s.minTemp10 = 50;
    s.maxTemp10 = 350;
  }
  p.manualTemp10 = clamp10(sanitize10(p.manualTemp10, 230), s.minTemp10, s.maxTemp10);
  s.ecoTemp10 = sanitize10(s.ecoTemp10, 180);
  if (s.hysteresis10 < 1 || s.hysteresis10 > 50) s.hysteresis10 = 5;
  if (s.relayMinIntervalSec > 3600) s.relayMinIntervalSec = 60;
  s.tempOffset10 = clamp10(s.tempOffset10, -OffsetLimit10, OffsetLimit10);
  for (int i = 0; i < WeekdayPeriods + WeekendPeriods; i++) {
    Period& pr = (i < WeekdayPeriods) ? s.weekday[i] : s.weekend[i - WeekdayPeriods];
    if (pr.hour > 23 || pr.minute > 59) pr.hour = pr.minute = 0;
    pr.temp10 = sanitize10(pr.temp10, 150);
  }
}

// ── Режим как строка (файл настроек) ──

const char* modeName(Mode m) {
  switch (m) {
    case Mode::Off: return "off";
    case Mode::Manual: return "manual";
    case Mode::Eco: return "eco";
    default: return "auto";
  }
}

Mode modeFromName(const char* n, Mode def) {
  if (!n) return def;
  if (!strcmp(n, "off")) return Mode::Off;
  if (!strcmp(n, "manual")) return Mode::Manual;
  if (!strcmp(n, "auto")) return Mode::Auto;
  if (!strcmp(n, "eco")) return Mode::Eco;
  return def;
}

// ── Сохранение / загрузка (JSON, как /panel.json) ──

void toJson(const Persist& p, JsonDocument& doc) {
  const Settings& s = p.s;
  // «Выкл» действует до перезапуска. На следующий старт сохраняем рабочий режим.
  doc["mode"] = modeName(p.mode == Mode::Off ? p.lastMode : p.mode);
  doc["lastMode"] = modeName(p.lastMode);
  doc["manual10"] = p.manualTemp10;
  doc["eco10"] = s.ecoTemp10;
  doc["hyst10"] = s.hysteresis10;
  doc["min10"] = s.minTemp10;
  doc["max10"] = s.maxTemp10;
  doc["relayMinSec"] = s.relayMinIntervalSec;
  doc["offset10"] = s.tempOffset10;
  doc["childLock"] = s.childLock;
  doc["week"] = (uint8_t)s.weekType;
  JsonArray wd = doc["weekday"].to<JsonArray>();
  for (const Period& pr : s.weekday) {
    JsonArray a = wd.add<JsonArray>();
    a.add(pr.hour);
    a.add(pr.minute);
    a.add(pr.temp10);
  }
  JsonArray we = doc["weekend"].to<JsonArray>();
  for (const Period& pr : s.weekend) {
    JsonArray a = we.add<JsonArray>();
    a.add(pr.hour);
    a.add(pr.minute);
    a.add(pr.temp10);
  }
}

/// Период из массива [час, минута, temp10]; кривые значения поправит sanitize().
Period periodFromJson(JsonVariantConst v) {
  Period p;
  p.hour = (uint8_t)(v[0] | 0);
  p.minute = (uint8_t)(v[1] | 0);
  p.temp10 = (int16_t)(v[2] | 150);
  return p;
}

void fromJson(JsonVariantConst d, Persist& p) {
  Settings& s = p.s;
  p.mode = modeFromName(d["mode"] | "", p.mode);
  p.lastMode = modeFromName(d["lastMode"] | "", p.lastMode);
  p.manualTemp10 = d["manual10"] | p.manualTemp10;
  s.ecoTemp10 = d["eco10"] | s.ecoTemp10;
  s.hysteresis10 = d["hyst10"] | s.hysteresis10;
  s.minTemp10 = d["min10"] | s.minTemp10;
  s.maxTemp10 = d["max10"] | s.maxTemp10;
  s.relayMinIntervalSec = d["relayMinSec"] | s.relayMinIntervalSec;
  s.tempOffset10 = d["offset10"] | s.tempOffset10;
  s.childLock = d["childLock"] | s.childLock;
  s.weekType = (WeekType)(d["week"] | (uint8_t)s.weekType);
  int i = 0;
  for (JsonVariantConst v : d["weekday"].as<JsonArrayConst>()) {
    if (i >= WeekdayPeriods) break;
    s.weekday[i++] = periodFromJson(v);
  }
  i = 0;
  for (JsonVariantConst v : d["weekend"].as<JsonArrayConst>()) {
    if (i >= WeekendPeriods) break;
    s.weekend[i++] = periodFromJson(v);
  }
}

void load() {
  Persist p;
  resetDefaults(p);
  File f = LittleFS.open(CfgPath, "r");
  // Основного файла нет — берём временный: сбой питания между записью и
  // переименованием оставляет свежие настройки только в нём
  if (!f && LittleFS.exists(CfgTmpPath)) f = LittleFS.open(CfgTmpPath, "r");
  if (f) {
    JsonDocument doc;
    if (!deserializeJson(doc, f)) fromJson(doc.as<JsonVariantConst>(), p);
    f.close();
  }
  sanitize(p);
  g_p = p;
}

/**
 * @brief Запись настроек: снимок под мьютексом, файл — без него.
 *
 * Пишем во временный файл и переименовываем: обрыв питания посреди записи
 * не оставит полупустой thermostat.json. Флаг dirty снимается, только если
 * за время записи ничего нового не пришло (поколение не изменилось).
 */
void saveNow() {
  JsonDocument doc;
  uint32_t gen;
  {
    Lock l;
    toJson(g_p, doc);
    gen = g_cfgGen;
  }
  File f = LittleFS.open(CfgTmpPath, "w");
  if (!f) return;  // попробуем при следующем изменении
  const size_t need = measureJson(doc);
  const size_t n = serializeJson(doc, f);
  f.close();
  // Записалось не всё (например, кончилось место) — прежний файл не трогаем
  if (n == 0 || n != need) {
    LittleFS.remove(CfgTmpPath);
    return;
  }
  // rename в LittleFS атомарно заменяет существующий файл: момента, когда
  // настроек на флеше нет совсем, не бывает. remove() — только запасной путь
  // (как в PanelConfig::save), если rename поверх файла не прошёл.
  if (!LittleFS.rename(CfgTmpPath, CfgPath)) {
    LittleFS.remove(CfgPath);
    if (!LittleFS.rename(CfgTmpPath, CfgPath)) return;
  }
  Lock l;
  if (g_cfgGen == gen) g_dirty = false;
}

// ── Часы и расписание ──

/// Часы годятся для расписания (NTP хоть раз выставил время).
bool clockOk(struct tm& t) {
  time_t now = time(nullptr);
  localtime_r(&now, &t);
  return t.tm_year + 1900 >= 2024;
}

bool isWeekend(const struct tm& t) {
  switch (g_p.s.weekType) {
    case WeekType::W7: return false;
    case WeekType::W6_1: return t.tm_wday == 0;  // воскресенье
    default: return t.tm_wday == 0 || t.tm_wday == 6;
  }
}

/// Уставка по программе или -1, если часы не выставлены.
int scheduleTemp10() {
  struct tm t;
  if (!clockOk(t)) return -1;
  const bool we = isWeekend(t);
  const Period* list = we ? g_p.s.weekend : g_p.s.weekday;
  const int count = we ? WeekendPeriods : WeekdayPeriods;
  const int nowMin = t.tm_hour * 60 + t.tm_min;
  // Последний уже начавшийся сегодня период; если ни один — действует
  // последний период вчерашнего дня.
  int best = -1;
  for (int i = 0; i < count; i++)
    if (list[i].hour * 60 + list[i].minute <= nowMin) best = i;
  if (best < 0) best = count - 1;
  return list[best].temp10;
}

/// Уставка, к которой греем прямо сейчас.
int effectiveTarget10() {
  switch (g_p.mode) {
    case Mode::Manual: return g_p.manualTemp10;
    case Mode::Eco: return g_p.s.ecoTemp10;
    case Mode::Auto: {
      const int t = scheduleTemp10();
      return (t >= 0) ? t : g_p.manualTemp10;  // часов нет — по ручной уставке
    }
    default: return 0;
  }
}

void setModeLocked(Mode m) {
  if (g_p.mode == m) return;
  if (m == Mode::Off) g_p.lastMode = g_p.mode;
  if (m == Mode::Eco && (g_p.mode == Mode::Manual || g_p.mode == Mode::Auto)) g_ecoReturnMode = g_p.mode;
  g_p.mode = m;
  g_holdSec = 0;
  markDirty();
}

// ── Реле ──

/// Доводит пин до g_relayOn; раз в RelayReassertSec переписывает режим и уровень
/// пина заново — на случай, если пин кто-то перенастроил.
void driveRelay() {
  if (--g_relayReassertIn <= 0) {
    g_relayReassertIn = RelayReassertSec;
    g_relayHw = -1;
  }
  if (g_relayHw == (int)g_relayOn) return;
  digitalWrite(RelayPin, g_relayOn ? HIGH : LOW);
  pinMode(RelayPin, OUTPUT);
  if (g_relayHw != (int)g_relayOn) g_rev++;
  g_relayHw = g_relayOn ? 1 : 0;
}

/// Решение регулятора (Beok Thermostat_DecideHeat).
bool decideHeat() {
  if (!g_tempValid) return false;       // без показаний вслепую не греем
  if (g_p.mode == Mode::Off) return false;
  const int target = effectiveTarget10();
  const int h = g_p.s.hysteresis10;
  if (!g_relayOn && g_cur10 <= target - h) return true;
  if (g_relayOn && g_cur10 >= target + h) return false;
  return g_relayOn;                     // внутри полосы — не трогаем
}

// ── История ──

void histClear(int s) {
  g_histT10[s] = HistEmpty;
  g_histHeat[s >> 3] &= (uint8_t)~(1 << (s & 7));
}

/// Раз в секунду: усредняем замеры внутри 5-минутного слота.
void historyTick() {
  struct tm t;
  if (!clockOk(t)) return;
  const int slot = (t.tm_hour * 3600 + t.tm_min * 60 + t.tm_sec) / HistoryStepSec;
  if (slot < 0 || slot >= HistorySlots) return;
  if (slot != g_histSlot) {
    if (g_histSlot >= 0) {
      // Пропущенные слоты очищаем: пробел — это пробел, а не вчерашние данные
      int steps = slot - g_histSlot;
      if (steps < 0) steps += HistorySlots;
      for (int i = 1; i < steps; i++) histClear((g_histSlot + i) % HistorySlots);
    }
    histClear(slot);
    g_histSlot = slot;
    g_histSum = 0;
    g_histCount = 0;
  }
  if (g_tempValid) {
    g_histSum += g_cur10;
    g_histCount++;
    g_histT10[slot] = (int16_t)(g_histSum / g_histCount);
  }
  if (g_relayHw == 1) g_histHeat[slot >> 3] |= (uint8_t)(1 << (slot & 7));
}

// ── Датчик ──

int g_failStreak = 0;
int g_readIn = 0;  ///< секунд до следующего замера

/// Замер по расписанию с замедлением при ошибках (как Therm_ThreadMain в Beok).
/// Потолок 30 с — заметно меньше TempStaleSec, иначе аварийное отключение
/// станет штатным режимом при подтормаживающем датчике.
void sensorTick() {
  if (--g_readIn > 0) return;
  float t, rh;
  // ~10 мс, мьютекс не держим. Значение вне SensorMinC…SensorMaxC — как ошибка чтения
  const bool ok = sht41::read(t, rh) && t > SensorMinC && t < SensorMaxC;
  Lock l;
  if (ok) {
    g_failStreak = 0;
    g_readIn = 2;
    const int16_t cur = (int16_t)(toTemp10(t) + g_p.s.tempOffset10);
    const int16_t rh10 = toTemp10(rh);
    if (!g_tempValid || cur != g_cur10 || rh10 / 10 != g_rh10 / 10) g_rev++;
    g_cur10 = cur;
    g_rh10 = rh10;
    g_tempValid = true;
    g_lastTempUpdateSec = g_seconds;
    return;
  }
  g_failStreak++;
  g_readIn = (g_failStreak >= 8) ? 30 : (g_failStreak >= 4) ? 20 : (g_failStreak >= 2) ? 10 : 2;
  if (g_failStreak >= InvalidateAfterFails && g_tempValid) {
    // Датчик неисправен: нагрев блокируется сразу, а не через TempStaleSec
    Serial.println("[thermo] sensor fault, heating off");
    g_tempValid = false;
    g_rev++;
  }
  if (g_failStreak % RecoverAfterFails == 0) sht41::recover();
}

// ── Сервисный режим ──

/// Применяет запрос сервисного режима (только из задачи термостата).
void serviceTick() {
  const bool want = g_serviceReq;
  if (want == g_service) return;
  Lock l;
  if (want) {
    g_relayOn = false;
    digitalWrite(RelayPin, LOW);
    g_relayHw = 0;
    sht41::end();          // GPIO1/2 свободны для экрана GPIO
    g_tempValid = false;
  } else {
    sht41::begin();
    digitalWrite(RelayPin, LOW);
    pinMode(RelayPin, OUTPUT);
    g_relayHw = -1;        // переписать пин на ближайшем тике
    g_readIn = 0;
    g_failStreak = 0;
  }
  g_service = want;
  g_rev++;
}

/// Один тик регулятора (Beok Thermostat_OnEverySecond).
void tick() {
  g_seconds++;
  serviceTick();
  if (g_service) return;  // пины отданы экрану GPIO, реле выключено
  sensorTick();

  bool save = false;
  {
    Lock l;
    // Аварийное отключение по устаревшим данным — ДО решения и без оглядки
    // на текущее состояние реле.
    if (g_tempValid && (g_seconds - g_lastTempUpdateSec) > TempStaleSec) {
      Serial.printf("[thermo] FAIL-SAFE: no temp for %ld s, heating off\n",
                    (long)(g_seconds - g_lastTempUpdateSec));
      g_tempValid = false;
      g_holdSec = 0;
      g_rev++;
    }

    // Реле переключается (и вкл, и выкл), только если условие продержалось без
    // перерыва всю «Паузу реле» (relayMinIntervalSec; 0 — сразу). Температура
    // хоть на секунду вернулась в полосу гистерезиса — отсчёт начинается заново.
    // Исключение — аварийное и ручное выключение: нет показаний датчика или
    // режим «Выкл» — реле выключается на этом же тике, без ожидания.
    // Меняется только намерение g_relayOn, пин доводит driveRelay() ниже.
    const bool want = decideHeat();
    if (want == g_relayOn) {
      g_holdSec = 0;
    } else if (!want && (!g_tempValid || g_p.mode == Mode::Off)) {
      g_holdSec = 0;
      g_relayOn = false;
    } else if (++g_holdSec >= (int)g_p.s.relayMinIntervalSec) {
      g_holdSec = 0;
      g_relayOn = want;
    }

    if (g_dirty && g_saveCountdown > 0 && --g_saveCountdown == 0) save = true;

    driveRelay();  // последним — после решения
    historyTick();
  }
  if (save) saveNow();  // флеш пишем без мьютекса (может занять десятки мс)
}

void task(void*) {
  esp_task_wdt_add(nullptr);  // зависла задача регулятора -> перезагрузка -> реле выкл
  TickType_t last = xTaskGetTickCount();
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(1000));
    tick();
    esp_task_wdt_reset();
  }
}

}  // namespace

// ── Публичный интерфейс ──

void begin() {
  // Реле выключено с самого старта, до любых решений и до первого замера
  digitalWrite(RelayPin, LOW);
  pinMode(RelayPin, OUTPUT);
  g_relayHw = 0;

  g_mx = xSemaphoreCreateMutex();
  for (int i = 0; i < HistorySlots; i++) histClear(i);
  load();
  if (g_p.mode == Mode::Off) g_p.mode = g_p.lastMode;  // файлы предыдущих прошивок
  sht41::begin();
  // Ядро 0 (там же сеть), приоритет выше задачи клиента HA: тик лёгкий
  xTaskCreatePinnedToCore(task, "thermo", 6144, nullptr, 3, nullptr, 0);
}

bool nextChange(int& hour, int& minute, int& temp10) {
  Lock l;
  struct tm t;
  if (g_p.mode != Mode::Auto || !clockOk(t)) return false;
  const int cur = scheduleTemp10();
  if (cur < 0) return false;
  const int nowMin = t.tm_hour * 60 + t.tm_min;
  for (int d = 0; d < 3; d++) {
    // День d вперёд: выходной/будни могут отличаться
    struct tm td = t;
    td.tm_wday = (t.tm_wday + d) % 7;
    const bool we = isWeekend(td);
    const Period* list = we ? g_p.s.weekend : g_p.s.weekday;
    const int count = we ? WeekendPeriods : WeekdayPeriods;
    for (int i = 0; i < count; i++) {
      const int start = list[i].hour * 60 + list[i].minute;
      if (d == 0 && start <= nowMin) continue;  // уже наступил — это текущий период
      if (list[i].temp10 == cur) continue;      // уставка не меняется
      hour = list[i].hour;
      minute = list[i].minute;
      temp10 = list[i].temp10;
      return true;
    }
  }
  return false;
}

Status status() {
  Lock l;
  Status s;
  struct tm t;
  s.rev = g_rev;
  s.tempValid = g_tempValid;
  s.curTemp = g_cur10 / 10.0f;
  s.humidity = g_rh10 / 10.0f;
  s.target = effectiveTarget10() / 10.0f;
  s.manualTemp = g_p.manualTemp10 / 10.0f;
  s.mode = g_p.mode;
  s.relayOn = (g_relayHw == 1);  // наружу — подтверждённое, а не намерение
  s.clockOk = clockOk(t);
  s.weekendNow = s.clockOk && isWeekend(t);
  s.childLock = g_p.s.childLock;
  s.service = g_service;
  return s;
}

Settings settings() {
  Lock l;
  return g_p.s;
}

void setSettings(const Settings& in) {
  // Правки из веба/MQTT — как сеттеры Beok: значения вне диапазона прижимаем
  // к границе, а не сбрасываем в умолчание (умолчания — только для файла с
  // флеша, см. sanitize()).
  Settings s = in;
  s.hysteresis10 = clamp10(s.hysteresis10, 1, 50);                 // Thermostat_SetHysteresis
  s.ecoTemp10 = clamp10(s.ecoTemp10, HardMin10, HardMax10);         // Thermostat_SetEcoTemp
  if (s.relayMinIntervalSec > 3600) s.relayMinIntervalSec = 3600;   // Thermostat_SetRelayMinInterval
  s.tempOffset10 = clamp10(s.tempOffset10, -OffsetLimit10, OffsetLimit10);  // Therm_ClampCorrection
  for (int i = 0; i < WeekdayPeriods + WeekendPeriods; i++) {       // Thermostat_ScheduleListApply
    Period& pr = (i < WeekdayPeriods) ? s.weekday[i] : s.weekend[i - WeekdayPeriods];
    pr.temp10 = clamp10(pr.temp10, HardMin10, HardMax10);
  }
  Lock l;
  // Thermostat_SetLimits: пределы прижимаются к 5…45, а при min >= max
  // изменение отбрасывается целиком — остаются прежние пределы.
  const int16_t lo = clamp10(s.minTemp10, HardMin10, HardMax10);
  const int16_t hi = clamp10(s.maxTemp10, HardMin10, HardMax10);
  if (lo < hi) {
    s.minTemp10 = lo;
    s.maxTemp10 = hi;
  } else {
    s.minTemp10 = g_p.s.minTemp10;
    s.maxTemp10 = g_p.s.maxTemp10;
  }
  g_p.s = s;
  sanitize(g_p);  // ручная уставка в новые min…max, время периодов 0…23:59
  markDirty();
}

void setMode(Mode m) {
  if (m != Mode::Off && m != Mode::Manual && m != Mode::Auto && m != Mode::Eco) return;
  Lock l;
  setModeLocked(m);
}

bool panelEnabled() {
  Lock lock;
  return g_p.mode != Mode::Off;
}

void togglePower() {
  Lock l;
  if (g_p.mode == Mode::Off) {
    Mode r = g_p.lastMode;
    if (r == Mode::Off) r = Mode::Manual;
    setModeLocked(r);
  } else {
    setModeLocked(Mode::Off);
  }
}

void setTargetTemp(float c) {
  if (!(c == c)) return;  // NaN — мусорная команда
  Lock l;
  const int16_t t10 = clamp10(toTemp10(c), g_p.s.minTemp10, g_p.s.maxTemp10);
  if (g_p.manualTemp10 != t10) {
    g_p.manualTemp10 = t10;
    markDirty();
  }
  // Изменение уставки во время программы = «переопределить сейчас» -> Ручной
  if (g_p.mode == Mode::Auto || g_p.mode == Mode::Eco) setModeLocked(Mode::Manual);
}

void adjustTarget(float delta) {
  float cur;
  {
    Lock l;
    cur = effectiveTarget10() / 10.0f;  // от того, что на экране, а не от сохранённой ручной
  }
  setTargetTemp(cur + delta);
}

void toggleEco() {
  Lock l;
  if (g_p.mode == Mode::Eco) setModeLocked(g_ecoReturnMode == Mode::Manual ? Mode::Manual : Mode::Auto);
  else setModeLocked(Mode::Eco);
}

void leaveEco() {
  Lock l;
  if (g_p.mode == Mode::Eco) setModeLocked(g_ecoReturnMode == Mode::Manual ? Mode::Manual : Mode::Auto);
}

int history(int16_t* temp10, uint8_t* heat) {
  Lock l;
  for (int i = 0; i < HistorySlots; i++) {
    temp10[i] = g_histT10[i];
    heat[i] = (g_histHeat[i >> 3] >> (i & 7)) & 1;
  }
  return g_histSlot;
}

void setServiceMode(bool on) {
  g_serviceReq = on;
  // Ждём, пока задача (тик раз в секунду) применит переход
  for (int i = 0; i < 150; i++) {
    {
      Lock l;
      if (g_service == on) return;
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

const char* hassMode() {
  Lock l;
  switch (g_p.mode) {
    case Mode::Off: return "off";
    case Mode::Manual: return "heat";
    case Mode::Eco: return (g_ecoReturnMode == Mode::Manual) ? "heat" : "auto";
    default: return "auto";
  }
}

const char* hassPreset() {
  Lock l;
  return (g_p.mode == Mode::Eco) ? "eco" : "none";
}

}  // namespace thermostat
}  // namespace panel
