/**
 * @file BindQuick.cpp
 * @brief Привязка нижней панели тайлов: состояние ячеек и действия по тапу.
 */
#include <Arduino.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "BindDetail.h"
#include "HaClient.h"
#include "UiBinding.h"
#include "UiIcons.h"
#include "UiMock.h"

namespace panel {
namespace ui {
namespace binding {
namespace detail {

// ── Quick-панель (нижние ячейки тайла) ──

char g_qTxt[MaxTiles][MaxQuick][24];  ///< подписи ячеек («Стоп · 78%» и т. п.)

/// Ячейки тайла: свои, иначе общая панель из корня конфига.
const std::vector<QuickCfg>& quickOf(int tile) {
  if (tile >= 0 && tile < (int)g_cfg.tiles.size() && !g_cfg.tiles[tile].quick.empty())
    return g_cfg.tiles[tile].quick;
  return g_cfg.quick;
}

/// Ячейка «Уборка комнаты»: номер сегмента из кнопки …_segment_N (Xiaomi Miot) или
/// vacuum.* с action «seg:N» (интеграция Roborock). 0 — ячейка не про комнату.
uint8_t quickSeg(const QuickCfg& q) {
  if (isDomain(q.entity, "button")) return segId(q.entity);
  if (isDomain(q.entity, "vacuum") && !strncmp(q.action.c_str(), "seg:", 4)) {
    const long v = strtol(q.action.c_str() + 4, nullptr, 10);
    return (v > 0 && v <= 255) ? (uint8_t)v : 0;
  }
  return 0;
}

/// Комната экрана пылесоса для ячейки «Уборка» (-1 — не из vacuum.rooms).
int quickRoom(const QuickCfg& q) {
  if (isDomain(q.entity, "button")) {
    const int r = vacRoomOf(q.entity);
    if (r >= 0) return r;
  }
  if (isDomain(q.entity, "script")) return vacRoomByScript(q.entity);
  return vacRoomBySeg(quickSeg(q));
}

/// Ячейка — уборка комнаты: сегмент, кнопка сегмента или скрипт комнаты из vacuum.rooms.
bool quickIsRoom(const QuickCfg& q) {
  return quickSeg(q) || (isDomain(q.entity, "script") && vacRoomByScript(q.entity) >= 0);
}

uint32_t quickIcon(const QuickCfg& q) {
  const String& s = q.icon;
  if (s == "tree") return icons::Tree;
  if (s == "strip") return icons::Strip;
  if (s == "garland" || s == "spark") return icons::Garland;  // spark — прежнее имя гирлянды
  if (s == "home") return icons::Home;
  if (s == "socket") return icons::Socket;
  if (s == "fan") return icons::Fan;
  if (s == "power") return icons::Power;
  if (s == "sun") return icons::Sun;
  if (s == "moon") return icons::Moon;
  if (s == "lock") return icons::Lock;
  if (s == "vac") return icons::Vac;
  if (s == "bulb") return icons::Bulb;
  // По умолчанию — по типу устройства (как в превью веб-редактора)
  if (quickIsRoom(q)) return icons::Vac;
  if (isDomain(q.entity, "vacuum")) return q.action == "dock" ? icons::Home : icons::Vac;
  if (segId(q.entity)) return icons::Vac;
  if (isDomain(q.entity, "fan")) return icons::Fan;
  return icons::Bulb;
}

/// Комната пылесоса с этой кнопкой сегмента (-1 — кнопка не из vacuum.rooms).
int vacRoomOf(const String& button) {
  for (int i = 0; i < vacRoomN(); i++)
    if (g_cfg.vacuum.rooms[i].button == button.c_str()) return i;
  return -1;
}


/// Подпись без имени в конфиге — по домену (имён HA панель не получает).
const char* quickName(const QuickCfg& q) {
  if (q.name.length()) return q.name.c_str();
  if (quickIsRoom(q)) return "Уборка";
  if (isDomain(q.entity, "vacuum"))
    return q.action == "dock" ? "Домой" : q.action == "pause" ? "Пауза" : "Пылесос";
  if (isDomain(q.entity, "scene")) return "Сцена";
  if (isDomain(q.entity, "script")) return "Сценарий";
  if (isDomain(q.entity, "fan")) return "Вентилятор";
  if (isDomain(q.entity, "button")) return segId(q.entity) ? "Уборка" : "Кнопка";
  return "Свет";
}

/// Состояние пылесоса для ячейки: свой vacuum.* — как на экране Коридора (с учётом
/// статус-датчика, когда vacuum.* в HA «unknown»), чужой — по его состоянию.
VacSt vacStOf(const String& id, const EntityState& e) {
  if (id == g_cfg.vacuum.entity.c_str() && g_vacSt != VacSt::Na) return g_vacSt;
  return vacState(e);
}

bool updQuick(Model& m, bool online) {
  bool ch = false;
  setVal(m.quickPerTile, true, ch);
  // Нет связи с HA — вместо ячеек плашка: термостат при этом работает сам
  // Неверный токен — отдельная подсказка: иначе «нет связи» выглядит как сбой сети
  const char* strip = !g_cfg.ha.host.length()
                          ? "Home Assistant не настроен — термостат работает автономно"
                      : ha::link() == ha::Link::Failed
                          ? "Home Assistant отклонил токен — проверьте настройки панели"
                          : "Нет связи с Home Assistant — термостат работает автономно";
  setVal(m.quick.autonomous, !online, ch);
  setPtr(m.quick.strip, online ? nullptr : strip, ch);
  if (!online) return ch;

  const int tiles = (int)g_cfg.tiles.size() < (int)MaxTiles ? (int)g_cfg.tiles.size() : (int)MaxTiles;
  for (int t = 0; t < tiles; t++) {
    const std::vector<QuickCfg>& qs = quickOf(t);
    for (int c = 0; c < (int)MaxQuick; c++) {
      QuickCellM& cell = m.tileCells[t][c];
      if (c >= (int)qs.size()) {  // ячейки нет: icon = 0 — виджет её прячет
        setVal<uint32_t>(cell.icon, 0, ch);
        continue;
      }
      const QuickCfg& q = qs[c];
      EntityState e;
      const bool have = snap(q.entity, e);
      // У сцены и кнопки состояние — время последнего запуска («unknown» до первого)
      const bool scene = isDomain(q.entity, "scene") || isDomain(q.entity, "button");
      CellSt st = CellSt::Off;
      const char* text = quickName(q);
      // Пылесос с unknown, но с известным состоянием экрана Коридора — не «недоступен»
      const bool vacKnown = isDomain(q.entity, "vacuum") && q.entity == g_cfg.vacuum.entity.c_str() &&
                            g_vacSt != VacSt::Na;
      if (!have || !strcmp(e.state, "unavailable") ||
          (!scene && !vacKnown && !strcmp(e.state, "unknown"))) {
        st = CellSt::Na;
      } else if (quickIsRoom(q)) {
        // «Уборка» комнаты: идёт уборка этой комнаты — зелёная, на паузе — жёлтая.
        // С датчиком текущей комнаты — пока пылесос в ней, без него — пока она в задании.
        const int r = quickRoom(q);
        const bool mine = r >= 0 && (g_vacCur >= 0 ? g_vacCur == r : g_vacSent[r]);
        if (mine && g_vacSt == VacSt::Cleaning) {
          st = CellSt::Running;
          if (!q.name.length() || q.name == "Уборка") text = "Уборка…";
        } else if (mine && g_vacSt == VacSt::Paused) {
          st = CellSt::Paused;
          text = "Пауза";
        }
      } else if (isDomain(q.entity, "vacuum") && q.action == "dock") {
        if (vacStOf(q.entity, e) == VacSt::Returning) st = CellSt::Running;  // едет на базу
      } else if (isDomain(q.entity, "vacuum") && q.action == "pause") {
        const VacSt vs = vacStOf(q.entity, e);
        if (vs == VacSt::Cleaning) st = CellSt::Running;
        else if (vs == VacSt::Paused) {
          st = CellSt::Paused;
          if (!q.name.length()) text = "Продолжить";
        }
      } else if (isDomain(q.entity, "vacuum")) {
        const VacSt vs = vacStOf(q.entity, e);
        if (vs == VacSt::Cleaning || vs == VacSt::Paused) {
          // Подпись — что сделает тап (+ заряд): убирает — «Пауза · 78%» зелёная,
          // на паузе — «Продолжить · 78%» жёлтая. Раньше было «Стоп», хотя тап ставит паузу.
          st = (vs == VacSt::Paused) ? CellSt::Paused : CellSt::Running;
          const int b = vacBattery(e);
          const char* w = (vs == VacSt::Paused) ? "Продолжить" : "Пауза";
          char buf[24];
          // «Продолжить · 100%» не влезает ни в буфер, ни в ячейку — на паузе без заряда
          if (b >= 0 && vs != VacSt::Paused) snprintf(buf, sizeof(buf), "%s · %d%%", w, b);
          else strlcpy(buf, w, sizeof(buf));
          setBuf(g_qTxt[t][c], sizeof(g_qTxt[t][c]), buf, cell.text, ch);
          text = nullptr;
        }
      } else if (!scene && !strcmp(e.state, "on")) {
        st = CellSt::On;
      }
      if (text) setPtr(cell.text, text, ch);
      setVal(cell.st, st, ch);
      setVal(cell.icon, quickIcon(q), ch);
    }
  }
  return ch;
}


}  // namespace detail

using namespace detail;

// ── Действия нижней панели ──

void onQuick(int tile, int cell) {
  if (!g_haveCfg) { mock::toggleQuick(cell); return; }
  if (ha::link() != ha::Link::Online) return;
  const std::vector<QuickCfg>& qs = quickOf(tile);
  if (cell < 0 || cell >= (int)qs.size()) return;
  if (tile >= 0 && tile < (int)MaxTiles && cell < (int)MaxQuick &&
      g_model.tileCells[tile][cell].st == CellSt::Na) {
    return;  // недоступное устройство не трогаем
  }
  const QuickCfg& q = qs[cell];
  const int i = findEntity(q.entity);
  if (i < 0) return;
  if (isDomain(q.entity, "vacuum") && quickSeg(q)) {
    // «Уборка» комнаты (Roborock): пылесос работает — пауза / продолжить, иначе — уборка
    // этой комнаты одной командой app_segment_clean
    if (g_vacSt == VacSt::Cleaning || g_vacSt == VacSt::Paused) {
      g_vacStartPending = false;  // пауза во время запуска — отмена
      ha::vacuumCmd(i, g_vacSt == VacSt::Cleaning ? ha::Vac::Pause : ha::Vac::Start);
      return;
    }
    const uint8_t seg = quickSeg(q);
    vacMarkStart(quickRoom(q));  // кнопки уборки — сразу, не ждём съезда с базы
    ha::vacuumSegments(i, &seg, 1);
  } else if (isDomain(q.entity, "vacuum")) {
    EntityState e;
    haCache().snapshot(i, e);
    // Состояние — как на экране Коридора (vacuum.* у Xiaomi бывает «unknown»).
    // Тап: убирает — пауза; на паузе — продолжить; иначе — пуск. Домой — двойной тап.
    const VacSt vs = vacStOf(q.entity, e);
    const bool mine = (q.entity == g_cfg.vacuum.entity);  // пылесос экрана Коридора
    if (q.action == "dock") {
      if (mine) g_vacStartPending = false;  // «Домой» во время запуска — отмена
      ha::vacuumCmd(i, ha::Vac::Dock);
    } else if (vs == VacSt::Cleaning) {
      if (mine) g_vacStartPending = false;
      ha::vacuumCmd(i, ha::Vac::Pause);
    } else {
      if (mine && vs != VacSt::Paused) {
        // Новый пуск (не «продолжить»): кнопки уборки — сразу, как у «Пуск» в Коридоре
        vacMarkStart(-1);
      }
      ha::vacuumCmd(i, ha::Vac::Start);
    }
  } else if (isDomain(q.entity, "script") && quickIsRoom(q) && vacEnabled()) {
    // Скрипт уборки комнаты: пылесос работает — пауза / продолжить, иначе — сам скрипт
    if (g_vacSt == VacSt::Cleaning || g_vacSt == VacSt::Paused) {
      g_vacStartPending = false;
      const int vi = findEntity(g_cfg.vacuum.entity);
      if (vi >= 0) ha::vacuumCmd(vi, g_vacSt == VacSt::Cleaning ? ha::Vac::Pause : ha::Vac::Start);
      return;
    }
    vacMarkStart(quickRoom(q));  // кнопки уборки — сразу, не ждём съезда с базы
    ha::turnOn(i);
  } else if (isDomain(q.entity, "scene") || isDomain(q.entity, "script")) {
    ha::turnOn(i);
  } else if (isDomain(q.entity, "button") && segId(q.entity) && vacEnabled() &&
             (g_vacSt == VacSt::Cleaning || g_vacSt == VacSt::Paused)) {
    // «Уборка» комнаты, когда пылесос уже работает: тап — пауза / продолжить
    g_vacStartPending = false;
    const int vi = findEntity(g_cfg.vacuum.entity);
    if (vi >= 0) ha::vacuumCmd(vi, g_vacSt == VacSt::Cleaning ? ha::Vac::Pause : ha::Vac::Start);
  } else if (isDomain(q.entity, "button")) {
    // Кнопка сегмента — уборка этой комнаты; отмечаем её, как при «Пуск» на экране пылесоса
    const int r = vacRoomOf(q.entity);
    if (r >= 0) vacMarkStart(r);  // кнопки уборки — сразу, не ждём съезда с базы
    ha::press(i);
  } else {
    ha::toggle(i);
  }
}

bool quickHasState(int tile, int cell) {
  if (!g_haveCfg) return true;  // демо-сцена меняет вид сразу
  const std::vector<QuickCfg>& qs = quickOf(tile);
  if (cell < 0 || cell >= (int)qs.size()) return false;
  const QuickCfg& q = qs[cell];
  if (quickIsRoom(q)) return true;  // «Уборка» комнаты станет зелёной, когда пылесос поедет
  return !(isDomain(q.entity, "scene") || isDomain(q.entity, "script") ||
           isDomain(q.entity, "button"));
}

bool quickIsVacuum(int tile, int cell) {
  if (!g_haveCfg) return false;
  const std::vector<QuickCfg>& qs = quickOf(tile);
  if (cell < 0 || cell >= (int)qs.size()) return false;
  const String& id = qs[cell].entity;
  return isDomain(id, "vacuum") || quickIsRoom(qs[cell]);
}

void onQuickDouble(int tile, int cell) {
  if (!quickIsVacuum(tile, cell) || ha::link() != ha::Link::Online) return;
  const QuickCfg& q = quickOf(tile)[cell];
  // Пылесос ячейки, а у «Уборки» (кнопки сегмента) — пылесос экрана Коридора
  const int vi = findEntity(isDomain(q.entity, "vacuum") ? q.entity : g_cfg.vacuum.entity);  // «Уборка» — пылесос Коридора
  if (vi >= 0) {
    g_vacStartPending = false;  // «Домой» во время запуска — отмена
    ha::vacuumCmd(vi, ha::Vac::Dock);
  }
}


}  // namespace binding
}  // namespace ui
}  // namespace panel
