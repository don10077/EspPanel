#include "UiMock.h"

#include <stdio.h>

#include "UiIcons.h"

namespace panel {
namespace ui {

// Модель, её версия и touch() — в UiModel.cpp

namespace mock {

namespace {

/// Имена комнат уборки: 7 сегментов + пункт «Все» (как в конфиге vacuum.rooms).
const char* const kRooms[7] = {"Спальня", "Кухня",  "Ванная", "Туалет",
                               "У Димы",  "У Олеси", "Коридор"};

/// Подписи сцен — ровно подписи макета docs/ui-mockup-v2.html.
const char* const kSceneNames[] = {
    "1 · Запрос тепла, котёл греет",
    "2 · Покой, котёл греет по другим",
    "3 · Правка уставки",
    "4 · Тревога: протечка",
    "5 · Пылесос чистит",
    "6 · Пылесос: комнаты выбраны",
    "6б · Пылесос: убрать везде",
    "7 · Автономный режим (нет HA)",
    "8 · Шторка настроек",
    "9 · Безопасность",
    "10 · Тревога CO",
    "11 · После протечки (удержание)",
    "5б · Пылесос на паузе",
    "12 · Отопление",
};

/// Буфер для динамических подписей («Пуск (N)»).
char kGoText[32] = "Убрать везде";

/// Шапка для тайла с дайялом (Кухня/Спальня).
void setDialHeader(Model& m, const char* prev, const char* room, const char* next) {
  m.header.prev = prev;
  m.header.room = room;
  m.header.next = next;
}

/// Обычные значения колонок дайяла (улица, влажность, расписание).
void setSides(Model& m) {
  m.dial.humidity = 45.0f;
  m.dial.comfort = true;
  m.dial.outdoor = -5.0f;
  m.dial.outdoorValid = true;
  m.dial.schedTo = "до 22:00";
  m.dial.schedTemp = 19.0f;
  m.dial.showSched = true;
  m.dial.mode = HvacMode::Auto;
}

/// Ячейки quick-панели экранов 1/3/4/8 (Кухня): подсветка вкл, гирлянда выкл,
/// пылесос чистит. «Ёлка» — у Коридора (экраны 5/6), как в макете.
void setQuickCleaning(Model& m) {
  m.quick.autonomous = false;
  m.quick.strip = nullptr;
  m.quick.cells[0] = {icons::Bulb, "Подсветка", CellSt::On};
  m.quick.cells[1] = {icons::Spark, "Гирлянда", CellSt::Off};
  m.quick.cells[2] = {icons::Vac, "Стоп · 78%", CellSt::Running};
}

/// Ячейки на экранах 2/5/6/6б: всё выключено, но доступно (вторая ячейка — Кухни).
void setQuickIdle(Model& m, CellSt light) {
  m.quick.autonomous = false;
  m.quick.strip = nullptr;
  m.quick.cells[0] = {icons::Bulb, "Подсветка", light};
  m.quick.cells[1] = {icons::Spark, "Гирлянда", CellSt::Off};  // Коридор ставит «Ёлку» сам
  m.quick.cells[2] = {icons::Vac, "Пылесос", CellSt::Off};
}

/// Сетка комнат: 7 сегментов + «Все».
void setVacRooms(Model& m, const VacMark* marks, bool locked) {
  for (int i = 0; i < 7; i++) {
    m.vacRooms[i] = {kRooms[i], marks ? marks[i] : VacMark::None, locked};
  }
  m.vacRooms[7] = {"Все", VacMark::All, locked};  // «Все» — всегда последняя ячейка
  m.vacRoomCount = 8;
}

/// Сколько настоящих комнат в сетке (без последней ячейки «Все»).
int vacRealRooms() {
  const int n = g_model.vacRoomCount;
  return (n > 0 && g_model.vacRooms[n - 1].mark == VacMark::All) ? n - 1 : n;
}

/// Экран «Безопасность» без тревог: краны открыты, зоны в норме.
void setSecClean(Model& m) {
  m.sec.leak = false;
  m.sec.leakZone = nullptr;
  m.sec.pillLeak = false;
  m.sec.valves[0] = "Ввод";
  m.sec.valves[1] = "Бак";
  m.sec.valveClosed[0] = m.sec.valveClosed[1] = false;
  m.sec.valveNa[0] = m.sec.valveNa[1] = false;
  m.sec.coValid = m.sec.gasValid = true;
  const char* const z[6] = {"Ввод", "Бак", "Кухня", "Ванная", "Стиралка", "Туалет"};
  for (int i = 0; i < 6; i++) {
    m.sec.zones[i] = z[i];
    m.sec.zoneSt[i] = ZoneSt::Ok;
    m.sec.zoneToggle[i] = true;
  }
  m.sec.co = 9;
  m.sec.gas = 1.47f;
  m.sec.coBad = false;
  m.sec.gasBad = false;
  m.sec.hold = false;
  m.sec.holdProgress = 0.0f;
}

}  // namespace

int sceneCount() { return (int)(sizeof(kSceneNames) / sizeof(kSceneNames[0])); }

const char* sceneName(int idx) {
  if (idx < 0 || idx >= sceneCount()) return "";
  return kSceneNames[idx];
}

void setScene(int idx) {
  Model m;  // значения по умолчанию — экран 1
  m.scene = idx;
  m.tile = 1;
  m.overlay = Overlay::None;
  m.shade.open = false;
  setDialHeader(m, "Коридор", "Кухня", "Спальня");
  setSides(m);
  setQuickCleaning(m);
  setSecClean(m);
  m.vacRoomCount = 0;
  m.vacCtrl = VacCtrl{};

  switch (idx) {
    case 0:  // 1 · запрос тепла, котёл греет
      m.dial.target = 22.5f;
      m.dial.current = 21.4f;
      m.dial.heat = true;
      m.dial.trend = Trend::Up;
      m.dial.boiler = Boiler::On;
      break;

    case 1:  // 2 · покой: запроса нет, котёл греет по другим
      m.dial.target = 22.5f;
      m.dial.current = 23.1f;
      m.dial.heat = false;
      m.dial.trend = Trend::Down;
      m.dial.boiler = Boiler::Other;
      setQuickIdle(m, CellSt::Off);
      break;

    case 2:  // 3 · правка уставки
      m.dial.target = 23.0f;
      m.dial.current = 21.4f;
      m.dial.heat = true;
      m.dial.trend = Trend::None;
      m.dial.boiler = Boiler::On;
      m.dial.editing = true;
      break;

    case 3:  // 4 · тревога по протечке: красная шапка вместо переключателя
      m.dial.target = 22.5f;
      m.dial.current = 21.4f;
      m.dial.heat = true;
      m.dial.trend = Trend::Up;
      m.dial.boiler = Boiler::On;
      m.header.alarm = "Протечка: Ванная";
      m.header.alarmIcon = icons::Alert;
      break;

    case 4: {  // 5 · Коридор: пылесос чистит
      m.tile = 0;
      m.dial.heat = false;
      setDialHeader(m, nullptr, "Коридор", "Кухня");
      m.vac.battery = 78;
      m.vac.cleaning = true;
      m.vac.status = "Чистит…";
      m.vac.sub1 = "Спальня · сегмент 16";
      m.vac.chip1 = "18 мин";
      m.vac.chip2 = "12 м²";
      const VacMark marks[7] = {VacMark::Active, VacMark::Sel,   VacMark::None,
                                VacMark::None,   VacMark::Done,  VacMark::None,
                                VacMark::None};
      setVacRooms(m, marks, true);
      m.vacCtrl.btnPause = true;
      m.vacCtrl.btnDock = true;
      m.vacCtrl.btnStop = true;
      m.vacCtrl.dockEnabled = true;
      setQuickIdle(m, CellSt::On);  // свет включён, ёлка недоступна
      m.quick.cells[1] = {icons::Tree, "Ёлка", CellSt::Na};
      m.quick.cells[2] = {icons::Vac, "Стоп · 78%", CellSt::Running};
      break;
    }

    case 12: {  // 5б · пылесос на паузе: жёлтые кольцо/точка/комната, «Продолжить»
      m.tile = 0;
      m.dial.heat = false;
      setDialHeader(m, nullptr, "Коридор", "Кухня");
      m.vac.battery = 78;
      m.vac.cleaning = false;
      m.vac.paused = true;
      m.vac.dot = VacDot::Yellow;
      m.vac.status = "Пауза";
      m.vac.sub1 = "Спальня · сегмент 16";
      m.vac.chip1 = "18 мин";
      m.vac.chip2 = "12 м²";
      const VacMark marks[7] = {VacMark::Pau,  VacMark::Sel,  VacMark::None, VacMark::None,
                                VacMark::Done, VacMark::None, VacMark::None};
      setVacRooms(m, marks, true);
      m.vacCtrl.btnPause = true;
      m.vacCtrl.btnDock = true;
      m.vacCtrl.btnStop = true;
      m.vacCtrl.dockEnabled = true;
      setQuickIdle(m, CellSt::On);
      m.quick.cells[1] = {icons::Tree, "Ёлка", CellSt::Na};
      m.quick.cells[2] = {icons::Vac, "Пауза · 78%", CellSt::Paused};
      break;
    }

    case 13: {  // 12 · окно «Отопление»: котёл вкл, AUTO, «Тёплый пол» греет
      m.overlay = Overlay::Heating;
      HeatingM& h = m.heat;
      h.boilerOn = true;
      h.boilerNa = false;
      h.mode = "AUTO";
      static const char* const kZ[5] = {"Кухня", "Тёплый пол", "Олеся", "Спальня", "Дима"};
      h.zoneCount = 5;
      for (int i = 0; i < 5; i++) {
        h.zones[i] = kZ[i];
        h.zHeat[i] = (i == 1);
        h.zOn[i] = true;
        h.zToggle[i] = true;
      }
      h.anyHeat = true;
      break;
    }

    case 5:  // 6 · пылесос на базе, выбраны комнаты → «Пуск (2)»
    case 6: {  // 6б · ничего не выбрано → «Убрать везде»`
      m.tile = 0;
      m.dial.heat = false;
      setDialHeader(m, nullptr, "Коридор", "Кухня");
      m.vac.battery = 100;
      m.vac.cleaning = false;
      m.vac.status = "На базе";
      m.vac.sub1 = "Готов к уборке";
      m.vac.chip1 = "вчера, 11:20";
      m.vac.chip2 = nullptr;
      VacMark marks[7] = {VacMark::None, VacMark::None, VacMark::None, VacMark::None,
                          VacMark::None, VacMark::None, VacMark::None};
      if (idx == 5) {
        marks[0] = VacMark::Sel;  // Спальня
        marks[4] = VacMark::Sel;  // У Димы
      }
      setVacRooms(m, marks, false);
      m.vacCtrl.btnDock = true;
      m.vacCtrl.btnGo = true;
      m.vacCtrl.dockEnabled = false;
      setQuickIdle(m, CellSt::On);
      m.quick.cells[1] = {icons::Tree, "Ёлка", CellSt::Na};
      break;
    }

    case 7:  // 7 · автономный режим: нет связи с HA
      m.dial.target = 22.5f;
      m.dial.current = 21.4f;
      m.dial.heat = true;
      m.dial.trend = Trend::Up;
      m.dial.boiler = Boiler::Na;
      m.dial.outdoorValid = false;
      m.header.wifiOk = false;
      m.header.haOk = false;
      m.quick.autonomous = true;
      m.quick.strip = "Нет связи с Home Assistant — термостат работает автономно";
      break;

    case 8:  // 8 · шторка настроек поверх главного экрана
      m.shade.open = true;
      break;

    case 9:  // 9 · окно «Безопасность»: Туалет выключен — «Защита отключена» (как в макете)
      m.overlay = Overlay::Security;
      m.sec.zoneSt[5] = ZoneSt::Off;
      m.sec.protectOff = true;
      break;

    case 10:  // 10 · тревога по угарному газу (шапка тревоги поверх безопасности)
      m.overlay = Overlay::Security;
      m.header.alarm = "Угарный газ · Кухня";
      m.header.alarmIcon = icons::Warn;
      m.sec.co = 85;
      m.sec.coBad = true;
      break;

    case 11:  // 11 · после протечки: краны закрыты, открыть — удержанием 2 с
      m.overlay = Overlay::Security;
      m.sec.leak = true;
      m.sec.leakZone = "Ванная";
      m.sec.pillLeak = true;
      m.sec.zoneSt[3] = ZoneSt::Bad;  // Ванная
      m.sec.valveClosed[0] = m.sec.valveClosed[1] = true;
      m.sec.hold = true;
      m.sec.holdProgress = 0.6f;
      break;

    default:
      break;
  }

  // Настройки экрана переживают смену сцены: яркость, дежурная яркость и таймер задаёт пользователь
  const int bright = g_model.shade.brightness;
  const int dimSec = g_model.shade.dimSec;
  const int dimBright = g_model.shade.dimBrightness;
  const bool smooth = g_model.shade.smoothPages;
  const bool retStart = g_model.shade.returnStart;
  g_model = m;
  g_model.shade.smoothPages = smooth;
  g_model.shade.returnStart = retStart;
  g_model.shade.brightness = bright;
  g_model.shade.dimSec = dimSec;
  g_model.shade.dimBrightness = dimBright;
  recountVacGo();  // подписывает kGoText («Пуск (N)» / «Убрать везде»)
  touch();
}

void toggleQuick(int idx) {
  if (idx < 0 || idx > 2 || g_model.quick.autonomous) return;
  QuickCellM& c = g_model.quick.cells[idx];
  if (c.st == CellSt::Na) return;
  if (c.st == CellSt::Running) {
    c.st = CellSt::Off;
    c.text = "Пылесос";
    g_model.vac.cleaning = false;
    g_model.vac.status = "На базе";
    g_model.vac.sub1 = "Готов к уборке";
    g_model.vac.chip1 = nullptr;
    g_model.vac.chip2 = nullptr;
  } else {
    c.st = (c.st == CellSt::On) ? CellSt::Off : CellSt::On;
  }
  touch();
}

// Демо-правки — те же, что у привязки к HA (UiModel.cpp)
void stepTarget(float delta) { model::stepTarget(delta); }

void setTarget(float c) { model::setTarget(c); }

void setMode(HvacMode m) { model::setMode(m); }

void dismissAlarm() {
  g_model.header.alarm = nullptr;
  touch();
}

void toggleVacRoom(int idx) {
  if (idx < 0 || idx >= g_model.vacRoomCount) return;
  if (g_model.vacRooms[idx].locked) return;
  if (g_model.vacRooms[idx].mark == VacMark::All) {
    toggleVacAll();
    return;
  }
  VacRoomM& r = g_model.vacRooms[idx];
  r.mark = (r.mark == VacMark::Sel) ? VacMark::None : VacMark::Sel;
  recountVacGo();
  touch();
}

void toggleVacAll() {
  const int n = vacRealRooms();
  if (n == 0 || g_model.vacRooms[0].locked) return;
  int sel = 0;
  for (int i = 0; i < n; i++) sel += (g_model.vacRooms[i].mark == VacMark::Sel) ? 1 : 0;
  const VacMark to = (sel == n) ? VacMark::None : VacMark::Sel;
  for (int i = 0; i < n; i++) {
    if (g_model.vacRooms[i].mark != VacMark::Done) g_model.vacRooms[i].mark = to;
  }
  recountVacGo();
  touch();
}

void recountVacGo() {
  const int n = vacRealRooms();
  int sel = 0;
  for (int i = 0; i < n; i++) {
    if (g_model.vacRooms[i].mark == VacMark::Sel) sel++;
  }
  if (sel > 0 && sel < n) snprintf(kGoText, sizeof(kGoText), "Пуск (%d)", sel);
  else snprintf(kGoText, sizeof(kGoText), "Убрать везде");
  g_model.vacCtrl.goText = kGoText;
}

void vacTogglePause() {
  VacuumM& v = g_model.vac;
  if (v.cleaning) {
    v.cleaning = false;
    v.paused = true;
    v.dot = VacDot::Yellow;
    v.status = "Пауза";
  } else {
    v.cleaning = true;
    v.paused = false;
    v.dot = VacDot::Green;
    v.status = "Чистит…";
  }
  touch();
}

void vacGoHome() {
  VacuumM& v = g_model.vac;
  v.cleaning = false;
  v.status = "На базе";
  v.sub1 = "Едет на базу";
  touch();
}

void vacStop() {
  VacuumM& v = g_model.vac;
  v.cleaning = false;
  v.status = "На базе";
  v.sub1 = "Готов к уборке";
  touch();
}

void vacStart() {
  const int n = vacRealRooms();
  int sel = 0;
  for (int i = 0; i < n; i++) {
    if (g_model.vacRooms[i].mark == VacMark::Sel) sel++;
  }
  VacuumM& v = g_model.vac;
  v.cleaning = true;
  v.status = "Чистит…";
  if (sel == 0 || sel == n) v.sub1 = "Вся квартира";
  else {
    // Имя первой выбранной комнаты — для демо достаточно одного
    for (int i = 0; i < n; i++) {
      if (g_model.vacRooms[i].mark == VacMark::Sel) {
        v.sub1 = g_model.vacRooms[i].name;
        break;
      }
    }
  }
  touch();
}

void shade(bool open) { model::setShadeOpen(open); }

void securityZoneTap(int idx) {
  if (idx < 0 || idx > 5) {
    // сброс датчиков: тревоги по протечке снимаются, краны остаются
    g_model.sec.pillLeak = false;
    g_model.sec.leak = false;
    g_model.sec.leakZone = nullptr;
    for (int i = 0; i < 6; i++) g_model.sec.zoneSt[i] = ZoneSt::Ok;
    touch();
    return;
  }
  if (g_model.sec.zoneSt[idx] == ZoneSt::Bad) return;
  g_model.sec.zoneSt[idx] = (g_model.sec.zoneSt[idx] == ZoneSt::Ok) ? ZoneSt::Off
                                                                    : ZoneSt::Ok;
  g_model.sec.protectOff = false;
  for (int i = 0; i < 6; i++)
    if (g_model.sec.zoneSt[i] == ZoneSt::Off) g_model.sec.protectOff = true;
  touch();
}

}  // namespace mock
}  // namespace ui
}  // namespace panel
