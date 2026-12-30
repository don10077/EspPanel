/**
 * @file BindDetail.h
 * @brief Внутренности привязки «конфиг + кэш HA → модель UI», общие для её частей.
 *
 * Привязка разбита по экранам: UiBinding.cpp (тайлы, дайял, refresh), BindVacuum.cpp
 * (пылесос), BindQuick.cpp (нижняя панель), BindSafety.cpp (отопление и безопасность).
 * Здесь — общее состояние и помощники. Снаружи привязки этот файл не подключается:
 * публичный интерфейс — UiBinding.h.
 */
#pragma once

#include <Arduino.h>
#include <string.h>

#include "HaCache.h"
#include "PanelConfig.h"
#include "UiModel.h"

namespace panel {
namespace ui {
namespace binding {
namespace detail {

// ── Конфигурация ──

extern PanelCfg g_cfg;   ///< копия конфигурации панели из /panel.json
extern bool g_haveCfg;   ///< конфиг получен (иначе UI живёт на моке)

// ── Доступ к кэшу HA ──

/**
 * @brief Индекс сущности в кэше HA или -1.
 * @param id строка из g_cfg (адрес стабилен: результат кэшируется по нему)
 */
int findEntity(const String& id);

/// Сущность в HA есть, но не отвечает (или состояние ещё не пришло).
inline bool isNa(const EntityState& e) {
  return !strcmp(e.state, "unavailable") || !strcmp(e.state, "unknown");
}

/// Снимок сущности по entity_id; false — не настроена или её нет в кэше.
bool snap(const String& id, EntityState& e);

/// Число из состояния датчика ("23.4"); false — не число.
bool stateNum(const EntityState& e, float& out);

/// entity_id из домена dom («light.kitchen» и «light»).
inline bool isDomain(const String& id, const char* dom) {
  const size_t n = strlen(dom);
  return id.length() > n && strncmp(id.c_str(), dom, n) == 0 && id[n] == '.';
}

// ── Запись в модель: меняем поле только при отличии и отмечаем изменение ──

/// Указатель на строку модели: меняем только при отличии (иначе лишняя перерисовка).
inline void setPtr(const char*& field, const char* v, bool& ch) {
  if (field != v) { field = v; ch = true; }
}

/// Текст в собственном буфере + указатель модели на него.
inline void setBuf(char* buf, size_t n, const char* v, const char*& field, bool& ch) {
  if (strcmp(buf, v) != 0) { strlcpy(buf, v, n); ch = true; }
  setPtr(field, buf, ch);
}

template <class T>
inline void setVal(T& field, T v, bool& ch) {
  if (field != v) { field = v; ch = true; }
}

// ── Пылесос (BindVacuum.cpp) — нужен и нижней панели ──

/// Состояние vacuum.* в HA, сведённое к тому, что различает экран.
enum class VacSt : uint8_t { Na, Docked, Idle, Cleaning, Paused, Returning, Error };

VacSt vacState(const EntityState& e);

extern bool g_vacSel[MaxVacRooms];   ///< комнаты, выбранные на экране (до пуска)
extern bool g_vacSent[MaxVacRooms];  ///< комнаты, отправленные в текущую уборку
extern int g_vacCur;                 ///< комната из датчика текущей комнаты (-1 — нет)
extern bool g_vacWasBusy;            ///< на прошлом обновлении пылесос был в работе
extern uint32_t g_vacSentMs;         ///< когда отправили команду
extern VacSt g_vacSt;                ///< последнее состояние (для кнопок и ячеек)
extern bool g_vacStartPending;       ///< «Пуск» отправлен, HA ещё не подтвердил работу

int vacRoomN();                         ///< комнат в сетке (без «Все»)
bool vacEnabled();                      ///< есть экран пылесоса (тайл + сущность)
uint8_t segId(const String& btn);       ///< номер сегмента из button.…_segment_N
int vacRoomByScript(const String& id);  ///< комната со скриптом уборки id
int vacRoomBySeg(uint8_t seg);          ///< комната по номеру сегмента
int vacRoomOf(const String& button);    ///< комната с этой кнопкой сегмента
int vacBattery(const EntityState& vac); ///< заряд, -1 — неизвестно

/// Отметить начало уборки: одна комната r (или -1 — без подсветки комнат).
void vacMarkStart(int r);

/// Экран пылесоса из кэша HA. @return true — модель изменилась.
bool updVacuum(Model& m, bool online);

// ── Нижняя панель (BindQuick.cpp) ──

/// Ячейки тайла: свои, иначе общая панель из корня конфига.
const std::vector<QuickCfg>& quickOf(int tile);

/// @return true — модель изменилась.
bool updQuick(Model& m, bool online);

// ── Отопление и безопасность (BindSafety.cpp) ──

/// Сущность котла: из блока «Отопление», иначе из шапки (status.boiler).
const String& boilerId();

/// @return true — модель изменилась.
bool updHeating(Model& m);

/// @return true — модель изменилась (в т. ч. тревога в шапке).
bool updSecurity(Model& m);

}  // namespace detail
}  // namespace binding
}  // namespace ui
}  // namespace panel
