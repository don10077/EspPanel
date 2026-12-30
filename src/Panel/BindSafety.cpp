/**
 * @file BindSafety.cpp
 * @brief Привязка окон «Отопление» и «Безопасность»: котёл и зоны, протечки, краны,
 *        CO и метан, тревога в шапке.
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

// ── Отопление: котёл, режим котла, зоны (окно по тапу на «котёл») ──

char g_heatMode[24] = "";

/// Сущность котла: из блока «Отопление», иначе из шапки (status.boiler).
const String& boilerId() {
  return g_cfg.heating.boiler.length() ? g_cfg.heating.boiler : g_cfg.status.boiler;
}

bool updHeating(Model& m) {
  bool ch = false;
  HeatingM& h = m.heat;
  EntityState e;
  const bool bHave = snap(boilerId(), e) && !isNa(e);
  setVal(h.boilerNa, !bHave, ch);
  setVal(h.boilerOn, bHave && !strcmp(e.state, "on"), ch);

  if (g_cfg.heating.mode.length() && snap(g_cfg.heating.mode, e) && !isNa(e))
    setBuf(g_heatMode, sizeof(g_heatMode), e.state, h.mode, ch);
  else
    setPtr(h.mode, nullptr, ch);

  const int n = (int)g_cfg.heating.zones.size() < 8 ? (int)g_cfg.heating.zones.size() : 8;
  setVal<uint8_t>(h.zoneCount, (uint8_t)n, ch);
  bool any = false;
  for (int i = 0; i < n; i++) {
    const ZoneCfg& z = g_cfg.heating.zones[i];
    const bool heat = snap(z.entity, e) && !strcmp(e.state, "on");
    EntityState t;
    const bool tog = z.toggle.length() > 0;
    // Без выключателя зона считается включённой (её нечем выключить с панели)
    const bool on = tog ? (snap(z.toggle, t) && !strcmp(t.state, "on")) : true;
    any |= heat;
    setPtr(h.zones[i], z.name.c_str(), ch);
    setVal(h.zHeat[i], heat, ch);
    setVal(h.zOn[i], on, ch);
    setVal(h.zToggle[i], tog, ch);
  }
  setVal(h.anyHeat, any, ch);
  return ch;
}


// ── Безопасность: протечки, краны, CO и метан; тревога в шапке ──

char g_alarm[2][96] = {"", ""};  ///< текст тревоги в шапке (два буфера, см. ниже)
int g_alarmBuf = 0;
char g_alarmHidden[96] = "";  ///< тревога, скрытая кнопкой «Скрыть» (до её снятия)

/// Состояние «опасно» у текстового статуса датчика CO («БЕЗОПАСНО» — норма).
bool coStatusBad(const EntityState& e) {
  if (isNa(e)) return false;
  static const char* const kOk[] = {"БЕЗОПАСНО", "Безопасно", "safe", "ok", "normal", "off",
                                    "Норма", "норма"};
  for (const char* s : kOk)
    if (!strcmp(e.state, s)) return false;
  return true;
}

bool updSecurity(Model& m) {
  bool ch = false;
  SecurityM& s = m.sec;
  const SafetyCfg& sf = g_cfg.safety;
  EntityState e;

  // Зоны защиты: тревога — красная, мониторинг выключен — «выкл»
  const char* leakZone = nullptr;
  bool protectOff = false;
  for (int i = 0; i < 6; i++) {
    if (i >= (int)sf.zones.size()) {
      setPtr(s.zones[i], nullptr, ch);
      continue;
    }
    const ZoneCfg& z = sf.zones[i];
    ZoneSt st = ZoneSt::Ok;
    if (!snap(z.entity, e) || isNa(e)) st = ZoneSt::Off;
    else if (!strcmp(e.state, "on")) st = ZoneSt::Bad;
    EntityState t;
    if (st == ZoneSt::Ok && z.toggle.length() && snap(z.toggle, t) && !strcmp(t.state, "off"))
      st = ZoneSt::Off;
    if (st == ZoneSt::Bad && !leakZone) leakZone = z.name.c_str();
    setPtr(s.zones[i], z.name.c_str(), ch);
    setVal(s.zoneSt[i], st, ch);
    setVal(s.zoneToggle[i], z.toggle.length() > 0, ch);
    if (st == ZoneSt::Off && z.toggle.length()) protectOff = true;  // мониторинг выключен
  }
  // Датчики из status.leaks (шапка) — тоже протечка, даже если зоны не заданы
  for (const DeviceCfg& d : g_cfg.status.leaks) {
    if (leakZone) break;
    if (snap(d.entity, e) && !strcmp(e.state, "on")) leakZone = d.name.c_str();
  }
  setVal(s.protectOff, protectOff, ch);
  setVal(s.leak, leakZone != nullptr, ch);
  setVal(s.pillLeak, leakZone != nullptr, ch);
  setPtr(s.leakZone, leakZone, ch);

  // Краны: switch «on» = открыт (привод WaterV3), «off» = закрыт
  bool anyClosed = false;
  for (int i = 0; i < 2; i++) {
    if (i >= (int)sf.valves.size()) {
      setPtr(s.valves[i], nullptr, ch);
      continue;
    }
    const DeviceCfg& d = sf.valves[i];
    const bool have = snap(d.entity, e) && !isNa(e);
    const bool closed = have && strcmp(e.state, "on") != 0;
    anyClosed |= closed;
    setPtr(s.valves[i], d.name.length() ? d.name.c_str() : "Кран", ch);
    setVal(s.valveNa[i], !have, ch);
    setVal(s.valveClosed[i], closed, ch);
  }
  // После протечки (датчик ещё в тревоге) краны открываются только удержанием 2 с;
  // без тревоги закрытый кран открывается обычной кнопкой на его плитке.
  setVal(s.hold, anyClosed && leakZone != nullptr, ch);
  setVal(s.holdProgress, 0.0f, ch);

  // Воздух
  float v = 0;
  const bool coOk = snap(sf.coLevel, e) && !isNa(e) && stateNum(e, v);
  setVal(s.coValid, coOk, ch);
  if (coOk) setVal(s.co, (int)lroundf(v), ch);
  bool coBad = coOk && v >= 50.0f;  // 50 ppm — порог тревоги бытовых датчиков CO
  if (snap(sf.coStatus, e) && coStatusBad(e)) coBad = true;
  setVal(s.coBad, coBad, ch);

  const bool gasOk = snap(sf.gasLevel, e) && !isNa(e) && stateNum(e, v);
  setVal(s.gasValid, gasOk, ch);
  if (gasOk) setVal(s.gas, v, ch);
  const bool gasBad = snap(sf.gasAlarm, e) && !strcmp(e.state, "on");
  setVal(s.gasBad, gasBad, ch);

  // Тревога в шапке: газ важнее воды
  char txt[96] = "";  // кириллица — 2 байта на букву
  uint32_t ico = icons::Alert;
  if (coBad) { strlcpy(txt, "Угарный газ", sizeof(txt)); ico = icons::Warn; }
  else if (gasBad) { strlcpy(txt, "Утечка газа", sizeof(txt)); ico = icons::Warn; }
  else if (leakZone) snprintf(txt, sizeof(txt), "Протечка: %s", leakZone);
  if (!txt[0]) g_alarmHidden[0] = '\0';  // тревога снята — следующая снова покажется
  const bool show = txt[0] && strcmp(txt, g_alarmHidden) != 0;
  if (show) {
    // Шапка перерисовывает тревогу при смене указателя, поэтому новый текст
    // пишем в другой буфер, а не поверх показанного.
    if (!m.header.alarm || strcmp(m.header.alarm, txt) != 0) {
      g_alarmBuf ^= 1;
      strlcpy(g_alarm[g_alarmBuf], txt, sizeof(g_alarm[0]));
      m.header.alarm = g_alarm[g_alarmBuf];
      ch = true;
    }
    setVal(m.header.alarmIcon, ico, ch);
  } else {
    setPtr(m.header.alarm, nullptr, ch);
  }
  return ch;
}


}  // namespace detail

using namespace detail;

// ── Действия в окнах «Безопасность» и «Отопление» ──

void onSecReset() {
  if (!g_haveCfg) { mock::securityZoneTap(-1); return; }
  if (ha::link() != ha::Link::Online) return;
  ha::press(findEntity(g_cfg.safety.reset));
}

void onSecOpenWater() {
  if (!g_haveCfg) { mock::securityZoneTap(-1); return; }
  if (ha::link() != ha::Link::Online) return;
  // Сначала сброс тревоги (иначе контроллер снова закроет краны), затем открыть закрытые
  ha::press(findEntity(g_cfg.safety.reset));
  for (int k = 0; k < 2 && k < (int)g_cfg.safety.valves.size(); k++) {
    if (g_model.sec.valveClosed[k]) ha::turnOn(findEntity(g_cfg.safety.valves[k].entity));
  }
}

void onSecValve(int i) {
  if (!g_haveCfg) return;
  if (ha::link() != ha::Link::Online) return;
  if (i < 0 || i >= 2 || i >= (int)g_cfg.safety.valves.size()) return;
  const SecurityM& s = g_model.sec;
  if (s.valveNa[i]) return;
  const int e = findEntity(g_cfg.safety.valves[i].entity);
  if (!s.valveClosed[i]) {
    ha::turnOff(e);  // закрыть — всегда можно, сразу
  } else if (!s.leak) {
    ha::turnOn(e);   // открыть — только когда протечки нет (иначе — удержанием)
  }
}

void onSecZone(int i) {
  if (!g_haveCfg) { mock::securityZoneTap(i); return; }
  if (ha::link() != ha::Link::Online) return;
  if (i < 0 || i >= 6 || i >= (int)g_cfg.safety.zones.size()) return;
  if (g_model.sec.zoneSt[i] == ZoneSt::Bad) return;  // тревогу выключением зоны не гасим
  ha::toggle(findEntity(g_cfg.safety.zones[i].toggle));
}

void onHeatBoiler() {
  if (!g_haveCfg || ha::link() != ha::Link::Online) return;
  if (g_model.heat.boilerNa) return;
  ha::toggle(findEntity(boilerId()));
}

void onHeatMode() {
  if (!g_haveCfg || ha::link() != ha::Link::Online) return;
  if (!g_cfg.heating.mode.length()) return;
  ha::selectNext(findEntity(g_cfg.heating.mode));
}

void onHeatZone(int i) {
  if (!g_haveCfg || ha::link() != ha::Link::Online) return;
  if (i < 0 || i >= (int)g_cfg.heating.zones.size()) return;
  const String& t = g_cfg.heating.zones[i].toggle;
  if (t.length()) ha::toggle(findEntity(t));
}

void onAlarmHide() {
  if (!g_haveCfg) { mock::dismissAlarm(); return; }
  if (g_model.header.alarm) strlcpy(g_alarmHidden, g_model.header.alarm, sizeof(g_alarmHidden));
  g_model.header.alarm = nullptr;
  touch(dirty::Header | dirty::Sec);
}


}  // namespace binding
}  // namespace ui
}  // namespace panel
