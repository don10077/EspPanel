#include "PanelConfig.h"

#include <LittleFS.h>

#include "HaCache.h"

namespace panel {

namespace {

const char* const PanelPath = "/panel.json";

/// Пример по умолчанию. Имена латиницей, пока в проект не добавлен
/// кириллический шрифт (см. docs/ui-design-ideas.md, «Кириллица»).
const char DefaultJson[] =
    "{\"ha\":{\"host\":\"\",\"port\":8123,\"token\":\"\"},"
    "\"header\":[],"
    "\"rooms\":["
    "{\"name\":\"Living\",\"devices\":["
    "{\"entity\":\"light.living_main\",\"name\":\"Light\"},"
    "{\"entity\":\"climate.living\",\"name\":\"Heating\"},"
    "{\"entity\":\"sensor.living_temperature\",\"name\":\"Temp\"}]},"
    "{\"name\":\"Kitchen\",\"devices\":["
    "{\"entity\":\"light.kitchen\",\"name\":\"Light\"},"
    "{\"entity\":\"switch.kitchen_hood\",\"name\":\"Hood\"}]},"
    "{\"name\":\"Bedroom\",\"devices\":["
    "{\"entity\":\"light.bedroom\",\"name\":\"Light\"},"
    "{\"entity\":\"climate.bedroom\",\"name\":\"Heating\"}]}"
    "]}";

/// Разбирает одно устройство; false, если entity_id некорректен.
bool parseDevice(JsonVariantConst v, DeviceCfg& d) {
  JsonObjectConst o = v.as<JsonObjectConst>();
  const char* id = o["entity"] | "";
  // Нужна точка (domain.object_id) и длина в пределах EntityState::id
  if (!strchr(id, '.') || strlen(id) >= sizeof(EntityState::id)) return false;
  d.entity = id;
  d.name = o["name"] | id;
  String t = o["type"] | "";
  if (t == "light") d.type = DevType::Light;
  else if (t == "switch") d.type = DevType::Switch;
  else if (t == "climate") d.type = DevType::Climate;
  else if (t == "sensor") d.type = DevType::Sensor;
  else d.type = typeFromEntity(id);
  return true;
}

/// entity_id годится: есть домен и влезает в кэш.
bool validEntity(const char* id) { return strchr(id, '.') && strlen(id) < sizeof(EntityState::id); }

/// Строка-сущность из JSON: пустая, если значение отсутствует или некорректно.
String entityOf(JsonVariantConst v) {
  const char* id = v.is<const char*>() ? v.as<const char*>() : "";
  return validEntity(id) ? String(id) : String();
}

/// Разбирает ячейки нижней панели; считает занятые слоты кэша в total.
void parseQuick(JsonArrayConst arr, std::vector<QuickCfg>& out, size_t& total) {
  for (JsonVariantConst v : arr) {
    if (out.size() >= MaxQuick) break;
    JsonObjectConst o = v.as<JsonObjectConst>();
    const char* id = o["entity"] | "";
    if (!validEntity(id)) continue;
    QuickCfg q;
    q.entity = id;
    q.name = o["name"] | id;
    q.icon = o["icon"] | "";
    q.action = o["action"] | "";
    out.push_back(q);
    total++;
  }
}

/// Зоны: {"name","entity","toggle"}; без состояния зона бессмысленна и пропускается.
void parseZones(JsonArrayConst arr, std::vector<ZoneCfg>& out, size_t& total) {
  for (JsonVariantConst v : arr) {
    if (out.size() >= MaxZones) break;
    JsonObjectConst o = v.as<JsonObjectConst>();
    ZoneCfg z;
    z.entity = entityOf(o["entity"]);
    if (z.entity.length() == 0) continue;
    z.toggle = entityOf(o["toggle"]);
    z.name = o["name"] | z.entity.c_str();
    total += 1 + (z.toggle.length() ? 1 : 0);
    out.push_back(z);
  }
}

void zonesToJson(JsonArray arr, const std::vector<ZoneCfg>& zones) {
  for (const ZoneCfg& z : zones) {
    JsonObject o = arr.add<JsonObject>();
    o["name"] = z.name;
    o["entity"] = z.entity;
    o["toggle"] = z.toggle;
  }
}

/// Добавляет в кэш непустую сущность.
void reg(const String& id) {
  if (id.length()) haCache().add(id.c_str());
}

}  // namespace

const char* const DefaultOutdoor = "weather.forecast_home_assistant";
const char* const DefaultBoiler = "switch.heating_control_kotel";

DevType typeFromEntity(const char* id) {
  if (strncmp(id, "light.", 6) == 0) return DevType::Light;
  if (strncmp(id, "climate.", 8) == 0) return DevType::Climate;
  if (strncmp(id, "switch.", 7) == 0 || strncmp(id, "input_boolean.", 14) == 0 ||
      strncmp(id, "fan.", 4) == 0)
    return DevType::Switch;
  return DevType::Sensor;
}

bool fromJson(JsonVariantConst root, PanelCfg& out) {
  if (!root.is<JsonObjectConst>()) return false;
  PanelCfg c;

  // Отображаемое имя панели: название комнаты на экране и имя устройства в Home
  // Assistant. Без него имени негде взять — экран покажет имя своего тайла.
  {
    const char* nm = root["name"] | "";
    c.name = nm;
    c.name.trim();
    if (c.name.length() > MaxNameLen) c.name = c.name.substring(0, MaxNameLen);
  }

  JsonObjectConst ha = root["ha"].as<JsonObjectConst>();
  c.ha.host = ha["host"] | "";
  c.ha.port = ha["port"] | 8123;
  c.ha.token = ha["token"] | "";

  for (JsonVariantConst v : root["header"].as<JsonArrayConst>()) {
    if (c.header.size() >= MaxHeader) break;
    DeviceCfg d;
    if (parseDevice(v, d)) c.header.push_back(d);
  }

  // Состояние дома. Нет блока вовсе — берём умолчания (улица и котёл из HA этого дома);
  // пустая строка в блоке — элемент скрыт.
  JsonVariantConst st = root["status"];
  const char* outdoor = st.isNull() ? DefaultOutdoor : (st["outdoor"] | "");
  const char* boiler = st.isNull() ? DefaultBoiler : (st["boiler"] | "");
  if (validEntity(outdoor)) c.status.outdoor = outdoor;
  if (validEntity(boiler)) c.status.boiler = boiler;
  for (JsonVariantConst v : st["leaks"].as<JsonArrayConst>()) {
    if (c.status.leaks.size() >= MaxLeaks) break;
    DeviceCfg d;
    // Можно строкой "binary_sensor.leak_bath" или объектом {"entity":..., "name":...}
    if (v.is<const char*>()) {
      const char* id = v.as<const char*>();
      if (!validEntity(id)) continue;
      d.entity = id;
      d.name = id;
    } else if (!parseDevice(v, d)) {
      continue;
    }
    c.status.leaks.push_back(d);
  }

  size_t total = c.header.size() + c.status.leaks.size() + 2;

  // Быстрая панель внизу (общая, для конфигов без тайлов): до 3 ячеек
  parseQuick(root["quick"].as<JsonArrayConst>(), c.quick, total);

  // Экран пылесоса: сущность + комнаты (сегменты уборки button.*)
  JsonObjectConst vac = root["vacuum"].as<JsonObjectConst>();
  const char* vacId = vac["entity"] | "";
  if (validEntity(vacId)) {
    c.vacuum.entity = vacId;
    total++;
    c.vacuum.battery = entityOf(vac["battery"]);
    if (c.vacuum.battery.length()) total++;
    c.vacuum.status = entityOf(vac["status"]);
    if (c.vacuum.status.length()) total++;
    c.vacuum.cleanTime = entityOf(vac["cleanTime"]);
    if (c.vacuum.cleanTime.length()) total++;
    c.vacuum.cleanArea = entityOf(vac["cleanArea"]);
    if (c.vacuum.cleanArea.length()) total++;
    c.vacuum.currentRoom = entityOf(vac["currentRoom"]);
    if (c.vacuum.currentRoom.length()) total++;
    for (JsonVariantConst v : vac["rooms"].as<JsonArrayConst>()) {
      if (c.vacuum.rooms.size() >= MaxVacRooms) break;
      JsonObjectConst o = v.as<JsonObjectConst>();
      // Комната — номер сегмента карты Roborock (+ имя на карте) или кнопка Xiaomi Miot
      const char* btn = o["button"] | "";
      const char* scr = o["script"] | "";
      const int seg = o["segment"] | 0;
      const bool hasBtn = validEntity(btn);
      const bool hasScr = validEntity(scr);
      if (!hasBtn && !hasScr && (seg <= 0 || seg > 255)) continue;
      VacuumRoomCfg vr;
      vr.button = hasBtn ? btn : "";
      vr.script = hasScr ? scr : "";
      if (hasScr) total++;
      vr.seg = (seg > 0 && seg <= 255) ? (uint8_t)seg : 0;
      vr.map = o["map"] | "";
      vr.name = o["name"] | (vr.map.length() ? vr.map.c_str() : btn);
      c.vacuum.rooms.push_back(vr);
      if (hasBtn) total++;
    }
    // Официальная интеграция Roborock: vacuum.<имя> → sensor.<имя>_status / _battery /
    // _cleaning_time / _cleaning_area / _current_room. Берём, если комнаты заданы номерами
    // (без кнопок Xiaomi) и датчики не указаны явно.
    bool segRooms = !c.vacuum.rooms.empty();
    for (const VacuumRoomCfg& vr : c.vacuum.rooms)
      if (vr.button.length()) segRooms = false;
    if (segRooms) {
      const String base = "sensor." + c.vacuum.entity.substring(7);
      auto def = [&](String& f, const char* suffix) {
        if (f.length()) return;
        f = base + suffix;
        if (!validEntity(f.c_str())) { f = String(); return; }
        total++;
      };
      def(c.vacuum.status, "_status");
      def(c.vacuum.battery, "_battery");
      def(c.vacuum.cleanTime, "_cleaning_time");
      def(c.vacuum.cleanArea, "_cleaning_area");
      def(c.vacuum.currentRoom, "_current_room");
    }
    // Датчики пылесоса не заданы — берём по имени кнопок сегментов (интеграция Xiaomi:
    // button.<имя>_segment_N → sensor.<имя>_status / _battery_level / _props_clean_*).
    // Без статуса vacuum.* у неё «unknown», и панель не знала, идёт ли уборка.
    if (!c.vacuum.rooms.empty()) {
      const String& b0 = c.vacuum.rooms[0].button;
      const int p = b0.indexOf("_segment_");
      if (b0.startsWith("button.") && p > 7) {
        const String base = "sensor." + b0.substring(7, p);
        auto def = [&](String& f, const char* suffix) {
          if (f.length()) return;
          f = base + suffix;
          if (!validEntity(f.c_str())) { f = String(); return; }
          total++;
        };
        def(c.vacuum.status, "_status");
        def(c.vacuum.battery, "_battery_level");
        def(c.vacuum.cleanTime, "_props_clean_time");
        def(c.vacuum.cleanArea, "_props_clean_area");
      }
    }
  }

  // Тайлы главного экрана: порядок = порядок листания
  for (JsonVariantConst tv : root["tiles"].as<JsonArrayConst>()) {
    if (c.tiles.size() >= MaxTiles) break;
    JsonObjectConst to = tv.as<JsonObjectConst>();
    TileCfg t;
    t.name = to["name"] | "Комната";
    t.type = (String(to["type"] | "") == "vacuum") ? TileType::Vacuum : TileType::Thermostat;
    if (t.type == TileType::Thermostat) {
      t.climate = entityOf(to["climate"]);
      if (t.climate.length()) total++;
    }
    parseQuick(to["quick"].as<JsonArrayConst>(), t.quick, total);
    c.tiles.push_back(t);
  }
  c.startTile = root["startTile"] | 0;

  // Экран панельного термостата (SHT41 + реле) обязателен: панель — сам термостат,
  // поэтому его экран есть всегда и не удаляется (то же правило в вебе). Термостаты
  // из HA — отдельные экраны со своим climate.*.
  bool haveOwn = false;
  for (const TileCfg& t : c.tiles) {
    if (t.type == TileType::Thermostat && t.climate.length() == 0) { haveOwn = true; break; }
  }
  if (!haveOwn && c.tiles.size() < MaxTiles) {
    TileCfg own;
    own.name = "Термостат";
    own.type = TileType::Thermostat;
    c.tiles.insert(c.tiles.begin(), own);
    c.startTile++;  // выбранный тайл сдвинулся вместе с вставкой
  }
  if (c.startTile < 0 || c.startTile >= (int)c.tiles.size()) c.startTile = 0;

  // Окно «Отопление»
  JsonObjectConst ht = root["heating"].as<JsonObjectConst>();
  c.heating.boiler = entityOf(ht["boiler"]);
  c.heating.mode = entityOf(ht["mode"]);
  total += (c.heating.boiler.length() ? 1 : 0) + (c.heating.mode.length() ? 1 : 0);
  parseZones(ht["zones"].as<JsonArrayConst>(), c.heating.zones, total);

  // Окно «Безопасность»
  JsonObjectConst sf = root["safety"].as<JsonObjectConst>();
  parseZones(sf["zones"].as<JsonArrayConst>(), c.safety.zones, total);
  for (JsonVariantConst v : sf["valves"].as<JsonArrayConst>()) {
    if (c.safety.valves.size() >= MaxValves) break;
    DeviceCfg d;
    if (!parseDevice(v, d)) continue;
    c.safety.valves.push_back(d);
    total++;
  }
  c.safety.reset = entityOf(sf["reset"]);
  c.safety.coLevel = entityOf(sf["coLevel"]);
  c.safety.coStatus = entityOf(sf["coStatus"]);
  c.safety.gasLevel = entityOf(sf["gasLevel"]);
  c.safety.gasAlarm = entityOf(sf["gasAlarm"]);
  total += (c.safety.reset.length() ? 1 : 0) + (c.safety.coLevel.length() ? 1 : 0) +
           (c.safety.coStatus.length() ? 1 : 0) + (c.safety.gasLevel.length() ? 1 : 0) +
           (c.safety.gasAlarm.length() ? 1 : 0);

  for (JsonVariantConst rv : root["rooms"].as<JsonArrayConst>()) {
    if (c.rooms.size() >= MaxRooms) break;
    JsonObjectConst ro = rv.as<JsonObjectConst>();
    RoomCfg r;
    r.name = ro["name"] | "Room";
    for (JsonVariantConst dv : ro["devices"].as<JsonArrayConst>()) {
      if (total >= HaCache::MAX) break;  // кэш рассчитан на фиксированное число
      DeviceCfg d;
      if (parseDevice(dv, d)) {
        r.devices.push_back(d);
        total++;
      }
    }
    c.rooms.push_back(r);
  }
  if (c.rooms.empty() && c.tiles.empty()) return false;  // панель без комнат и тайлов не имеет смысла

  out = c;
  return true;
}

void toJson(const PanelCfg& cfg, JsonDocument& doc, bool withToken) {
  doc["name"] = cfg.name;
  JsonObject ha = doc["ha"].to<JsonObject>();
  ha["host"] = cfg.ha.host;
  ha["port"] = cfg.ha.port;
  if (withToken) ha["token"] = cfg.ha.token;

  JsonArray hdr = doc["header"].to<JsonArray>();
  for (const DeviceCfg& d : cfg.header) {
    JsonObject o = hdr.add<JsonObject>();
    o["entity"] = d.entity;
    o["name"] = d.name;
  }
  JsonObject st = doc["status"].to<JsonObject>();
  st["outdoor"] = cfg.status.outdoor;
  st["boiler"] = cfg.status.boiler;
  JsonArray leaks = st["leaks"].to<JsonArray>();
  for (const DeviceCfg& d : cfg.status.leaks) {
    JsonObject o = leaks.add<JsonObject>();
    o["entity"] = d.entity;
    o["name"] = d.name;
  }

  JsonArray rooms = doc["rooms"].to<JsonArray>();
  for (const RoomCfg& r : cfg.rooms) {
    JsonObject ro = rooms.add<JsonObject>();
    ro["name"] = r.name;
    JsonArray devs = ro["devices"].to<JsonArray>();
    for (const DeviceCfg& d : r.devices) {
      JsonObject o = devs.add<JsonObject>();
      o["entity"] = d.entity;
      o["name"] = d.name;
    }
  }

  JsonArray quick = doc["quick"].to<JsonArray>();
  for (const QuickCfg& q : cfg.quick) {
    JsonObject o = quick.add<JsonObject>();
    o["entity"] = q.entity;
    o["name"] = q.name;
    o["icon"] = q.icon;
    if (q.action.length()) o["action"] = q.action;
  }
  JsonArray tiles = doc["tiles"].to<JsonArray>();
  for (const TileCfg& t : cfg.tiles) {
    JsonObject o = tiles.add<JsonObject>();
    o["name"] = t.name;
    o["type"] = (t.type == TileType::Vacuum) ? "vacuum" : "thermostat";
    o["climate"] = t.climate;
    JsonArray tq = o["quick"].to<JsonArray>();
    for (const QuickCfg& q : t.quick) {
      JsonObject qo = tq.add<JsonObject>();
      qo["entity"] = q.entity;
      qo["name"] = q.name;
      qo["icon"] = q.icon;
      if (q.action.length()) qo["action"] = q.action;
    }
  }
  doc["startTile"] = cfg.startTile;

  JsonObject ht = doc["heating"].to<JsonObject>();
  ht["boiler"] = cfg.heating.boiler;
  ht["mode"] = cfg.heating.mode;
  zonesToJson(ht["zones"].to<JsonArray>(), cfg.heating.zones);

  JsonObject sf = doc["safety"].to<JsonObject>();
  zonesToJson(sf["zones"].to<JsonArray>(), cfg.safety.zones);
  JsonArray valves = sf["valves"].to<JsonArray>();
  for (const DeviceCfg& d : cfg.safety.valves) {
    JsonObject o = valves.add<JsonObject>();
    o["entity"] = d.entity;
    o["name"] = d.name;
  }
  sf["reset"] = cfg.safety.reset;
  sf["coLevel"] = cfg.safety.coLevel;
  sf["coStatus"] = cfg.safety.coStatus;
  sf["gasLevel"] = cfg.safety.gasLevel;
  sf["gasAlarm"] = cfg.safety.gasAlarm;

  if (cfg.vacuum.entity.length()) {
    JsonObject vac = doc["vacuum"].to<JsonObject>();
    vac["entity"] = cfg.vacuum.entity;
    if (cfg.vacuum.battery.length()) vac["battery"] = cfg.vacuum.battery;
    if (cfg.vacuum.status.length()) vac["status"] = cfg.vacuum.status;
    if (cfg.vacuum.cleanTime.length()) vac["cleanTime"] = cfg.vacuum.cleanTime;
    if (cfg.vacuum.cleanArea.length()) vac["cleanArea"] = cfg.vacuum.cleanArea;
    if (cfg.vacuum.currentRoom.length()) vac["currentRoom"] = cfg.vacuum.currentRoom;
    JsonArray vrooms = vac["rooms"].to<JsonArray>();
    for (const VacuumRoomCfg& vr : cfg.vacuum.rooms) {
      JsonObject o = vrooms.add<JsonObject>();
      o["name"] = vr.name;
      if (vr.button.length()) o["button"] = vr.button;
      if (vr.seg) o["segment"] = vr.seg;
      if (vr.map.length()) o["map"] = vr.map;
      if (vr.script.length()) o["script"] = vr.script;
    }
  }
}

bool load(PanelCfg& cfg) {
  File f = LittleFS.open(PanelPath, "r");
  if (f) {
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, f);
    f.close();
    if (!err && fromJson(doc.as<JsonVariantConst>(), cfg)) return true;
  }
  JsonDocument def;
  deserializeJson(def, DefaultJson);
  fromJson(def.as<JsonVariantConst>(), cfg);
  return false;
}

bool save(const JsonDocument& doc) {
  String out;
  serializeJson(doc, out);
  if (out.length() == 0) return false;

  // Атомарная запись, как в AppConfigManager: сбой питания посреди записи
  // не оставляет битый файл — старый уцелеет до успешного rename.
  const String tmp = String(PanelPath) + ".tmp";
  File f = LittleFS.open(tmp, "w");
  if (!f) return false;
  size_t wrote = f.write(reinterpret_cast<const uint8_t*>(out.c_str()), out.length());
  f.close();
  if (wrote != out.length()) {
    LittleFS.remove(tmp);
    return false;
  }
  if (LittleFS.rename(tmp, PanelPath)) return true;
  LittleFS.remove(PanelPath);
  return LittleFS.rename(tmp, PanelPath);
}

void registerEntities(const PanelCfg& cfg) {
  // header (датчики шапки) и rooms (комнаты с устройствами) — наследие первого
  // интерфейса: экран их не показывает, поэтому в кэш HA (96 слотов) и подписку
  // не берём. В panel.json они ещё могут лежать — веб очищает их при сохранении.
  if (cfg.status.outdoor.length()) haCache().add(cfg.status.outdoor.c_str());
  if (cfg.status.boiler.length()) haCache().add(cfg.status.boiler.c_str());
  for (const DeviceCfg& d : cfg.status.leaks) haCache().add(d.entity.c_str());
  for (const QuickCfg& q : cfg.quick) haCache().add(q.entity.c_str());
  if (cfg.vacuum.entity.length()) haCache().add(cfg.vacuum.entity.c_str());
  reg(cfg.vacuum.battery);
  reg(cfg.vacuum.status);
  reg(cfg.vacuum.cleanTime);
  reg(cfg.vacuum.cleanArea);
  reg(cfg.vacuum.currentRoom);
  for (const VacuumRoomCfg& vr : cfg.vacuum.rooms) {
    reg(vr.button);
    reg(vr.script);
  }

  for (const TileCfg& t : cfg.tiles) {
    reg(t.climate);
    for (const QuickCfg& q : t.quick) reg(q.entity);
  }
  reg(cfg.heating.boiler);
  reg(cfg.heating.mode);
  for (const ZoneCfg& z : cfg.heating.zones) { reg(z.entity); reg(z.toggle); }
  for (const ZoneCfg& z : cfg.safety.zones) { reg(z.entity); reg(z.toggle); }
  for (const DeviceCfg& d : cfg.safety.valves) reg(d.entity);
  reg(cfg.safety.reset);
  reg(cfg.safety.coLevel);
  reg(cfg.safety.coStatus);
  reg(cfg.safety.gasLevel);
  reg(cfg.safety.gasAlarm);
}

}  // namespace panel
