/**
 * @file UiBinding.cpp
 * @brief Ядро привязки: тайлы, дайял термостата (свой и climate.* из HA), refresh.
 *
 * Экраны пылесоса, нижней панели и окон «Безопасность»/«Отопление» — в BindVacuum.cpp,
 * BindQuick.cpp и BindSafety.cpp; общее состояние — BindDetail.h.
 */
#include "UiBinding.h"

#include <Arduino.h>
#include <WiFi.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <unordered_map>

#include "BindDetail.h"
#include "HaCache.h"
#include "HaClient.h"
#include "Thermostat.h"
#include "UiMock.h"
#include "UiWeather.h"
#include "../Version.h"

namespace th = panel::thermostat;

namespace panel {
namespace ui {
namespace binding {
namespace detail {

PanelCfg g_cfg;
bool g_haveCfg = false;

namespace {

/// Запись кэша индексов: хэш строки защищает от чужой строки по тому же адресу.
struct IdxSlot {
  uint32_t hash;
  int idx;
};

/// Кэш findEntity: адрес строки из g_cfg → индекс в haCache. Раньше каждый refresh
/// (3 раза в секунду) делал десятки линейных поисков strcmp по 96 записям.
std::unordered_map<const String*, IdxSlot> g_idx;

/// FNV-1a: быстрый хэш entity_id.
uint32_t fnv1a(const char* s) {
  uint32_t h = 2166136261u;
  while (*s) h = (h ^ (uint8_t)*s++) * 16777619u;
  return h;
}

}  // namespace

int findEntity(const String& id) {
  if (id.length() == 0) return -1;
  const uint32_t h = fnv1a(id.c_str());
  auto it = g_idx.find(&id);
  if (it != g_idx.end() && it->second.hash == h) return it->second.idx;
  // Сущности регистрируются до старта HA-клиента и потом не меняются: индекс стабилен
  const int i = haCache().find(id.c_str());
  g_idx[&id] = IdxSlot{h, i};
  return i;
}

bool snap(const String& id, EntityState& e) {
  const int i = findEntity(id);
  return i >= 0 && haCache().snapshot(i, e);
}

bool stateNum(const EntityState& e, float& out) {
  char* end = nullptr;
  const float v = strtof(e.state, &end);
  if (!end || end == e.state || *end != '\0') return false;
  out = v;
  return true;
}

}  // namespace detail

using namespace detail;

namespace {

uint32_t g_modeHoldMs = 0;    ///< до этого времени режим не тянем из HA: ждём подтверждения
uint32_t g_targetHoldMs = 0;  ///< до этого времени уставку не тянем из HA: ждём эхо команды
bool g_targetDirty = false;   ///< уставка изменена на экране, но ещё не отправлена

/// Имена тайлов мока, пока в конфиге нет своих (как в UiMock).
const char* const kMockNames[3] = {"Коридор", "Кухня", "Спальня"};

/// Является ли состояние hvac-режимом климата (без off: в сегменте его нет).
bool stateHasMode(const char* s) {
  return !strcmp(s, "heat") || !strcmp(s, "auto") || !strcmp(s, "eco");
}

/// Состояние HA → режим панели («heat» и прочее — Ручной).
HvacMode modeFromState(const char* s) {
  if (!strcmp(s, "auto")) return HvacMode::Auto;
  if (!strcmp(s, "eco")) return HvacMode::Eco;
  return HvacMode::Manual;
}

/// Режим панели → бит hvac::* для climate.set_hvac_mode.
uint8_t hvacBit(HvacMode m) {
  switch (m) {
    case HvacMode::Auto: return hvac::Auto;
    case HvacMode::Eco: return hvac::Eco;
    default: return hvac::Heat;
  }
}

/// Режим собственного термостата панели → режим дайяла и обратно.
/// «Выкл» показываем как Ручной: включение и выключение — из веба и HA.
HvacMode modeFromTh(th::Mode m) {
  switch (m) {
    case th::Mode::Auto: return HvacMode::Auto;
    case th::Mode::Eco: return HvacMode::Eco;
    default: return HvacMode::Manual;
  }
}

th::Mode modeToTh(HvacMode m) {
  switch (m) {
    case HvacMode::Auto: return th::Mode::Auto;
    case HvacMode::Eco: return th::Mode::Eco;
    default: return th::Mode::Manual;
  }
}

/// Имя тайла: из конфига, иначе из мока. У экрана собственного термостата имя берётся
/// из «Отображаемого имени» панели (Настройки → Система) — это название комнаты.
const char* nameOf(int idx) {
  if (g_haveCfg && idx >= 0 && idx < (int)g_cfg.tiles.size()) {
    const TileCfg& t = g_cfg.tiles[idx];
    if (t.type == TileType::Thermostat && t.climate.length() == 0 && g_cfg.name.length())
      return g_cfg.name.c_str();
    return t.name.c_str();
  }
  if (idx >= 0 && idx < 3) return kMockNames[idx];
  return "";
}

/// Тайл с дайялом термостата (из конфига).
bool isDialTile(int tile) {
  return g_haveCfg && tile >= 0 && tile < (int)g_cfg.tiles.size() &&
         g_cfg.tiles[tile].type == TileType::Thermostat;
}

/// Тайл «Термостат» без climate.* — это собственный термостат панели (SHT41 + реле).
bool isOwnTile(int tile) { return isDialTile(tile) && g_cfg.tiles[tile].climate.length() == 0; }

/// Индекс climate-сущности тайла в кэше HA (-1 — нет).
int climateOf(int tile) {
  if (!isDialTile(tile) || isOwnTile(tile)) return -1;
  return findEntity(g_cfg.tiles[tile].climate);
}

/// Индекс climate-сущности текущего тайла в кэше HA (-1 — нет).
int currentClimate() { return climateOf(g_model.tile); }

/// Текущий тайл — собственный термостат панели.
bool ownThermostat() { return isOwnTile(g_model.tile); }

/// Отправить текущую уставку в HA (если связь есть).
void sendTarget() {
  const int i = currentClimate();
  if (i >= 0 && ha::link() == ha::Link::Online) ha::setTemperature(i, g_model.dial.target);
}

// ── Обновления дайяла из кэша HA и термостата (true — что-то изменилось) ──

/// Улица: температура (атрибут weather.* или тело sensor.*) и значок погоды.
/// Сущности нет (не настроена или не пришла из HA) — прочерк и нейтральный значок,
/// а не демонстрационные −5° с солнцем.
bool updOutdoor(DialM& dm) {
  bool ch = false;
  const int i = findEntity(g_cfg.status.outdoor);
  EntityState e;
  if (i < 0 || !haCache().snapshot(i, e)) {
    if (dm.outdoorValid) { dm.outdoorValid = false; ch = true; }
    if (dm.outIcon != WxState::NoData) { dm.outIcon = WxState::NoData; ch = true; }
    return ch;
  }

  const bool weather = strncmp(g_cfg.status.outdoor.c_str(), "weather.", 8) == 0;
  bool valid = false;
  float t = dm.outdoor;
  WxState ic = WxState::NoData;  // sensor.* (не weather.*) — нейтральное облако
  if (weather) {
    ic = weather::fromHa(e.state);
    if (!isnan(e.setTemp)) { t = e.setTemp; valid = true; }
  } else if (!isnan(e.setTemp)) {  // sensor.* с атрибутом temperature
    t = e.setTemp;
    valid = true;
  } else {  // иначе температура лежит в состоянии
    char* end = nullptr;
    const float v = strtof(e.state, &end);
    if (end && end != e.state && *end == '\0') { t = v; valid = true; }
  }
  if (valid != dm.outdoorValid) { dm.outdoorValid = valid; ch = true; }
  if (valid && t != dm.outdoor) { dm.outdoor = t; ch = true; }
  if (ic != dm.outIcon) { dm.outIcon = ic; ch = true; }
  return ch;
}

/// Котёл: on/off/нет связи. Не настроен или нет в кэше — «выкл», а не демо-«греет».
bool updBoiler(DialM& dm) {
  bool ch = false;
  const String& id = g_cfg.status.boiler.length() ? g_cfg.status.boiler : g_cfg.heating.boiler;
  const int i = id.length() ? findEntity(id) : -1;
  EntityState e;
  if (i < 0 || !haCache().snapshot(i, e)) {
    if (dm.boiler != Boiler::Off) { dm.boiler = Boiler::Off; ch = true; }
    return ch;
  }
  Boiler b;
  if (!strcmp(e.state, "unavailable") || !strcmp(e.state, "unknown")) b = Boiler::Na;
  else b = (strcmp(e.state, "on") == 0) ? Boiler::On : Boiler::Off;
  if (b != dm.boiler) { dm.boiler = b; ch = true; }
  return ch;
}

/// Дайял тайла с climate.*: уставка, текущая, запрос тепла, hvac-режим.
/// Своего термостата не касается — тот обновляется в refresh() и без HA.
bool updClimate(DialM& dm, int i, bool current) {
  bool ch = false;
  EntityState e;
  // Сущности нет в кэше (нет в HA или ещё не пришла): данных не выдумываем.
  // Мок-значения не оставляем — иначе «горит подогрев» у чужой сущности.
  if (i < 0 || !haCache().snapshot(i, e)) {
    if (dm.heat) { dm.heat = false; ch = true; }
    if (dm.showSched) { dm.showSched = false; ch = true; }
    if (dm.trend != Trend::None) { dm.trend = Trend::None; ch = true; }
    if (dm.off) { dm.off = false; ch = true; }
    return ch;
  }
  // Выключен в HA — на экране так же, как свой термостат в «Выкл»
  const bool off = !strcmp(e.state, "off");
  if (off != dm.off) { dm.off = off; ch = true; }

  // Расписание и история климата HA неизвестны — мок-значения не показываем.
  // Влажности у climate-сущности тоже нет: на экране прочерк.
  if (dm.showSched) { dm.showSched = false; ch = true; }
  if (dm.trend != Trend::None) { dm.trend = Trend::None; ch = true; }
  if (dm.humidityValid) { dm.humidityValid = false; ch = true; }
  // Пока пользователь правит уставку, руку не отбиваем — вернёмся после apply-таймера.
  // После отправки уставки ждём эхо HA (g_targetHoldMs), иначе на миг вернётся старая.
  // (int32_t)(a - b) < 0 — «a раньше b» без сбоя при переполнении millis (~49 дней)
  const bool holdTarget =
      current && (dm.editing || (int32_t)(millis() - g_targetHoldMs) < 0);
  if (!holdTarget && !isnan(e.setTemp) && e.setTemp != dm.target) {
    dm.target = e.setTemp;
    ch = true;
  }
  if (!isnan(e.curTemp) && e.curTemp != dm.current) {
    dm.current = e.curTemp;
    ch = true;
  }
  const bool heat = strcmp(e.action, "heating") == 0;
  if (heat != dm.heat) { dm.heat = heat; ch = true; }

  if ((!current || (int32_t)(millis() - g_modeHoldMs) >= 0) && stateHasMode(e.state)) {
    const HvacMode md = modeFromState(e.state);
    if (md != dm.mode) { dm.mode = md; ch = true; }
  }
  return ch;
}

/// Тренд по истории термостата: средняя текущего слота против слота ~час назад
/// (порог 0,3 °C). Без истории — стрелку не показываем. Пересчёт раз в минуту.
Trend trendOf() {
  static uint32_t atMs = 0;
  static Trend cached = Trend::None;
  const uint32_t now = millis();
  if (atMs && (now - atMs) < 60000) return cached;
  atMs = now;

  static int16_t t10[th::HistorySlots];
  static uint8_t heat[th::HistorySlots];
  const int cur = th::history(t10, heat);
  cached = Trend::None;
  if (cur >= 0 && cur < th::HistorySlots && t10[cur] != INT16_MIN) {
    for (int back = 12; back <= 24; back++) {  // час назад, ищем свежий слот (до двух)
      int k = cur - back;
      if (k < 0) k += th::HistorySlots;
      if (t10[k] == INT16_MIN) continue;
      const int d = (int)t10[cur] - (int)t10[k];  // 0,1 °C
      cached = (d >= 3) ? Trend::Up : (d <= -3) ? Trend::Down : Trend::None;
      break;
    }
  }
  return cached;
}

/// Собственный термостат панели (SHT41 + реле): уставка, температура, нагрев,
/// режим и ближайшая точка расписания — всё из th::, то же, что уходит в HA.
bool updOwn(DialM& dm) {
  bool ch = false;
  const th::Status s = th::status();

  if (!dm.editing && s.target != dm.target) { dm.target = s.target; ch = true; }
  if (s.curTemp != dm.current) { dm.current = s.curTemp; ch = true; }
  if (s.tempValid != dm.humidityValid) { dm.humidityValid = s.tempValid; ch = true; }
  // Влажность показывается целым процентом, а SHT41 шумит на 0,1 %: доли не повод
  // перерисовывать экран (иначе ячейки и подписи «мельтешат» на каждом замере).
  const float hum = roundf(s.humidity);
  if (s.tempValid && hum != dm.humidity) { dm.humidity = hum; ch = true; }
  const bool comfort = (s.tempValid && hum >= 40.0f && hum <= 60.0f);
  if (comfort != dm.comfort) { dm.comfort = comfort; ch = true; }
  if (s.relayOn != dm.heat) { dm.heat = s.relayOn; ch = true; }

  const HvacMode md = modeFromTh(s.mode);
  if (md != dm.mode) { dm.mode = md; ch = true; }
  const bool off = (s.mode == th::Mode::Off);
  if (off != dm.off) { dm.off = off; ch = true; }

  const Trend tr = trendOf();
  if (tr != dm.trend) { dm.trend = tr; ch = true; }

  // Ближайший переход расписания: действует только в «Авто»
  int nh = 0, nm = 0, nt = 0;
  const bool hasNext = (s.mode == th::Mode::Auto) && th::nextChange(nh, nm, nt) && nt >= 0;
  if (hasNext != dm.showSched) { dm.showSched = hasNext; ch = true; }
  if (hasNext) {
    // Новый текст — во временный буфер: раньше snprintf писал прямо в показываемый,
    // strcmp сравнивал буфер сам с собой, и смена «до 22:00» не отмечалась изменением
    static char buf[16];
    char next[sizeof(buf)];
    snprintf(next, sizeof(next), "до %02d:%02d", nh, nm);
    if (dm.schedTo != buf || strcmp(buf, next) != 0) {
      strlcpy(buf, next, sizeof(buf));
      dm.schedTo = buf;
      ch = true;
    }
    const float tp = nt / 10.0f;
    if (tp != dm.schedTemp) { dm.schedTemp = tp; ch = true; }
  }
  return ch;
}

/// Общее для всех дайялов (улица и котёл) — из дайяла текущего тайла.
bool copyShared(DialM& dst, const DialM& src) {
  bool ch = false;
  setVal(dst.outdoor, src.outdoor, ch);
  setVal(dst.outdoorValid, src.outdoorValid, ch);
  setVal(dst.outIcon, src.outIcon, ch);
  setVal(dst.boiler, src.boiler, ch);
  return ch;
}

/// Нейтральный дайял тайла до первых данных: прочерки вместо демо-значений.
void resetTileDials(Model& m) {
  for (DialM& d : m.tileDial) {
    d = DialM();
    d.outdoorValid = false;
    d.outIcon = WxState::NoData;
    d.humidityValid = false;
    d.showSched = false;
    d.trend = Trend::None;
  }
}

/**
 * @brief Строки шторки: сеть, к которой подключена панель, сигнал, IP и футер.
 *
 * Раньше здесь оставались значения из макета (Home_5G, 192.168.1.47) — реальные
 * данные в модель шторки не попадали. Считаем только при открытой шторке:
 * RSSI меняется каждую секунду, а закрытую шторку перерисовывать незачем.
 * @return true — текст изменился (нужна перерисовка шторки).
 */
bool updShade(Model& m) {
  if (!m.shade.open) return false;
  // Буферы с запасом: кириллица в UTF-8 — по 2 байта на букву
  static char ssid[48] = "";
  static char info[96] = "";
  static char foot[112] = "";
  char a[48], b[96], f[112];
  bool ch = false;

  const wifi_mode_t mode = WiFi.getMode();
  if (WiFi.status() == WL_CONNECTED) {
    // Клиент: имя сети, сигнал и полученный по DHCP адрес
    strlcpy(a, WiFi.SSID().c_str(), sizeof(a));
    snprintf(b, sizeof(b), "%d дБм · %s", (int)WiFi.RSSI(), WiFi.localIP().toString().c_str());
  } else if (mode & WIFI_MODE_AP) {
    // Своя точка доступа (настройка Wi-Fi): её имя и адрес
    strlcpy(a, WiFi.softAPSSID().c_str(), sizeof(a));
    snprintf(b, sizeof(b), "точка доступа · %s", WiFi.softAPIP().toString().c_str());
  } else {
    strlcpy(a, "Wi-Fi не подключён", sizeof(a));
    strlcpy(b, "нажмите «Сменить», чтобы выбрать сеть", sizeof(b));
  }
  // Футер: сетевое имя (как в HA и в браузере), версия прошивки, связь с HA
  const char* host = WiFi.getHostname();
  snprintf(f, sizeof(f), "%s · v" FW_VERSION " · HA: %s", (host && *host) ? host : "Панель",
           ha::link() == ha::Link::Online ? "подключён" : "нет связи");

  setBuf(ssid, sizeof(ssid), a, m.shade.ssid, ch);
  setBuf(info, sizeof(info), b, m.shade.wifiInfo, ch);
  setBuf(foot, sizeof(foot), f, m.shade.footer, ch);
  return ch;
}

}  // namespace

void setConfig(const PanelCfg& cfg) {
  g_cfg = cfg;
  g_haveCfg = true;
  g_idx.clear();  // адреса строк конфига сменились
}

int tileCount() {
  if (g_haveCfg && !g_cfg.tiles.empty()) return (int)g_cfg.tiles.size();
  return 3;
}

bool tileIsVacuum(int idx) {
  if (g_haveCfg && idx >= 0 && idx < (int)g_cfg.tiles.size())
    return g_cfg.tiles[idx].type == TileType::Vacuum;
  return idx == 0;
}

int vacuumTile() {
  const int n = tileCount();
  for (int i = 0; i < n; i++)
    if (tileIsVacuum(i)) return i;
  return -1;
}

int startTile() {
  if (!g_haveCfg) return 1;
  const int n = tileCount();
  const int s = g_cfg.startTile;
  // Основной экран — термостат: заданный тайл, если он термостат,
  // иначе первый термостат (пылесос стартовым не выбираем).
  if (s >= 0 && s < n && !tileIsVacuum(s)) return s;
  for (int i = 0; i < n; i++)
    if (!tileIsVacuum(i)) return i;
  return (s >= 0 && s < n) ? s : 0;
}

void setTile(int idx) {
  Model& m = g_model;
  if (idx != m.tile) {
    commitTarget();  // недоотправленная уставка — тайлу, на котором её правили
    g_targetHoldMs = 0;
    g_modeHoldMs = 0;
    if (m.dialPerTile) {
      // Текущий дайял уходит в «соседи», новый — из соседей в живую модель
      if (m.tile >= 0 && m.tile < MaxDialTiles) {
        m.tileDial[m.tile] = m.dial;
        m.tileDial[m.tile].editing = false;
      }
      if (isDialTile(idx) && idx < MaxDialTiles) m.dial = m.tileDial[idx];
    }
  }
  m.tile = idx;
  m.header.room = nameOf(idx);
  // Листание по кругу: у крайних экранов сосед — с другого конца ряда
  const int n = tileCount();
  m.header.prev = (n > 1) ? nameOf(idx > 0 ? idx - 1 : n - 1) : nullptr;
  m.header.next = (n > 1) ? nameOf(idx < n - 1 ? idx + 1 : 0) : nullptr;
  refresh();  // сразу показать значения нового тайла
  touch();
}

void refresh() {
  // Шторка (сеть, IP) — и без конфига панели: Wi-Fi от него не зависит
  if (updShade(g_model)) touch(dirty::Shade);
  if (!g_haveCfg) return;
  Model& m = g_model;
  uint32_t dirtyMask = 0;

  // Демо-сцена из шторки затирает модель целиком — дайялы тайлов заводим заново
  if (!m.dialPerTile && !g_cfg.tiles.empty()) {
    resetTileDials(m);
    m.dialPerTile = true;
    dirtyMask |= dirty::Dial;
  }

  const bool online = (ha::link() == ha::Link::Online);
  const bool wifiOk = (WiFi.status() == WL_CONNECTED);
  bool hch = false;
  setVal(m.header.wifiOk, wifiOk, hch);
  setVal(m.header.haOk, online, hch);
  if (hch) dirtyMask |= dirty::Header;

  // Свой термостат панели: SHT41 + реле, данные локальные — показываем и без HA
  // (иначе без связи уставка правится, а температура и «греет» залипают на моке).
  bool dch = false;
  if (ownThermostat()) dch |= updOwn(m.dial);
  // Нижняя панель, пылесос и безопасность — из конфига, а не из демо-сцены:
  // без связи панель показывает «нет связи» / последние известные значения.
  if (updVacuum(m, online)) dirtyMask |= dirty::Vac;  // раньше ячеек: они берут g_vacSt
  if (updQuick(m, online)) dirtyMask |= dirty::Quick;
  if (updSecurity(m)) dirtyMask |= dirty::Sec | dirty::Header;
  if (updHeating(m)) dirtyMask |= dirty::Heat | dirty::Header;

  if (online) {
    dch |= updOutdoor(m.dial);
    dch |= updBoiler(m.dial);
    const int ci = currentClimate();
    if (ci >= 0) dch |= updClimate(m.dial, ci, true);
  }

  // Соседние дайялы: при плавном листании их видно, поэтому у каждого свои данные
  const int n = (int)g_cfg.tiles.size() < MaxDialTiles ? (int)g_cfg.tiles.size() : MaxDialTiles;
  for (int t = 0; t < n && m.dialPerTile; t++) {
    if (t == m.tile || !isDialTile(t)) continue;
    DialM& td = m.tileDial[t];
    if (isOwnTile(t)) {
      dch |= updOwn(td);
    } else if (online) {
      const int ci = climateOf(t);
      if (ci >= 0) dch |= updClimate(td, ci, false);
    }
    if (online) dch |= copyShared(td, m.dial);
  }

  if (dch) dirtyMask |= dirty::Dial | dirty::Weather;  // «Погода» показывает улицу дайяла
  if (dirtyMask) touch(dirtyMask);
}

void onEditTarget(float t) {
  if (g_model.dial.off) return;  // выключен: как Beok в «Выкл», правка не действует
  model::setTarget(t);           // только модель: отправка — commitTarget()
  g_targetDirty = true;
}

void onStepTarget(float delta) {
  if (g_model.dial.off) return;
  model::stepTarget(delta);
  g_targetDirty = true;
}

void commitTarget() {
  if (!g_targetDirty) return;
  g_targetDirty = false;
  if (ownThermostat()) {
    th::setTargetTemp(g_model.dial.target);  // уйдёт и в HA (MQTT), и в веб (опрос /api/state)
    return;
  }
  // Эхо HA приходит через доли секунды: до него уставку из кэша не берём
  g_targetHoldMs = millis() + 2500;
  sendTarget();
}

void onEditMode(HvacMode m) {
  // Выключен: режим с экрана не включает — кнопки «Вкл/Выкл» на панели нет,
  // включение и выключение только из веба и HA (как кнопка питания у Beok).
  if (g_model.dial.off) return;
  commitTarget();  // сначала уставка, потом режим — в том же порядке, что на экране
  if (ownThermostat()) {
    // «Эко» — переключатель, как кнопка на корпусе Beok: повторное нажатие
    // возвращает в режим, из которого в эко пришли (Ручной или Авто).
    if (m == HvacMode::Eco) th::toggleEco();
    else th::setMode(modeToTh(m));
    model::setMode(modeFromTh(th::status().mode));
    return;
  }
  model::setMode(m);
  g_modeHoldMs = millis() + 2000;  // не отбивать выбор, пока HA не подтвердит
  const int i = currentClimate();
  if (i >= 0 && ha::link() == ha::Link::Online) ha::setHvacMode(i, hvacBit(m));
}

}  // namespace binding
}  // namespace ui
}  // namespace panel
