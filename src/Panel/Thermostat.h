/**
 * @file Thermostat.h
 * @brief Термостат панели: режимы, недельное расписание, гистерезис и реле.
 *
 * Перенос логики прошивки Beok (RTL8720CF/Beok, drv_thermostat.c) один в один:
 *  - режимы Выкл / Ручной / Авто (по расписанию) / Эко;
 *  - расписание 6 периодов в будни + 2 в выходные, раскладка недели 5+2, 6+1, 7;
 *  - гистерезис «полуполосой»: вкл при T <= уставка − h, выкл при T >= уставка + h;
 *  - реле переключается (вкл и выкл), только если условие продержалось без перерыва
 *    «Паузу реле» (relayMinIntervalSec, 0 — сразу); нет показаний или «Выкл» — выкл сразу;
 *  - нет свежих показаний 180 с или датчик неисправен — нагрев выключается;
 *  - состояние реле переподтверждается раз в 30 с;
 *  - история за 24 ч (288 слотов по 5 мин) в RAM;
 *  - настройки пишутся на флеш с задержкой 5 с одной записью на серию изменений.
 *
 * Железо: SHT41 на Wire1 (GPIO1/GPIO2 через H1), реле — GPIO40 (H1).
 * Вся логика живёт в своей задаче (1 Гц). Функции ниже потокобезопасны:
 * их можно звать из задачи UI и из веб-сервера.
 */
#pragma once

#include <stdint.h>

namespace panel {
namespace thermostat {

/// Режимы. Значения как в Beok.
enum class Mode : int8_t { Off = -1, Manual = 0, Auto = 1, Eco = 2 };

/// Раскладка недели для расписания.
enum class WeekType : uint8_t { W5_2 = 0, W6_1 = 1, W7 = 2 };

constexpr int WeekdayPeriods = 6;  ///< периодов в рабочий день
constexpr int WeekendPeriods = 2;  ///< периодов в выходной
constexpr int HistorySlots = 288;  ///< 24 ч по 5 минут
constexpr int HistoryStepSec = 300;

/// Один период расписания: с hour:minute держать temp10 (0.1 °C).
/// Без инициализаторов полей: сборка gnu++11, иначе {h, m, t} не скомпилируется.
struct Period {
  uint8_t hour;
  uint8_t minute;
  int16_t temp10;
};

/// Пользовательские настройки (меняются из веба/UI, хранятся на флеше).
struct Settings {
  WeekType weekType = WeekType::W5_2;
  bool childLock = false;         ///< блокировка изменения с экрана
  int16_t ecoTemp10 = 180;        ///< уставка режима Эко
  int16_t hysteresis10 = 5;       ///< полуполоса: 0.5 °C -> полоса 1.0 °C
  int16_t minTemp10 = 50;         ///< нижний предел уставки
  int16_t maxTemp10 = 350;        ///< верхний предел уставки
  /// «Пауза реле»: столько секунд подряд условие вкл/выкл должно держаться до
  /// переключения реле (0 — сразу). Имя поля и ключ relayMinSec в файле прежние.
  uint16_t relayMinIntervalSec = 60;
  int16_t tempOffset10 = 0;       ///< поправка датчика (самонагрев панели), ±5.0 °C
  Period weekday[WeekdayPeriods];
  Period weekend[WeekendPeriods];
};

/// Снимок текущего состояния для UI / веба / MQTT.
struct Status {
  uint32_t rev = 0;       ///< растёт при любом видимом изменении
  bool tempValid = false; ///< есть свежие показания
  float curTemp = 0;      ///< °C, с поправкой
  float humidity = 0;     ///< %
  float target = 0;       ///< уставка, к которой греем сейчас (с учётом режима)
  float manualTemp = 0;   ///< уставка ручного режима
  Mode mode = Mode::Auto;
  bool relayOn = false;   ///< подтверждённое состояние реле
  bool clockOk = false;   ///< часы выставлены (расписание работает)
  bool weekendNow = false;
  bool childLock = false;
  bool service = false;   ///< сервисный режим (пины отданы экрану GPIO)
};

/**
 * @brief Выключает реле, загружает настройки и запускает задачу термостата.
 * @note Вызвать один раз из setup() после монтирования LittleFS
 *       (после configManager.begin()) и после esp_task_wdt_init().
 */
void begin();

/**
 * Ближайшая смена уставки по расписанию (как Thermostat_GetNextChange в Beok).
 * Только в «Авто» и при выставленных часах; смены на ту же температуру
 * пропускаются; смотрим сегодня и два следующих дня.
 * @return true, если смена найдена.
 */
bool nextChange(int& hour, int& minute, int& temp10);

/// Текущее состояние (копия).
Status status();

/// Копия настроек.
Settings settings();

/**
 * @brief Применить настройки целиком (с проверкой диапазонов, как в Beok).
 * @param s новые настройки; некорректные значения заменяются допустимыми
 */
void setSettings(const Settings& s);

/// Сменить режим.
void setMode(Mode m);

/// Работает ли экран панели (режим выбран через веб или HA).
bool panelEnabled();

/// Кнопка питания: Выкл <-> режим, из которого выключали.
void togglePower();

/**
 * @brief Задать уставку. В режимах Авто и Эко переключает в Ручной
 *        (как штатный Beok: «покрутил — значит, переопределил сейчас»).
 * @param c температура, °C; NaN игнорируется
 */
void setTargetTemp(float c);

/// Уставка = текущая на экране + delta (кнопки −/+).
void adjustTarget(float delta);

/// Кнопка Эко: в Эко и обратно в режим, из которого пришли.
void toggleEco();

/// Выйти из Эко (preset "none" из HA).
void leaveEco();

/**
 * @brief Копия истории за сутки.
 * @param[out] temp10 HistorySlots значений в 0.1 °C, INT16_MIN — нет данных
 * @param[out] heat   HistorySlots флагов «грели в этом слоте» (0/1)
 * @return индекс слота, который заполняется сейчас; -1 — часы не выставлены
 */
int history(int16_t* temp10, uint8_t* heat);

/**
 * @brief Сервисный режим для экрана проверки GPIO.
 *
 * true: реле выключается, шина датчика отпускается, GPIO1/2/40 свободны.
 * false: шина и реле возвращаются, нагрев возобновится после свежего замера.
 * Ждёт (до ~1.5 с), пока задача термостата применит переход.
 */
void setServiceMode(bool on);

/// Строковое имя режима для HA: "off" | "heat" | "auto" (Эко — режим под ним).
const char* hassMode();

/// Пресет для HA: "eco" | "none".
const char* hassPreset();

}  // namespace thermostat
}  // namespace panel
