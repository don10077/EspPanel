/**
 * @file UiModel.h
 * @brief Модель состояния экранов UI v2 — без привязки к сущностям HA.
 *
 * Пока источник данных — мок (UiMock.cpp, 11 сцен по docs/ui-mockup-v2.html):
 * структуры ниже описывают ровно то, что показывают макеты. Когда появится
 * привязка к HA/термостату, меняется только код, заполняющий модель; виджеты
 * читают её же.
 *
 * Поток данных: обработчик события меняет модель и вызывает touch() (или
 * touch(dirty::…) — только затронутые разделы); ui::tick() забирает маску
 * g_dirty и перерисовывает (sync) только помеченные виджеты.
 */
#pragma once

#include <stdint.h>

namespace panel {
namespace ui {

/// Состояние котла в правой колонке дайяла (два независимых индикатора тепла).
enum class Boiler : uint8_t {
  On,     ///< котёл греет (по этой или другой команде)
  Other,  ///< греет по другим термостатам
  Off,    ///< выключен
  Na      ///< нет связи / не отвечает
};

/// Тренд температуры в комнате (стрелка рядом со значением).
enum class Trend : uint8_t { None, Up, Down };

/// Состояние погоды для цветного значка улицы (docs/weather-icons.html).
enum class WxState : uint8_t {
  PartlyCloudy,  ///< переменно: солнце + облако
  Sunny,         ///< ясно
  Cloudy,        ///< облачно
  Rainy,         ///< дождь
  Snowy,         ///< снег
  SnowyRainy,    ///< дождь со снегом
  Fog,           ///< туман
  Windy,         ///< ветер
  NoData         ///< нет данных: улица — не weather.* (просто датчик температуры)
};

/// Режим термостата на сегмент-кнопках (Выкл — только через HA/веб).
/// Порядок = порядок кнопок сегмента (UiDial::buildModes).
enum class HvacMode : uint8_t { Manual, Auto, Eco };

/// Состояние ячейки quick-панели.
enum class CellSt : uint8_t {
  On,       ///< включено — цветная плашка
  Off,      ///< выключено, но доступно
  Na,       ///< устройство недоступно в HA
  Running,  ///< пылесос чистит
  Paused    ///< пылесос на паузе (жёлтая, как .qc.pau в макете)
};

/// Состояние комнаты в сетке выбора уборки.
enum class VacMark : uint8_t {
  None,    ///< обычный чекбокс
  Sel,     ///< выбрана (синяя рамка)
  Active,  ///< убирается сейчас (зелёная рамка)
  Done,    ///< уже убрана (галка, тусклая)
  All,     ///< пункт «Все» (акцентный текст)
  Pau      ///< убиралась, когда встали на паузу (жёлтая рамка)
};

/// Цвет точки статуса пылесоса.
enum class VacDot : uint8_t { Green, Yellow, Red, Dim };

/// Состояние зоны защиты на экране «Безопасность».
enum class ZoneSt : uint8_t { Ok, Off, Bad };

/// Что поверх основного экрана открыто сейчас.
enum class Overlay : uint8_t { None, Security, Weather, Heating };

/// Ячейка quick-панели (без начальных значений: агрегат для braces-init в C++11).
struct QuickCellM {
  uint32_t icon;   ///< icons::* (кодпоинт, виджет кодирует в UTF-8)
  const char* text;
  CellSt st;
};

/// Шапка: переключатель комнат, связь, тревога.
struct HeaderM {
  const char* prev = nullptr;   ///< «‹ Коридор», nullptr — соседа слева нет
  const char* room = "";
  const char* next = nullptr;
  bool wifiOk = true;
  bool haOk = true;
  const char* alarm = nullptr;  ///< текст тревоги, nullptr — не показана
  uint32_t alarmIcon = 0;       ///< icons::Alert / icons::Warn
};

/// Дайял термостата и его боковые колонки.
struct DialM {
  float target = 22.5f;      ///< уставка, °C
  float current = 21.4f;     ///< температура в комнате, °C
  bool heat = false;         ///< запрос тепла: свечение + 🔥
  Trend trend = Trend::None;
  bool editing = false;      ///< правка уставки: пока стоит, не перетираем её из HA
  HvacMode mode = HvacMode::Auto;
  /// Термостат выключен (из веба или HA). Как у Beok в «Выкл»: экран ни на что,
  /// кроме включения, не реагирует, а кнопки включения на панели нет — включают
  /// тоже из веба или HA. Уставка не показывается, ни один режим не выделен.
  bool off = false;
  float humidity = 45.0f;    ///< влажность, %
  bool humidityValid = false;  ///< замер влажности есть (иначе на экране «—»)
  bool comfort = true;       ///< влажность в комфортном диапазоне (зелёная подпись)
  float outdoor = -5.0f;     ///< улица, °C
  bool outdoorValid = true;
  WxState outIcon = WxState::PartlyCloudy;  ///< значок погоды улицы (цветной)
  Boiler boiler = Boiler::Off;
  const char* schedTo = "до 22:00";  ///< ближайший переход расписания
  float schedTemp = 19.0f;           ///< уставка на переходе, °C
  bool showSched = true;
};

/// Нижняя панель: 3 ячейки либо полоса автономного режима.
struct QuickM {
  bool autonomous = false;          ///< вместо ячеек — плашка «нет связи с HA»
  const char* strip = nullptr;      ///< текст плашки автономного режима
  QuickCellM cells[3];
};

/// Тайл Коридора = пылесос.
struct VacuumM {
  int battery = 100;                ///< %, кольцо заряда (-1 — неизвестно)
  bool cleaning = false;            ///< пульс точки статуса
  bool paused = false;              ///< пауза: жёлтые кольцо/точка, «Продолжить»
  VacDot dot = VacDot::Green;       ///< цвет точки статуса
  const char* status = "На базе";
  const char* sub1 = "Готов к уборке";  ///< где убирается / готовность
  const char* device = "Roborock S5 Max";
  const char* chip1 = nullptr;      ///< «18 мин», nullptr — чип скрыт
  const char* chip2 = nullptr;      ///< «12 м²»
};

/// Одна комната в сетке выбора уборки.
struct VacRoomM {
  const char* name;
  VacMark mark;
  bool locked;             ///< во время уборки выбор заблокирован
};

/// Кнопки управления уборкой (состав зависит от состояния).
struct VacCtrl {
  bool btnPause = false;
  bool btnDock = false;
  bool btnStop = false;
  bool btnGo = false;
  bool dockEnabled = false;
  const char* goText = nullptr;   ///< «Пуск (2)» / «Убрать везде»
};

/// Экран «Безопасность».
struct SecurityM {
  bool leak = false;             ///< после протечки: краны закрыты, зона красная
  const char* leakZone = nullptr;
  bool pillLeak = false;         ///< в шапке плашка «Протечка» вместо «В норме»
  bool protectOff = false;       ///< хотя бы одна зона выключена: «Защита отключена», щит оранжевый
  const char* valves[2] = {nullptr, nullptr};  ///< имена кранов, nullptr — крана нет (скрыт)
  bool valveClosed[2] = {false, false};        ///< кран закрыт
  bool valveNa[2] = {false, false};            ///< состояние крана неизвестно (нет в HA)
  const char* zones[6];          ///< имена зон, nullptr — ячейка скрыта
  ZoneSt zoneSt[6];
  bool zoneToggle[6] = {};       ///< у зоны есть выключатель мониторинга (рисуем переключатель;
                                 ///< включён = zoneSt не Off)
  int co = 0;                    ///< угарный газ, ppm
  float gas = 0;                 ///< бытовой газ (метан), % НКПР
  bool coValid = true;           ///< есть значение CO (иначе «—»)
  bool gasValid = true;          ///< есть значение метана (иначе «—»)
  bool coBad = false;
  bool gasBad = false;
  bool hold = false;             ///< показать кнопку удержания вместо подсказки
  float holdProgress = 0.0f;     ///< 0…1 — заполнение за 2 с
};

/// Окно «Отопление» (тап по «котёл» на дайяле): котёл, режим котла, зоны.
struct HeatingM {
  bool boilerOn = false;
  bool boilerNa = true;          ///< котёл не задан или не отвечает
  const char* mode = nullptr;    ///< режим котла (select), nullptr — не задан
  uint8_t zoneCount = 0;
  const char* zones[8] = {};     ///< названия зон
  bool zHeat[8] = {};            ///< зона греет сейчас
  bool zOn[8] = {};              ///< термостат зоны включён
  bool zToggle[8] = {};          ///< у зоны есть выключатель
  bool anyHeat = false;          ///< плашка «Греет» / «Покой»
};

/// Шторка настроек (свайп вниз от шапки).
struct ShadeM {
  bool open = false;
  const char* ssid = "";          ///< сеть Wi-Fi (заполняет binding::refresh при открытой шторке)
  const char* wifiInfo = "";      ///< «-58 дБм · 192.168.7.139» / точка доступа / нет связи
  int brightness = 70;           ///< яркость подсветки, % (0..100)
  int dimBrightness = 3;         ///< яркость в дежурном (приглушённом) режиме, %
  int dimSec = 15;               ///< приглушать экран через N с бездействия (15/30/60)
  bool smoothPages = true;       ///< листание: true — страница едет за пальцем, false — сразу по свайпу
  bool returnStart = true;       ///< при входе в дежурный режим закрыть окна и перейти на стартовый экран
  const char* footer = "";        ///< «сетевое имя · vX.Y · HA: …» (binding::refresh)
};

/// Сколько тайлов-дайялов помнит модель (= PanelConfig MaxTiles).
constexpr int MaxDialTiles = 6;

/// Вся модель экрана.
struct Model {
  HeaderM header;
  DialM dial;
  QuickM quick;
  /// Ячейки quick-панели каждого тайла (из /panel.json). Пока quickPerTile = false,
  /// все тайлы показывают общий quick.cells (мок-сцены).
  QuickCellM tileCells[6][3] = {};  ///< icon = 0 — ячейки нет
  bool quickPerTile = false;
  /// Дайялы НЕтекущих тайлов (из /panel.json). Текущий тайл живёт в `dial`:
  /// его правит пользователь. При смене тайла binding меняет их местами, поэтому
  /// при плавном листании соседняя страница показывает свои значения, а не чужие.
  DialM tileDial[MaxDialTiles];
  bool dialPerTile = false;         ///< false — все дайялы показывают `dial` (демо-сцены)
  VacuumM vac;
  VacRoomM vacRooms[8];      ///< сетка комнат: до 7 комнат + «Все» последней
  uint8_t vacRoomCount = 0;
  VacCtrl vacCtrl;
  SecurityM sec;
  HeatingM heat;
  ShadeM shade;
  Overlay overlay = Overlay::None;
  int tile = 1;              ///< текущий тайл: 0 Коридор, 1 Кухня, 2 Спальня
  int scene = 0;             ///< номер применённой демо-сцены
};

/// Глубокая копия модели с заполненными указателями (см. UiMock::setScene).
extern Model g_model;

/// Версия модели: растёт при каждом touch().
extern uint32_t g_modelRev;

/// Разделы модели для выборочной перерисовки (маска g_dirty).
namespace dirty {
constexpr uint32_t Dial = 1u << 0;     ///< дайял(ы) термостата
constexpr uint32_t Quick = 1u << 1;    ///< нижняя панель
constexpr uint32_t Vac = 1u << 2;      ///< экран пылесоса
constexpr uint32_t Sec = 1u << 3;      ///< окно «Безопасность»
constexpr uint32_t Heat = 1u << 4;     ///< окно «Отопление»
constexpr uint32_t Header = 1u << 5;   ///< шапки (связь, тревога, плашки)
constexpr uint32_t Shade = 1u << 6;    ///< шторка настроек
constexpr uint32_t Weather = 1u << 7;  ///< экран «Погода»
constexpr uint32_t All = 0xFFFFFFFFu;
}  // namespace dirty

/// Что изменилось с прошлого ui::tick() (разделы dirty::*).
extern uint32_t g_dirty;

/// Пометить модель изменённой целиком (виджеты перечитают её в ближайшем tick()).
void touch();

/// Пометить изменёнными только разделы mask (dirty::Dial | dirty::Header …).
void touch(uint32_t mask);

/// Правки модели из обработчиков экрана (общие для демо и для привязки к HA).
namespace model {
/// Уставка текущего дайяла (5…35 °C) и вход в режим правки.
void setTarget(float c);
/// Шаг уставки текущего дайяла.
void stepTarget(float delta);
/// Режим на сегмент-кнопках текущего дайяла.
void setMode(HvacMode m);
/// Открыть/закрыть шторку настроек.
void setShadeOpen(bool open);
}  // namespace model

}  // namespace ui
}  // namespace panel
