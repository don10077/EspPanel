/**
 * @file BindVacuum.cpp
 * @brief Привязка экрана пылесоса (тайл Коридора): статус, комнаты, кнопки, пуск уборки.
 */
#include <Arduino.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "BindDetail.h"
#include "HaClient.h"
#include "UiBinding.h"
#include "UiMock.h"

namespace panel {
namespace ui {
namespace binding {
namespace detail {

// ── Пылесос (тайл Коридора) ──

VacSt vacState(const EntityState& e) {
  const char* s = e.state;
  if (!strcmp(s, "docked")) return VacSt::Docked;
  if (!strcmp(s, "cleaning")) return VacSt::Cleaning;
  if (!strcmp(s, "paused")) return VacSt::Paused;
  if (!strcmp(s, "returning")) return VacSt::Returning;
  if (!strcmp(s, "error")) return VacSt::Error;
  if (!strcmp(s, "idle")) return VacSt::Idle;
  return isNa(e) ? VacSt::Na : VacSt::Idle;
}

/// Есть ли в строке хоть одна из подстрок.
bool hasAny(const char* s, const char* const* subs, int n) {
  for (int i = 0; i < n; i++)
    if (strstr(s, subs[i])) return true;
  return false;
}

/**
 * Статус из текстового датчика (sensor.*_status интеграции Xiaomi: "Charging",
 * "Segment cleaning", "Returning home"… или по-русски). Unknown — VacSt::Na.
 */
VacSt vacStateFromText(const EntityState& e) {
  if (isNa(e)) return VacSt::Na;
  const char* s = e.state;
  // Тексты статуса у xiaomi-miot / Roborock: «Sweeping», «Segment cleaning», «Go Charging»,
  // «Charging», «Paused», по-русски «Уборка», «Подметание», «Возврат на зарядку»…
  // Раньше «Sweeping» не узнавался (считался «ожидает»), а «Go Charging» — «на базе».
  static const char* const kPause[] = {"ause", "ауз"};
  static const char* const kRet[] = {"eturn", "ocking", "o Charg", "o charg", "o_charg", "озвра",
                                     "на базу", "к базе", "на зарядку", "к зарядк"};
  static const char* const kErr[] = {"rror", "ault", "tuck", "шибк", "астрял"};
  static const char* const kClean[] = {"lean", "weep", "opping", "Mop", "борк", "Борк", "одмет",
                                       "Подмет", "ойк", "target", "Spot", "spot", "Zone", "zone",
                                       "mapping", "starting"};  // официальный Roborock
  static const char* const kDock[] = {"harg", "ocked", "аряж", "на базе", "Full", "full"};
  if (hasAny(s, kPause, 2)) return VacSt::Paused;
  if (hasAny(s, kRet, 10)) return VacSt::Returning;
  if (hasAny(s, kErr, 5)) return VacSt::Error;
  if (hasAny(s, kClean, 16)) return VacSt::Cleaning;
  if (hasAny(s, kDock, 6)) return VacSt::Docked;
  return VacSt::Idle;
}

bool g_vacSel[MaxVacRooms] = {};   ///< комнаты, выбранные на экране (до пуска)
bool g_vacSent[MaxVacRooms] = {};  ///< комнаты, отправленные в текущую уборку
bool g_vacVisited[MaxVacRooms] = {};  ///< комнаты, где пылесос уже побывал за эту уборку
int g_vacCur = -1;                    ///< комната из датчика текущей комнаты (-1 — нет)
uint32_t g_vacCurMs = 0;              ///< с какого момента он в g_vacCur
bool g_vacWasBusy = false;         ///< на прошлом обновлении пылесос был в работе
uint32_t g_vacSentMs = 0;          ///< когда отправили команду (ждём, пока HA сменит состояние)
VacSt g_vacSt = VacSt::Na;         ///< последнее состояние (для кнопок)
/// «Пуск» отправлен, а HA ещё не сообщил о работе (пылесос стоит на базе и собирается).
bool g_vacStartPending = false;
/// Сколько после «Пуска» считать пылесос запускающимся, пока HA пишет «на базе».
/// Roborock до минуты стоит на базе (построение маршрута, выезд), с запасом.
constexpr uint32_t VacStartGraceMs = 90000UL;
char g_vacSub[64] = "";            ///< строка «где убирает»
char g_vacChip1[24] = "";          ///< «18 мин»
char g_vacChip2[24] = "";          ///< «12 м²»
const char* const kVacModel = "Roborock S5 Max";

/// Время уборки из датчика: «18 мин» / «1 ч 05 мин». false — данных нет.
bool fmtCleanTime(char* out, size_t n) {
  EntityState e;
  float v = 0;
  if (!g_cfg.vacuum.cleanTime.length() || !snap(g_cfg.vacuum.cleanTime, e) || isNa(e) || !stateNum(e, v))
    return false;
  float min = v;  // по умолчанию минуты; секунды и часы — по единице датчика
  if (!strcmp(e.unit, "s") || !strcmp(e.unit, "с") || !strcmp(e.unit, "сек")) min = v / 60.0f;
  else if (!strcmp(e.unit, "h") || !strcmp(e.unit, "ч")) min = v * 60.0f;
  const int m = (int)lroundf(min);
  if (m >= 60) snprintf(out, n, "%d ч %02d мин", m / 60, m % 60);
  else snprintf(out, n, "%d мин", m);
  return true;
}

/// Площадь уборки из датчика: «12 м²». false — данных нет.
bool fmtCleanArea(char* out, size_t n) {
  EntityState e;
  float v = 0;
  if (!g_cfg.vacuum.cleanArea.length() || !snap(g_cfg.vacuum.cleanArea, e) || isNa(e) || !stateNum(e, v))
    return false;
  snprintf(out, n, "%d м²", (int)lroundf(v));
  return true;
}
char g_vacGo[24] = "";             ///< «Пуск (N)» / «Убрать везде»

/// Сколько комнат в сетке (без «Все»): конфиг, но не больше ячеек экрана.
int vacRoomN() {
  const int n = (int)g_cfg.vacuum.rooms.size();
  return n < (int)MaxVacRooms ? n : (int)MaxVacRooms;
}

/// Есть ли вообще экран пылесоса (тайл + сущность).
bool vacEnabled() {
  if (!g_cfg.vacuum.entity.length()) return false;
  for (const TileCfg& t : g_cfg.tiles)
    if (t.type == TileType::Vacuum) return true;
  return false;
}

/// Номер сегмента из button.…_segment_N; 0 — не распознан.
uint8_t segId(const String& btn) {
  const int p = btn.lastIndexOf("segment_");
  if (p < 0) return 0;
  const char* s = btn.c_str() + p + 8;
  char* end = nullptr;
  const long v = strtol(s, &end, 10);
  if (end == s || *end != '\0' || v <= 0 || v > 255) return 0;
  return (uint8_t)v;
}

/// Номер сегмента комнаты: задан явно (Roborock) или из имени кнопки (…_segment_N).
uint8_t vacSegOf(int i) {
  const VacuumRoomCfg& r = g_cfg.vacuum.rooms[i];
  return r.seg ? r.seg : segId(r.button);
}

/// Комната со скриптом уборки id (-1 — нет такой).
int vacRoomByScript(const String& id) {
  for (int i = 0; i < vacRoomN(); i++)
    if (g_cfg.vacuum.rooms[i].script.length() && g_cfg.vacuum.rooms[i].script == id.c_str()) return i;
  return -1;
}

/// Комната по номеру сегмента (-1 — нет такой).
int vacRoomBySeg(uint8_t seg) {
  if (!seg) return -1;
  for (int i = 0; i < vacRoomN(); i++)
    if (vacSegOf(i) == seg) return i;
  return -1;
}

/// Комната по значению датчика текущей комнаты: имя на карте («BedRoom») или подпись.
int vacRoomByMap(const char* s) {
  for (int i = 0; i < vacRoomN(); i++) {
    const VacuumRoomCfg& r = g_cfg.vacuum.rooms[i];
    if ((r.map.length() && !strcasecmp(r.map.c_str(), s)) || !strcasecmp(r.name.c_str(), s))
      return i;
  }
  return -1;
}

/// Заряд: отдельный sensor.* (если задан), иначе атрибут battery_level; -1 — неизвестно.
int vacBattery(const EntityState& vac) {
  EntityState b;
  float v = 0;
  if (g_cfg.vacuum.battery.length() && snap(g_cfg.vacuum.battery, b) && !isNa(b) &&
      stateNum(b, v)) {
    return (int)lroundf(v);
  }
  return vac.battery;
}

int vacSelCount() {
  int k = 0;
  for (int i = 0; i < vacRoomN(); i++) k += g_vacSel[i] ? 1 : 0;
  return k;
}

/// Строка «где убирает»: имена отправленных комнат через запятую.
void vacSentNames(char* buf, size_t n) {
  buf[0] = '\0';
  int cnt = 0;
  for (int i = 0; i < vacRoomN(); i++) {
    if (!g_vacSent[i]) continue;
    if (cnt++) strlcat(buf, ", ", n);
    strlcat(buf, g_cfg.vacuum.rooms[i].name.c_str(), n);
  }
  if (!cnt) strlcpy(buf, "Вся квартира", n);
}

/// Экран пылесоса из кэша HA: статус, заряд, сетка комнат, набор кнопок.
bool updVacuum(Model& m, bool online) {
  bool ch = false;
  if (!vacEnabled()) {
    setVal<uint8_t>(m.vacRoomCount, 0, ch);
    return ch;
  }
  EntityState e;
  const bool have = online && snap(g_cfg.vacuum.entity, e);
  VacSt st = have ? vacState(e) : VacSt::Na;
  // Нестандартное состояние vacuum.* («Sweeping» и т. п.) раньше считалось «ожидает» —
  // теперь разбираем его текст так же, как статус-датчик
  if (have && st == VacSt::Idle && strcmp(e.state, "idle") != 0) st = vacStateFromText(e);
  // Статус-датчик точнее: vacuum.* у xiaomi-miot бывает «unknown» или «idle» во время
  // уборки. Если датчик говорит о работе (уборка, пауза, возврат, ошибка) — верим ему.
  EntityState se;
  if (online && g_cfg.vacuum.status.length() && snap(g_cfg.vacuum.status, se)) {
    const VacSt ts = vacStateFromText(se);
    const bool work = ts == VacSt::Cleaning || ts == VacSt::Paused || ts == VacSt::Returning ||
                      ts == VacSt::Error;
    if (st == VacSt::Na || work) st = ts;
    static char lastTxt[32];
    if (strncmp(lastTxt, se.state, sizeof(lastTxt) - 1)) {  // для отладки по Serial
      strlcpy(lastTxt, se.state, sizeof(lastTxt));
      Serial.printf("[vac] статус «%s» → %d, vacuum «%s»\n", se.state, (int)ts,
                    have ? e.state : "-");
    }
  }
  // «Пуск» отправлен, а HA ещё пишет «на базе» / «ожидает»: пылесос стоит на базе и
  // собирается выехать. Раньше «Пауза / Домой / Стоп» появлялись только с началом
  // движения — случайный пуск было не отменить. Теперь сразу после команды экран
  // показывает уборку («Запуск…»), пока HA не подтвердит работу или не выйдет срок.
  bool starting = false;
  if (g_vacStartPending) {
    const bool reported = (st == VacSt::Cleaning || st == VacSt::Paused ||
                           st == VacSt::Returning || st == VacSt::Error);
    if (reported || (millis() - g_vacSentMs) > VacStartGraceMs) {
      g_vacStartPending = false;
    } else if (online) {
      st = VacSt::Cleaning;
      starting = true;
    }
  }
  g_vacSt = st;
  const bool busy = (st == VacSt::Cleaning || st == VacSt::Paused || st == VacSt::Returning);
  // Подсветку отправленных комнат снимаем, когда уборка закончилась. Сразу после
  // команды HA ещё пару секунд пишет «docked» — это не конец, а ещё не начало,
  // поэтому без перехода в работу ждём до 2 минут.
  if (busy) g_vacWasBusy = true;
  else if (g_vacWasBusy || (millis() - g_vacSentMs) > 120000UL) {
    g_vacWasBusy = false;
    memset(g_vacSent, 0, sizeof(g_vacSent));
  }

  // Текущая комната (датчик интеграции Roborock): «сейчас» — она, «готово» — где уже был.
  // Пройденной комната считается после 20 с в ней: проезд через Коридор к цели не в счёт.
  const bool haveCur = online && g_cfg.vacuum.currentRoom.length();
  int cur = -1;
  EntityState cr;
  // Пока стоит на базе после «Пуска», датчик комнаты показывает базу — не верим ему
  if (haveCur && !starting && (st == VacSt::Cleaning || st == VacSt::Paused) &&
      snap(g_cfg.vacuum.currentRoom, cr) && !isNa(cr))
    cur = vacRoomByMap(cr.state);
  if (!busy) memset(g_vacVisited, 0, sizeof(g_vacVisited));
  if (cur != g_vacCur) {
    g_vacCur = cur;
    g_vacCurMs = millis();
  } else if (cur >= 0 && st == VacSt::Cleaning && millis() - g_vacCurMs > 20000UL) {
    g_vacVisited[cur] = true;
  }
  bool anySent = false;
  for (int i = 0; i < vacRoomN(); i++) anySent = anySent || g_vacSent[i];

  VacuumM& v = m.vac;
  setVal(v.battery, online ? vacBattery(e) : -1, ch);  // датчик заряда работает и без vacuum.*
  setVal(v.cleaning, st == VacSt::Cleaning, ch);
  setVal(v.paused, st == VacSt::Paused, ch);
  setVal(v.dot, st == VacSt::Paused ? VacDot::Yellow : st == VacSt::Error ? VacDot::Red
                : st == VacSt::Na ? VacDot::Dim : VacDot::Green, ch);
  // Чипы времени и площади (макет: «18 мин», «12 м²») — из датчиков, если заданы
  char c1[sizeof(g_vacChip1)], c2[sizeof(g_vacChip2)];
  const bool h1 = online && fmtCleanTime(c1, sizeof(c1));
  const bool h2 = online && fmtCleanArea(c2, sizeof(c2));
  if (h1) setBuf(g_vacChip1, sizeof(g_vacChip1), c1, v.chip1, ch); else setPtr(v.chip1, nullptr, ch);
  if (h2) setBuf(g_vacChip2, sizeof(g_vacChip2), c2, v.chip2, ch); else setPtr(v.chip2, nullptr, ch);

  const char* status = "Ожидает";
  const char* sub = "Готов к уборке";
  switch (st) {
    case VacSt::Na:
      // Состояние неизвестно, но команды HA принимает — выбор и «Пуск» не блокируем
      status = online ? "Нет данных" : "Нет связи";
      sub = online ? "Статус не приходит из HA" : "Нет связи с Home Assistant";
      break;
    case VacSt::Docked: status = "На базе"; break;
    case VacSt::Idle: break;
    case VacSt::Cleaning:
    case VacSt::Paused:
      status = starting ? "Запуск…" : (st == VacSt::Cleaning) ? "Чистит…" : "Пауза";
      sub = nullptr;  // список комнат — в своём буфере, ниже
      break;
    case VacSt::Returning:
      status = "Едет на базу";
      sub = "Уборка завершена";
      break;
    case VacSt::Error:
      status = "Ошибка";
      sub = "Проверьте пылесос";
      break;
  }
  setPtr(v.status, status, ch);
  // Подстроки как в макете: на базе — «Roborock S5 Max» / «Последняя уборка:» (+ чипы);
  // при уборке — «где убирает» / модель; иначе — пояснение / модель
  const bool idle = (st == VacSt::Docked || st == VacSt::Idle);
  if (idle) {
    setPtr(v.sub1, kVacModel, ch);
    setPtr(v.device, (h1 || h2) ? "Последняя уборка:" : "Готов к уборке", ch);
  } else {
    setPtr(v.device, kVacModel, ch);
  }
  if (idle) {
    // подстроки уже выставлены выше
  } else if (sub) {
    setPtr(v.sub1, sub, ch);
  } else {
    char names[sizeof(g_vacSub)];
    if (cur >= 0) snprintf(names, sizeof(names), "Сейчас: %s", g_cfg.vacuum.rooms[cur].name.c_str());
    else vacSentNames(names, sizeof(names));
    setBuf(g_vacSub, sizeof(g_vacSub), names, v.sub1, ch);
  }

  // Сетка: комнаты из конфига + «Все» последней ячейкой
  const int n = vacRoomN();
  // Блокируем выбор только во время уборки. При неизвестном состоянии (vacuum.* в HA
  // «unknown») раньше блокировали — и комнаты на экране не отмечались вовсе.
  const bool locked = busy || !online;
  for (int i = 0; i < n; i++) {
    VacRoomM& r = m.vacRooms[i];
    // Уборка (макет 5 / 5б): сейчас — зелёная (на паузе жёлтая), готово — ✓ тусклая,
    // в очереди — синяя. Без датчика текущей комнаты все отправленные — зелёные.
    const VacMark run = (st == VacSt::Paused) ? VacMark::Pau : VacMark::Active;
    VacMark mk = VacMark::None;
    if (!busy) mk = g_vacSel[i] ? VacMark::Sel : VacMark::None;
    else if (!haveCur) mk = g_vacSent[i] ? run : VacMark::None;
    else if (i == cur) mk = run;
    else if (g_vacVisited[i] && (!anySent || g_vacSent[i])) mk = VacMark::Done;
    else if (g_vacSent[i]) mk = VacMark::Sel;
    setPtr(r.name, g_cfg.vacuum.rooms[i].name.c_str(), ch);
    setVal(r.mark, mk, ch);
    setVal(r.locked, locked, ch);
  }
  if (n > 0) {
    VacRoomM& all = m.vacRooms[n];
    setPtr(all.name, "Все", ch);
    setVal(all.mark, VacMark::All, ch);
    setVal(all.locked, locked, ch);
  }
  setVal<uint8_t>(m.vacRoomCount, (uint8_t)(n > 0 ? n + 1 : 0), ch);

  // Кнопки: во время уборки — пауза/домой/стоп, на базе — «Домой» + «Пуск»
  VacCtrl c;
  if (st == VacSt::Cleaning || st == VacSt::Paused) {
    c.btnPause = c.btnDock = c.btnStop = true;
    c.dockEnabled = true;
  } else if (st == VacSt::Returning) {
    c.btnStop = true;
  } else {
    c.btnDock = c.btnGo = true;
    c.dockEnabled = (st != VacSt::Docked);  // на базе ехать некуда; неизвестно — разрешаем
  }
  VacCtrl& o = m.vacCtrl;
  setVal(o.btnPause, c.btnPause, ch);
  setVal(o.btnDock, c.btnDock, ch);
  setVal(o.btnStop, c.btnStop, ch);
  setVal(o.btnGo, c.btnGo, ch);
  setVal(o.dockEnabled, c.dockEnabled, ch);
  if (c.btnGo) {
    char go[sizeof(g_vacGo)];
    const int k = vacSelCount();
    if (k > 0 && k < n) snprintf(go, sizeof(go), "Пуск (%d)", k);
    else strlcpy(go, "Убрать везде", sizeof(go));
    setBuf(g_vacGo, sizeof(g_vacGo), go, o.goText, ch);
  } else {
    setPtr(o.goText, nullptr, ch);
  }
  return ch;
}

void vacMarkStart(int r) {
  memset(g_vacSent, 0, sizeof(g_vacSent));
  if (r >= 0 && r < (int)MaxVacRooms) g_vacSent[r] = true;
  g_vacSentMs = millis();
  g_vacWasBusy = false;
  g_vacStartPending = true;  // кнопки уборки — сразу, не ждём съезда с базы
}

/// «Пуск»: ничего не выбрано или выбрано всё — vacuum.start; одна комната — её кнопка
/// сегмента; несколько — одной командой app_segment_clean.
void vacStartSelected() {
  const int vi = findEntity(g_cfg.vacuum.entity);
  if (vi < 0) return;
  const int n = vacRoomN();
  const int k = vacSelCount();
  vacMarkStart(-1);
  int one = -1;  // единственная выбранная комната
  if (k == 1)
    for (int i = 0; i < n; i++)
      if (g_vacSel[i]) one = i;
  if (k == 0 || k == n) {
    ha::vacuumCmd(vi, ha::Vac::Start);
  } else if (one >= 0 && g_cfg.vacuum.rooms[one].script.length()) {
    // Одна комната со скриптом — тот же скрипт, что у Алисы
    g_vacSent[one] = true;
    ha::turnOn(findEntity(g_cfg.vacuum.rooms[one].script));
  } else if (k == 1 && [&] {
               for (int i = 0; i < n; i++)
                 if (g_vacSel[i]) return g_cfg.vacuum.rooms[i].button.length() > 0;
               return false;
             }()) {
    for (int i = 0; i < n; i++) {
      if (!g_vacSel[i]) continue;
      g_vacSent[i] = true;
      ha::press(findEntity(g_cfg.vacuum.rooms[i].button));
    }
  } else {
    uint8_t ids[ha::MaxSegments];
    int cnt = 0;
    for (int i = 0; i < n && cnt < ha::MaxSegments; i++) {
      if (!g_vacSel[i]) continue;
      const uint8_t id = vacSegOf(i);
      if (!id) {
        Serial.printf("[vac] нет номера сегмента в %s — комната пропущена\n",
                      g_cfg.vacuum.rooms[i].button.c_str());
        continue;
      }
      ids[cnt++] = id;
      g_vacSent[i] = true;
    }
    ha::vacuumSegments(vi, ids, cnt);
  }
  memset(g_vacSel, 0, sizeof(g_vacSel));
}


}  // namespace detail

using namespace detail;

// ── Действия на экране пылесоса ──


void onVacRoom(int i) {
  if (!g_haveCfg) { mock::toggleVacRoom(i); return; }
  const int n = vacRoomN();
  if (n == 0 || g_model.vacRooms[0].locked) return;  // во время уборки выбор закрыт
  if (i == n) {  // «Все»: всё выбрано — снять, иначе выбрать всё
    const bool all = vacSelCount() == n;
    for (int k = 0; k < n; k++) g_vacSel[k] = !all;
  } else if (i >= 0 && i < n) {
    g_vacSel[i] = !g_vacSel[i];
  } else {
    return;
  }
  updVacuum(g_model, ha::link() == ha::Link::Online);
  touch(dirty::Vac | dirty::Quick);
}

void onVacBtn(int k) {
  if (!g_haveCfg) {
    switch (k) {
      case 0: mock::vacTogglePause(); break;
      case 1: mock::vacGoHome(); break;
      case 2: mock::vacStop(); break;
      default: mock::vacStart(); break;
    }
    return;
  }
  const int vi = findEntity(g_cfg.vacuum.entity);
  if (vi < 0 || ha::link() != ha::Link::Online) return;
  // Пауза / Домой / Стоп во время запуска — отмена: дальше экран верит только HA
  if (k <= 2) g_vacStartPending = false;
  switch (k) {
    case 0:  // «Пауза» / «Продолжить»
      ha::vacuumCmd(vi, g_vacSt == VacSt::Cleaning ? ha::Vac::Pause : ha::Vac::Start);
      break;
    case 1: ha::vacuumCmd(vi, ha::Vac::Dock); break;
    case 2: ha::vacuumCmd(vi, ha::Vac::Stop); break;
    default: vacStartSelected(); break;
  }
  updVacuum(g_model, true);  // выбор сброшен, отправленные комнаты подсвечены
  touch(dirty::Vac | dirty::Quick);
}


}  // namespace binding
}  // namespace ui
}  // namespace panel
