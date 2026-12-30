#include "PanelWeb.h"

#include <HTTPClient.h>
#include <esp_task_wdt.h>

#include "../Version.h"
#include "Display.h"
#include "HaCache.h"
#include "HaClient.h"
#include "PanelConfig.h"
#include "Thermostat.h"
#include "Ui.h"

namespace {

const char* linkName(ha::Link l) {
  switch (l) {
    case ha::Link::Auth: return "auth";
    case ha::Link::Online: return "online";
    case ha::Link::Failed: return "failed";
    default: return "down";
  }
}


/// Шаблон Home Assistant: возвращает одним JSON и комнаты (по Areas HA) с
/// устройствами, и плоский список сущностей для подсказок: свет, климат, пылесос,
/// кнопки, бинарные датчики, select, weather, сцены и все sensor (в полях тайлов,
/// отопления и защиты нужны и они).
/// Запрашивается через POST /api/template — ответ компактный (единицы КБ),
/// в отличие от реестров по WebSocket, которые весят сотни КБ.
const char ImportTemplate[] = R"TPL(
{% set ns = namespace(rooms=[], all=[]) %}
{% set doms = ['light','switch','climate','fan','input_boolean'] %}
{% set cls = ['temperature','humidity'] %}
{% for a in areas() %}
{% set d = namespace(l=[]) %}
{% for e in area_entities(a) %}
{% if e.split('.')[0] in doms or (e.startswith('sensor.') and state_attr(e,'device_class') in cls) %}
{% set d.l = d.l + [{'entity': e, 'name': state_attr(e,'friendly_name') or e}] %}
{% endif %}
{% endfor %}
{% if d.l %}{% set ns.rooms = ns.rooms + [{'name': area_name(a), 'devices': d.l}] %}{% endif %}
{% endfor %}
{% set doms2 = doms + ['vacuum','button','binary_sensor','select','weather','sensor','scene','script'] %}
{% for s in states %}
{% if s.domain in doms2 %}
{% set ns.all = ns.all + [{'entity': s.entity_id, 'name': s.name}] %}
{% endif %}
{% endfor %}
{{ {'rooms': ns.rooms, 'all': ns.all} | tojson }}
)TPL";

/// Домены, которые редактор вообще предлагает выбрать (поля тайлов, окон, защиты).
/// Разрешены только они: список приходит из HA и подставляется в шаблон по строке.
const char* kKnownDomains[] = {"light",  "switch", "climate", "fan", "input_boolean",
                               "vacuum", "button", "binary_sensor", "select", "weather",
                               "sensor", "scene",  "script", "media_player", "cover"};
constexpr size_t kKnownDomainCount = sizeof(kKnownDomains) / sizeof(kKnownDomains[0]);

/// Литерал для Jinja: ['light','climate'] — из CSV в теле запроса, только известные
/// домены. Пусто/мусор = все известные (тогда это тот же список, что в импорте).
String domainsJson(const String& csv) {
  String out;
  if (csv.length()) {
    int from = 0;
    while (from <= (int)csv.length()) {
      int to = csv.indexOf(',', from);
      String d = (to < 0) ? csv.substring(from) : csv.substring(from, to);
      d.trim();
      for (size_t i = 0; i < kKnownDomainCount; i++) {
        if (d == kKnownDomains[i]) {
          if (out.length()) out += ",";
          out += "'" + d + "'";
          break;
        }
      }
      if (to < 0) break;
      from = to + 1;
    }
  }
  if (!out.length()) {
    for (size_t i = 0; i < kKnownDomainCount; i++) {
      if (i) out += ",";
      out += "'" + String(kKnownDomains[i]) + "'";
    }
  }
  return "[" + out + "]";
}

/// POST /api/template в Home Assistant. true — код 200, тело в out; иначе err —
/// готовый текст для страницы (его показываем в пикере, а не «пусто»).
bool haTemplate(const panel::PanelCfg& cfg, const String& tpl, String& out, String& err) {
  HTTPClient http;
  http.setTimeout(8000);
  if (!http.begin(String("http://") + cfg.ha.host + ":" + cfg.ha.port + "/api/template")) {
    err = "Нет связи с Home Assistant";
    return false;
  }
  http.addHeader("Authorization", String("Bearer ") + cfg.ha.token);
  http.addHeader("Content-Type", "application/json");
  JsonDocument req;
  req["template"] = tpl;
  String body;
  serializeJson(req, body);
  esp_task_wdt_reset();  // запрос блокирующий: до таймаута выше
  const int code = http.POST(body);
  out = (code == 200) ? http.getString() : String();
  http.end();
  esp_task_wdt_reset();
  if (code != 200) {
    err = (code > 0) ? String("Home Assistant ответил кодом ") + code : String("Нет связи с Home Assistant");
    return false;
  }
  return true;
}

/// Ответ HA — уже готовый JSON (шаблон отдаёт его через tojson): отдаём как есть,
/// без повторного разбора и сборки — на больших списках это заметная экономия.
void sendHaJson(WebServer& srv, const String& body) {
  String t = body;
  t.trim();
  if (!t.startsWith("{")) {
    srv.send(502, "application/json", "{\"error\":\"Непонятный ответ Home Assistant\"}");
    return;
  }
  srv.send(200, "application/json", t);
}

namespace th = panel::thermostat;

const char* modeName(th::Mode m) {
  switch (m) {
    case th::Mode::Off: return "off";
    case th::Mode::Manual: return "manual";
    case th::Mode::Eco: return "eco";
    default: return "auto";
  }
}

/// Состояние термостата: то же, что видно на экране.
void thermoStatus(JsonObject o) {
  const th::Status s = th::status();
  o["valid"] = s.tempValid;
  if (s.tempValid) {
    o["cur"] = s.curTemp;
    o["rh"] = s.humidity;
  }
  o["target"] = s.target;
  o["manual"] = s.manualTemp;
  o["mode"] = modeName(s.mode);
  o["relay"] = s.relayOn;
  o["clockOk"] = s.clockOk;
  o["weekend"] = s.weekendNow;
  o["service"] = s.service;
}

void periodsToJson(JsonArray arr, const th::Period* p, int n) {
  for (int i = 0; i < n; i++) {
    JsonObject o = arr.add<JsonObject>();
    o["h"] = p[i].hour;
    o["m"] = p[i].minute;
    o["t"] = p[i].temp10 / 10.0f;
  }
}

/**
 * @brief Периоды из [{h,m,t}] — как Thermostat_SetSchedule в Beok.
 *
 * Отсутствующие поля точки оставляют прежнее значение.
 * Пустой или отсутствующий список — таблицу не трогаем. Список короче таблицы
 * добиваем последней точкой: две одинаковые точки подряд ничего не меняют,
 * так веб может хранить от 1 до n точек при фиксированной таблице прошивки.
 * Лишние точки сверх n отбрасываются. Диапазоны проверяет термостат (setSettings).
 */
void periodsFromJson(JsonArrayConst arr, th::Period* p, int n) {
  if (arr.isNull() || arr.size() == 0) return;
  int i = 0;
  for (JsonVariantConst v : arr) {
    if (i >= n) break;
    JsonObjectConst o = v.as<JsonObjectConst>();
    p[i].hour = o["h"] | p[i].hour;
    p[i].minute = o["m"] | p[i].minute;
    if (o["t"].is<float>()) p[i].temp10 = (int16_t)lroundf((o["t"].as<float>()) * 10.0f);
    i++;
  }
  // Короткий список: хвост таблицы = последняя присланная точка
  for (int j = i; j < n; j++) p[j] = p[i - 1];
}

}  // namespace

void PanelWebServerManager::buildStatePayload(JsonDocument& doc) {
  nw::WebServerManager::buildStatePayload(doc);
  doc["version"] = FW_VERSION;
  doc["build"] = __DATE__ " " __TIME__;
  JsonObject p = doc["panel"].to<JsonObject>();
  p["haLink"] = linkName(ha::link());
  p["entities"] = haCache().count();
  const uint32_t lastUiTick = panel::ui::lastTickMs();
  p["uiTickAgeMs"] = lastUiTick ? millis() - lastUiTick : -1;
  p["touchPolls"] = panel::display::touchPollCount();
  thermoStatus(doc["thermostat"].to<JsonObject>());
}

void PanelWebServerManager::registerCustomRoutes() {
  // Текущая конфигурация. Токен наружу не отдаём — только признак, что он задан.
  _server.on("/api/panel", HTTP_GET, [this]() {
    if (!requireAuth()) return;
    panel::PanelCfg cfg;
    panel::load(cfg);
    JsonDocument doc;
    panel::toJson(cfg, doc, false);
    doc["ha"]["tokenSet"] = cfg.ha.token.length() > 0;
    doc["ha"]["link"] = linkName(ha::link());
    sendJson(doc);
  });

  // Сохранение. Пустой токен в запросе = «оставить прежний», чтобы форма
  // могла не хранить и не пересылать секрет.
  _server.on("/api/panel", HTTP_POST, [this]() {
    if (!requireAuth()) return;
    JsonDocument in;
    if (deserializeJson(in, _server.arg("plain"))) {
      _server.send(400, "application/json", "{\"error\":\"bad json\"}");
      return;
    }
    panel::PanelCfg cfg;
    if (!panel::fromJson(in.as<JsonVariantConst>(), cfg)) {
      _server.send(400, "application/json", "{\"error\":\"need at least one room\"}");
      return;
    }
    if (cfg.ha.token.length() == 0) {
      panel::PanelCfg old;
      panel::load(old);
      cfg.ha.token = old.ha.token;
    }
    JsonDocument out;
    panel::toJson(cfg, out, true);
    if (!panel::save(out)) {
      _server.send(500, "application/json", "{\"error\":\"write failed\"}");
      return;
    }
    _server.send(200, "application/json", "{\"status\":\"ok\",\"restart\":true}");
    // Экраны создаются один раз при старте, поэтому новые комнаты применяются
    // перезапуском (занимает пару секунд).
    requestRestart(1500);
  });

  // Импорт из Home Assistant: комнаты по Areas и список сущностей для подсказок.
  // Ничего не сохраняет — страница показывает результат, человек правит и жмёт «Сохранить».
  _server.on("/api/panel/import", HTTP_POST, [this]() {
    if (!requireAuth()) return;
    panel::PanelCfg cfg;
    panel::load(cfg);
    if (cfg.ha.host.length() == 0 || cfg.ha.token.length() == 0) {
      _server.send(400, "application/json",
                   "{\"error\":\"Сначала сохраните адрес и токен Home Assistant\"}");
      return;
    }
    String resp, err;
    if (!haTemplate(cfg, ImportTemplate, resp, err)) {
      _server.send(502, "application/json", String("{\"error\":\"") + err + "\"}");
      return;
    }
    sendHaJson(_server, resp);
  });

  // Список сущностей для пикеров редактора — только запрошенные домены
  // (тело {"dom":"climate,light"}). Полный импорт тянет ещё и все sensor.* и на
  // слабом канале может не дойти, а этот запрос лёгкий: «Экраны» получают список
  // термостатов/света сразу, не дожидаясь комнат.
  _server.on("/api/panel/list", HTTP_POST, [this]() {
    if (!requireAuth()) return;
    panel::PanelCfg cfg;
    panel::load(cfg);
    if (cfg.ha.host.length() == 0 || cfg.ha.token.length() == 0) {
      _server.send(400, "application/json",
                   "{\"error\":\"Сначала сохраните адрес и токен Home Assistant\"}");
      return;
    }
    JsonDocument in;
    deserializeJson(in, _server.arg("plain"));  // тело необязательно
    const String tpl = String("{% set ns = namespace(all=[]) %}"
                              "{% for s in states %}"
                              "{% if s.domain in ") +
                       domainsJson(in.as<JsonObjectConst>()["dom"] | "") +
                       " %}{% set ns.all = ns.all + [{'entity': s.entity_id, 'name': s.name}] %}"
                       "{% endif %}{% endfor %}{{ {'all': ns.all} | tojson }}";
    String resp, err;
    if (!haTemplate(cfg, tpl, resp, err)) {
      _server.send(502, "application/json", String("{\"error\":\"") + err + "\"}");
      return;
    }
    sendHaJson(_server, resp);
  });

  // Комнаты карты пылесоса Roborock (официальная интеграция): сервис roborock.get_maps
  // с ответом. Тело {"entity":"vacuum.s5_max"}. Отдаём ответ HA как есть:
  // {"service_response":{"vacuum.s5_max":{"maps":[{"name":"Home","rooms":{"16":"Hall",…}}]}}}
  _server.on("/api/panel/vac-rooms", HTTP_POST, [this]() {
    if (!requireAuth()) return;
    panel::PanelCfg cfg;
    panel::load(cfg);
    if (cfg.ha.host.length() == 0 || cfg.ha.token.length() == 0) {
      _server.send(400, "application/json",
                   "{\"error\":\"Сначала сохраните адрес и токен Home Assistant\"}");
      return;
    }
    JsonDocument in;
    deserializeJson(in, _server.arg("plain"));
    const String ent = in["entity"] | "";
    if (!ent.startsWith("vacuum.")) {
      _server.send(400, "application/json", "{\"error\":\"Укажите пылесос (vacuum.*)\"}");
      return;
    }
    HTTPClient http;
    http.setTimeout(8000);
    if (!http.begin(String("http://") + cfg.ha.host + ":" + cfg.ha.port +
                    "/api/services/roborock/get_maps?return_response")) {
      _server.send(502, "application/json", "{\"error\":\"Нет связи с Home Assistant\"}");
      return;
    }
    http.addHeader("Authorization", String("Bearer ") + cfg.ha.token);
    http.addHeader("Content-Type", "application/json");
    JsonDocument req;
    req["entity_id"] = ent;
    String body;
    serializeJson(req, body);
    esp_task_wdt_reset();
    const int code = http.POST(body);
    const String resp = (code == 200) ? http.getString() : String();
    http.end();
    esp_task_wdt_reset();
    if (code != 200) {
      // 400 — у пылесоса нет сервиса get_maps (не интеграция Roborock)
      const String err = (code == 400) ? String("Это не пылесос интеграции Roborock")
                         : (code > 0)  ? String("Home Assistant ответил кодом ") + code
                                       : String("Нет связи с Home Assistant");
      _server.send(502, "application/json", String("{\"error\":\"") + err + "\"}");
      return;
    }
    sendHaJson(_server, resp);
  });

  // Номер комнаты пылесоса из скриптов уборки: GET /api/config/script/config/<id> в HA,
  // ищем send_command app_segment_clean и берём первый номер из params. Тело
  // {"ids":["script.pylesos_v_spalne",…]} → {"script.pylesos_v_spalne":22,…}; 0 — не нашли.
  _server.on("/api/panel/script-seg", HTTP_POST, [this]() {
    if (!requireAuth()) return;
    panel::PanelCfg cfg;
    panel::load(cfg);
    if (cfg.ha.host.length() == 0 || cfg.ha.token.length() == 0) {
      _server.send(400, "application/json",
                   "{\"error\":\"Сначала сохраните адрес и токен Home Assistant\"}");
      return;
    }
    JsonDocument in;
    deserializeJson(in, _server.arg("plain"));
    JsonDocument out;
    int n = 0;
    for (JsonVariantConst v : in["ids"].as<JsonArrayConst>()) {
      if (++n > 16) break;  // запросы блокирующие: не больше 16 скриптов за раз
      const String id = v | "";
      if (!id.startsWith("script.")) continue;
      HTTPClient http;
      http.setTimeout(5000);
      if (!http.begin(String("http://") + cfg.ha.host + ":" + cfg.ha.port +
                      "/api/config/script/config/" + id.substring(7))) {
        continue;
      }
      http.addHeader("Authorization", String("Bearer ") + cfg.ha.token);
      esp_task_wdt_reset();
      const int code = http.GET();
      int seg = 0;
      if (code == 200) {
        JsonDocument sd;
        if (!deserializeJson(sd, http.getString())) {
          // Шаги скрипта: первый send_command app_segment_clean с номером
          for (JsonVariantConst st : sd["sequence"].as<JsonArrayConst>()) {
            if (String(st["data"]["command"] | "") != "app_segment_clean") continue;
            JsonVariantConst p = st["data"]["params"];
            seg = p.is<JsonArrayConst>() ? (p[0] | 0) : (p | 0);
            if (seg) break;
          }
        }
      }
      http.end();
      esp_task_wdt_reset();
      out[id] = (seg > 0 && seg < 256) ? seg : 0;
    }
    String body;
    serializeJson(out, body);
    _server.send(200, "application/json", body);
  });

  // Проверка связи с Home Assistant: короткий GET /api/ с токеном. Тело запроса
  // необязательно — {host, port, token}; пустой или отсутствующий токен = сохранённый.
  _server.on("/api/panel/ha-check", HTTP_POST, [this]() {
    if (!requireAuth()) return;
    panel::PanelCfg cfg;
    panel::load(cfg);
    JsonDocument in;
    if (deserializeJson(in, _server.arg("plain"))) in.clear();  // пустое тело — ок
    JsonObjectConst o = in.as<JsonObjectConst>();
    const String host = o["host"] | cfg.ha.host;
    const uint16_t port = o["port"] | cfg.ha.port;
    String token = o["token"] | "";
    if (token.length() == 0) token = cfg.ha.token;
    if (host.length() == 0 || token.length() == 0) {
      _server.send(400, "application/json",
                   "{\"error\":\"Укажите адрес и токен Home Assistant\"}");
      return;
    }
    esp_task_wdt_reset();  // запрос блокирующий: до таймаута ниже
    const uint32_t t0 = millis();
    HTTPClient http;
    http.setTimeout(5000);
    http.begin(String("http://") + host + ":" + port + "/api/");
    http.addHeader("Authorization", String("Bearer ") + token);
    const int code = http.GET();
    http.end();
    esp_task_wdt_reset();
    JsonDocument doc;
    doc["link"] = (code == 200) ? "online" : (code == 401 || code == 403) ? "auth" : "down";
    doc["code"] = code;
    doc["ms"] = millis() - t0;
    sendJson(doc);
  });

  // Термостат: состояние + все настройки + расписание.
  _server.on("/api/thermostat", HTTP_GET, [this]() {
    if (!requireAuth()) return;
    JsonDocument doc;
    thermoStatus(doc["status"].to<JsonObject>());
    const th::Settings s = th::settings();
    JsonObject c = doc["settings"].to<JsonObject>();
    c["week"] = (int)s.weekType;          // 0 = 5+2, 1 = 6+1, 2 = 7
    c["childLock"] = s.childLock;
    c["eco"] = s.ecoTemp10 / 10.0f;
    c["hyst"] = s.hysteresis10 / 10.0f;
    c["min"] = s.minTemp10 / 10.0f;
    c["max"] = s.maxTemp10 / 10.0f;
    c["relayMinSec"] = s.relayMinIntervalSec;
    c["offset"] = s.tempOffset10 / 10.0f;
    periodsToJson(c["weekday"].to<JsonArray>(), s.weekday, th::WeekdayPeriods);
    periodsToJson(c["weekend"].to<JsonArray>(), s.weekend, th::WeekendPeriods);
    sendJson(doc);
  });

  // Команды и настройки, всё необязательно, можно вместе:
  //   {"mode":"off|manual|auto|eco"} {"target":22.5} {"power":"toggle"} {"eco":"toggle"}
  //   {"settings":{"eco":18,"hyst":0.5,"offset":-1.2,"weekday":[{"h":6,"m":0,"t":21}], ...}}
  // Режим применяется до уставки (уставка в Авто переводит в Ручной — как в Beok).
  _server.on("/api/thermostat", HTTP_POST, [this]() {
    if (!requireAuth()) return;
    JsonDocument in;
    if (deserializeJson(in, _server.arg("plain"))) {
      _server.send(400, "application/json", "{\"error\":\"bad json\"}");
      return;
    }
    JsonObjectConst cs = in["settings"].as<JsonObjectConst>();
    if (!cs.isNull()) {
      th::Settings s = th::settings();
      if (cs["week"].is<int>()) s.weekType = (th::WeekType)cs["week"].as<int>();
      s.childLock = cs["childLock"] | s.childLock;
      if (cs["eco"].is<float>()) s.ecoTemp10 = (int16_t)lroundf(cs["eco"].as<float>() * 10.0f);
      if (cs["hyst"].is<float>()) s.hysteresis10 = (int16_t)lroundf(cs["hyst"].as<float>() * 10.0f);
      if (cs["min"].is<float>()) s.minTemp10 = (int16_t)lroundf(cs["min"].as<float>() * 10.0f);
      if (cs["max"].is<float>()) s.maxTemp10 = (int16_t)lroundf(cs["max"].as<float>() * 10.0f);
      if (cs["relayMinSec"].is<int>()) {
        // Как Thermostat_SetRelayMinInterval: 0…3600 с, отрицательное — 0
        const int ri = cs["relayMinSec"].as<int>();
        s.relayMinIntervalSec = (uint16_t)(ri < 0 ? 0 : (ri > 3600 ? 3600 : ri));
      }
      if (cs["offset"].is<float>()) s.tempOffset10 = (int16_t)lroundf(cs["offset"].as<float>() * 10.0f);
      periodsFromJson(cs["weekday"].as<JsonArrayConst>(), s.weekday, th::WeekdayPeriods);
      periodsFromJson(cs["weekend"].as<JsonArrayConst>(), s.weekend, th::WeekendPeriods);
      th::setSettings(s);  // диапазоны проверяет термостат
    }
    const char* mode = in["mode"] | "";
    if (!strcmp(mode, "off")) th::setMode(th::Mode::Off);
    else if (!strcmp(mode, "manual")) th::setMode(th::Mode::Manual);
    else if (!strcmp(mode, "auto")) th::setMode(th::Mode::Auto);
    else if (!strcmp(mode, "eco")) th::setMode(th::Mode::Eco);
    if (!strcmp(in["power"] | "", "toggle")) th::togglePower();
    if (!strcmp(in["eco"] | "", "toggle")) th::toggleEco();  // кнопка «Эко» веба, как у Beok
    if (in["target"].is<float>()) th::setTargetTemp(in["target"].as<float>());
    JsonDocument out;
    thermoStatus(out["status"].to<JsonObject>());
    sendJson(out);
  });

  // История за сутки: 288 точек по 5 минут (0.1 °C, null — нет данных) + признак нагрева.
  _server.on("/api/thermostat/history", HTTP_GET, [this]() {
    if (!requireAuth()) return;
    static int16_t t10[th::HistorySlots];   // статические: 864 байта не на стеке веб-задачи
    static uint8_t heat[th::HistorySlots];
    const int cur = th::history(t10, heat);
    JsonDocument doc;
    doc["step"] = th::HistoryStepSec;
    doc["current"] = cur;
    JsonArray t = doc["temp"].to<JsonArray>();
    JsonArray h = doc["heat"].to<JsonArray>();
    for (int i = 0; i < th::HistorySlots; i++) {
      if (t10[i] == INT16_MIN) t.add(nullptr);
      else t.add(t10[i] / 10.0f);
      h.add(heat[i]);
    }
    sendJson(doc);
  });

  // Снимок экрана: кадровый буфер как BMP 480×480 RGB565 (≈450 КБ).
  // Читаем буфер на лету, без копии целиком: возможен «разрыв» кадра, если LVGL рисует.
  _server.on("/api/screenshot.bmp", HTTP_GET, [this]() {
    if (!requireAuth()) return;
    const uint16_t* fb = panel::display::framebuffer();
    if (!fb) {
      _server.send(503, "text/plain", "display not ready");
      return;
    }
    constexpr int W = 480, H = 480;
    constexpr uint32_t HDR = 14 + 40 + 12;          // файл + BITMAPINFOHEADER + маски 565
    constexpr uint32_t ROW = W * 2;                  // 960 байт, кратно 4 — без выравнивания
    constexpr uint32_t FILE_SIZE = HDR + ROW * H;
    uint8_t h[HDR] = {};
    auto put16 = [&](int o, uint16_t v) { h[o] = v & 0xFF; h[o + 1] = v >> 8; };
    auto put32 = [&](int o, uint32_t v) {
      for (int i = 0; i < 4; i++) h[o + i] = (v >> (8 * i)) & 0xFF;
    };
    h[0] = 'B';
    h[1] = 'M';
    put32(2, FILE_SIZE);
    put32(10, HDR);                 // смещение пикселей
    put32(14, 40);                  // размер BITMAPINFOHEADER
    put32(18, W);
    put32(22, (uint32_t)(-H));      // отрицательная высота: строки сверху вниз, как в буфере
    put16(26, 1);                   // плоскостей
    put16(28, 16);                  // бит на пиксель
    put32(30, 3);                   // BI_BITFIELDS
    put32(34, ROW * H);
    put32(54, 0xF800);              // маска R
    put32(58, 0x07E0);              // маска G
    put32(62, 0x001F);              // маска B

    _server.setContentLength(FILE_SIZE);
    _server.sendHeader("Cache-Control", "no-store");
    _server.send(200, "image/bmp", "");
    _server.sendContent((const char*)h, HDR);
    static uint8_t chunk[ROW * 8];  // 8 строк за раз: 7.5 КБ, статический — не на стеке
    for (int y = 0; y < H; y += 8) {
      memcpy(chunk, fb + y * W, sizeof(chunk));
      _server.sendContent((const char*)chunk, sizeof(chunk));
      esp_task_wdt_reset();
    }
  });

  // Живые состояния: удобно проверить, что HA отдаёт именно то, что ждёте.
  _server.on("/api/panel/entities", HTTP_GET, [this]() {
    if (!requireAuth()) return;
    JsonDocument doc;
    JsonArray arr = doc["entities"].to<JsonArray>();
    for (int i = 0; i < haCache().count(); i++) {
      EntityState s;
      if (!haCache().snapshot(i, s)) continue;
      JsonObject o = arr.add<JsonObject>();
      o["id"] = s.id;
      o["state"] = s.state;
      o["rev"] = s.rev;
      // Остальное — только если есть: главная страница показывает значения по типу устройства
      if (s.unit[0]) o["unit"] = s.unit;
      if (s.brightness >= 0) o["brightness"] = s.brightness;
      if (!isnan(s.curTemp)) o["cur"] = s.curTemp;
      if (!isnan(s.setTemp)) o["set"] = s.setTemp;
    }
    sendJson(doc);
  });
}
