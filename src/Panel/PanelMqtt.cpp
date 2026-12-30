#include "PanelMqtt.h"

#include "../Version.h"
#include "Thermostat.h"

namespace th = panel::thermostat;

namespace {

/// Число с одним знаком после запятой (21.8, а не 21.799999).
ArduinoJson::SerializedValue<String> f1(float v) {
  return ArduinoJson::serialized(String(v, 1));
}

}  // namespace

/// Как в Beok: <имя> в топиках термостата — client id MQTT (не имя прибора).
String PanelMqttManager::thermoTopic(const char* suffix) const {
  String name = _config.mqtt().clientId;
  name.replace(" ", "_");
  return "thermostat/" + name + "/" + suffix;
}

/// Общий префикс топиков: thermostat/<clientId> (state, availability, health).
String PanelMqttManager::getDevicePrefix() const {
  String name = _config.mqtt().clientId;
  name.replace(" ", "_");
  return "thermostat/" + name;
}

void PanelMqttManager::loop() {
  nw::MQTTManager::loop();
  if (!connected()) return;
  // Каждая проверка — status() и nextChange() под мьютексом термостата:
  // на каждом проходе loop() это тысячи захватов в секунду впустую
  const uint32_t now = millis();
  if (now - _thermoPollMs < ThermoPollMs) return;
  _thermoPollMs = now;
  publishThermostat(false);
}

/**
 * Состояние уходит, только когда что-то поменялось, и целиком раз в минуту —
 * брокер, потерявший retained, догонит сам (как в Beok).
 */
void PanelMqttManager::publishThermostat(bool force) {
  const th::Status s = th::status();
  const uint32_t now = millis();

  // Ближайшая смена расписания (только в «Авто»): ключ для сравнения и поля JSON
  int nh = 0, nm = 0, nt = 0;
  const bool hasNext = th::nextChange(nh, nm, nt);
  const int nextKey = hasNext ? (nh * 60 + nm) * 1000 + nt : -1;
  if (!force && !_thermoForce && s.rev == _thermoRev && nextKey == _nextKey &&
      (now - _thermoLastMs) < ThermoRefreshMs) return;

  JsonDocument doc;
  fillState(doc, hasNext, nh, nm, nt);

  if (!publishJson(thermoTopic("state").c_str(), doc, true)) return;  // повторим на следующем проходе
  _thermoRev = s.rev;
  _nextKey = nextKey;
  _thermoLastMs = now;
  _thermoForce = false;
}

/// Общее состояние прибора — оно же состояние термостата (см. buildStatePayload).
void PanelMqttManager::publishState(bool force) {
  publishThermostat(force);
}

void PanelMqttManager::buildStatePayload(JsonDocument& doc) {
  int nh = 0, nm = 0, nt = 0;
  fillState(doc, th::nextChange(nh, nm, nt), nh, nm, nt);
}

/**
 * Поля и их порядок — как в Beok (Thermostat_PublishState, drv_thermostat.c),
 * плюс «rh» панели: у Beok влажности нет, у панели SHT41 есть.
 */
void PanelMqttManager::fillState(JsonDocument& doc, bool hasNext, int nextH, int nextM, int nextT10) {
  const th::Status s = th::status();

  // Без показаний отдаём последнее известное с valid:0 — HA держит прежнее значение
  if (s.tempValid) {
    _lastCur = s.curTemp;
    _lastRh = (int)(s.humidity + 0.5f);
    _haveLast = true;
  }
  doc["cur"] = f1(_haveLast ? _lastCur : 0.0f);
  doc["valid"] = s.tempValid ? 1 : 0;
  doc["rh"] = _haveLast ? _lastRh : 0;
  doc["target"] = f1(s.target);
  doc["mode"] = th::hassMode();
  doc["preset"] = th::hassPreset();
  doc["action"] = s.relayOn ? "heating" : (s.mode == th::Mode::Off ? "off" : "idle");

  // Без расписания полей нет совсем: в HA атрибуты тогда исчезают
  if (hasNext && nextT10 >= 0) {
    char hhmm[6];
    snprintf(hhmm, sizeof(hhmm), "%02d:%02d", nextH, nextM);
    doc["next_time"] = hhmm;
    doc["next_target"] = f1(nextT10 / 10.0f);
  }
}

void PanelMqttManager::onSubscribe() {
  _client.subscribe(thermoTopic("set").c_str());
  clearOldPrefixTopics();
}

/**
 * Прежний формат топиков — <тип>/<имя> (panel/<имя>/...): retained-остатки
 * висели на брокере после перехода на thermostat/<clientId>. Пустое retained-
 * сообщение удаляет их (как clearLegacyTopics для homeassistant/).
 */
void PanelMqttManager::clearOldPrefixTopics() {
  if (_oldPrefixCleared || !_client.connected()) return;
  _oldPrefixCleared = true;
  String legacy = nw::MQTTManager::getDevicePrefix();  // прежний вид: <тип>/<имя>
  if (legacy + "/" == getDevicePrefix() + "/") return;  // уже новый формат
  static const char* const names[] = {"/state", "/availability", "/health", "/set"};
  for (const char* n : names) {
    // Пустым retained-сообщением брокер удаляет топик.
    _client.publish((legacy + n).c_str(), (const uint8_t*)"", 0, true);
  }
}

void PanelMqttManager::onMessage(char* topic, byte* payload, unsigned int length) {
  if (thermoTopic("set") != topic) return;
  // Retained-команда на брокере приходила бы после каждого переподключения
  if (inRetainedWindow()) {
    _log.warn("Thermostat", F("command ignored right after connect (retained?)"));
    return;
  }
  JsonDocument in;
  if (deserializeJson(in, payload, length)) {
    _log.warn("Thermostat", F("bad command, expected JSON"));
    return;
  }
  // Слова Home Assistant: off / heat / auto, плюс eco для ручных команд
  const char* mode = in["mode"] | "";
  if (!strcmp(mode, "off")) th::setMode(th::Mode::Off);
  else if (!strcmp(mode, "heat")) th::setMode(th::Mode::Manual);
  else if (!strcmp(mode, "auto")) th::setMode(th::Mode::Auto);
  else if (!strcmp(mode, "eco")) th::setMode(th::Mode::Eco);

  // HA снимает пресет словом "none"
  const char* preset = in["preset"] | "";
  if (!strcmp(preset, "eco")) th::setMode(th::Mode::Eco);
  else if (!strcmp(preset, "none") || !strcmp(preset, "comfort") || !strcmp(preset, "home")) th::leaveEco();

  // Уставку — после режима: в «Ручном» она и применяется
  JsonVariantConst t = in["target"];
  if (t.is<float>()) th::setTargetTemp(t.as<float>());
  else if (t.is<const char*>()) th::setTargetTemp(atof(t.as<const char*>()));

  publishThermostat(true);  // HA видит ответ сразу, а не через минуту
}

/// Блок device и доступность — общие для всех сущностей панели.
void PanelMqttManager::addDevice(JsonDocument& doc) {
  JsonObject dev = doc["device"].to<JsonObject>();
  dev["identifiers"].to<JsonArray>().add("panel_" + _config.mqtt().clientId);
  // Имя устройства в HA — сетевое имя панели (Настройки → Система, wifi.hostname),
  // а не отображаемое имя комнаты; пустое — имя прибора из настроек MQTT.
  const String& host = _config.wifi().hostname;
  dev["name"] = host.length() ? host : _config.mqtt().deviceName;
  dev["manufacturer"] = "SmartHome";
  dev["model"] = "Guition ESP32-4848S040C";
  dev["sw_version"] = FW_VERSION;
  // «Перейти к устройству» в HA ведёт на веб-интерфейс панели
  dev["configuration_url"] = "http://" + WiFi.localIP().toString() + "/";
  doc["availability_topic"] = availabilityTopic();
}

void PanelMqttManager::publishDiscovery() {
  String name = getDeviceName();
  name.replace(" ", "_");
  const String uid = "panel_" + _config.mqtt().clientId;
  const String state = thermoTopic("state");
  const String set = thermoTopic("set");
  const th::Settings cfg = th::settings();

  // ── climate: всё, что рисует карточка термостата HA, берётся отсюда ──
  {
    JsonDocument doc;
    doc["name"] = nullptr;  // сущность называется именем прибора
    doc["unique_id"] = uid + "_climate";
    addDevice(doc);
    doc["temperature_unit"] = "C";
    doc["min_temp"] = cfg.minTemp10 / 10.0f;
    doc["max_temp"] = cfg.maxTemp10 / 10.0f;
    doc["temp_step"] = 0.5;
    doc["precision"] = 0.1;
    doc["current_temperature_topic"] = state;
    doc["current_temperature_template"] = "{{ value_json.cur }}";
    doc["current_humidity_topic"] = state;
    doc["current_humidity_template"] = "{{ value_json.rh }}";
    doc["temperature_state_topic"] = state;
    doc["temperature_state_template"] = "{{ value_json.target }}";
    doc["temperature_command_topic"] = set;
    doc["temperature_command_template"] = "{\"target\":{{ value }}}";
    doc["mode_state_topic"] = state;
    doc["mode_state_template"] = "{{ value_json.mode }}";
    doc["mode_command_topic"] = set;
    doc["mode_command_template"] = "{\"mode\":\"{{ value }}\"}";
    JsonArray modes = doc["modes"].to<JsonArray>();  // порядок = порядок кнопок
    modes.add("off");
    modes.add("auto");
    modes.add("heat");
    // next_time / next_target становятся атрибутами climate в HA
    doc["json_attributes_topic"] = state;
    doc["action_topic"] = state;
    doc["action_template"] = "{{ value_json.action }}";
    // Только "eco": HA снимает пресет словом "none", в списке его быть не должно
    doc["preset_mode_state_topic"] = state;
    doc["preset_mode_value_template"] = "{{ value_json.preset }}";
    doc["preset_mode_command_topic"] = set;
    doc["preset_mode_command_template"] = "{\"preset\":\"{{ value }}\"}";
    doc["preset_modes"].to<JsonArray>().add("eco");
    publishJson(("homeassistant/climate/" + name + "/config").c_str(), doc, true);
  }

  // ── SHT41 отдельными сенсорами: для автоматизаций и долгосрочной статистики ──
  struct Sensor {
    const char* key;
    const char* nameRu;
    const char* unit;
    const char* devClass;
    const char* tpl;
  };
  static const Sensor sensors[] = {
      {"temperature", "Температура", "°C", "temperature",
       "{{ value_json.cur if value_json.valid == 1 else none }}"},
      {"humidity", "Влажность", "%", "humidity",
       "{{ value_json.rh if value_json.valid == 1 else none }}"},
  };
  for (const Sensor& s : sensors) {
    JsonDocument doc;
    doc["name"] = s.nameRu;
    doc["unique_id"] = uid + "_" + s.key;
    addDevice(doc);
    doc["state_topic"] = state;
    doc["value_template"] = s.tpl;
    doc["unit_of_measurement"] = s.unit;
    doc["device_class"] = s.devClass;
    doc["state_class"] = "measurement";
    publishJson(("homeassistant/sensor/" + name + "_" + s.key + "/config").c_str(), doc, true);
  }

  // ── Диагностика NetworkLib (память, uptime, Wi-Fi) ──
  publishHealthDiscovery([this](const String& topic, JsonDocument& doc) {
    addDevice(doc);
    publishJson(topic.c_str(), doc, true);
  }, uid);

  // Конфиг сам по себе оставляет сущность «unknown» — сразу шлём состояние
  _thermoForce = true;
}
