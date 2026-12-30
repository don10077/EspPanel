/**
 * @file PanelConfig.h
 * @brief Конфигурация панели: подключение к HA, шапка и список комнат с устройствами.
 *
 * Хранится в отдельном файле /panel.json (как commands.json в IRBlaster), а не
 * в config.json библиотеки: так NetworkLib остаётся нетронутой, а комнаты можно
 * править из веб-интерфейса без перепрошивки.
 */
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include <vector>

namespace panel {

/** Тип карточки устройства на экране комнаты. */
enum class DevType : uint8_t { Light, Switch, Climate, Sensor };

/** Одно устройство (сущность HA). */
struct DeviceCfg {
  String entity;  ///< entity_id, например "light.living_main"
  String name;    ///< подпись на карточке
  DevType type = DevType::Sensor;
};

/** Комната: название на кнопке внизу и её устройства. */
struct RoomCfg {
  String name;
  std::vector<DeviceCfg> devices;
};

/** Параметры подключения к Home Assistant. */
struct HaCfg {
  String host;           ///< пусто — клиент HA не запускается
  uint16_t port = 8123;  ///< порт HA (ws://, без TLS)
  String token;          ///< долгосрочный токен доступа
};

/**
 * Состояние дома на стартовом экране: улица, котёл, протечки.
 * Пустая строка — элемент не показывается.
 */
struct StatusCfg {
  String outdoor;                ///< weather.* (атрибут temperature) или sensor.* с температурой
  String boiler;                 ///< котёл: switch/binary_sensor, "on" = работает
  std::vector<DeviceCfg> leaks;  ///< датчики протечки: любой в "on" = тревога
};

/** Ячейка быстрой панели внизу: toggle-устройство или пылесос. */
struct QuickCfg {
  String entity;  ///< light./switch./fan./scene./script./button./vacuum.
  String name;    ///< подпись на ячейке
  /// Значок: bulb, strip, garland, tree, vac, home, socket, fan; пусто — по типу
  /// устройства. Старые spark/power/sun/moon/lock тоже понимаются.
  String icon;
  /// Только для vacuum.*: "" — пуск/стоп, "dock" — домой, "pause" — пауза/продолжить.
  String action;
};

/** Комната уборки: имя чекбокса и кнопка запуска сегмента в HA. */
struct VacuumRoomCfg {
  String name;      ///< подпись на панели («Спальня»)
  String button;    ///< button.*_segment_N (Xiaomi Miot); пусто — уборка по номеру сегмента
  uint8_t seg = 0;  ///< номер комнаты на карте Roborock (0 — взять из button)
  String map;       ///< имя комнаты на карте («BedRoom») — для датчика текущей комнаты
  String script;    ///< script.* уборки этой комнаты (тот же, что для Алисы); номер seg
                    ///< веб-редактор берёт из него. Одна комната — запуск скрипта
};

/** Экран пылесоса: основная сущность и выбор комнат для уборки. */
struct VacuumCfg {
  String entity;   ///< vacuum.*
  String battery;  ///< sensor.* заряда (необязательно: у новых интеграций battery_level
                   ///< уже не атрибут vacuum.*, а отдельный датчик)
  String status;   ///< sensor.* статуса (необязательно): берётся, когда сам vacuum.*
                   ///< отдаёт unknown (так бывает у интеграции Xiaomi)
  String cleanTime;  ///< sensor.* времени уборки (необязательно) — чип «18 мин»
  String cleanArea;  ///< sensor.* площади уборки (необязательно) — чип «12 м²»
  String currentRoom;  ///< sensor.* текущей комнаты (интеграция Roborock): «сейчас / готово»
  std::vector<VacuumRoomCfg> rooms;
};

/** Тип тайла (страницы-комнаты) на главном экране. */
enum class TileType : uint8_t { Thermostat, Vacuum };

/**
 * Тайл главного экрана: Кухня (термостат), Коридор (пылесос) и т. д.
 * Порядок в массиве = порядок листания слева направо.
 */
struct TileCfg {
  String name;                 ///< название в шапке
  TileType type = TileType::Thermostat;
  String climate;              ///< climate.* комнаты; пусто — собственный термостат панели
  std::vector<QuickCfg> quick; ///< до 3 ячеек нижней панели этого тайла
};

/** Зона: состояние + переключатель (зона отопления или зона защиты от протечек). */
struct ZoneCfg {
  String name;
  String entity;  ///< состояние: binary_sensor «греет сейчас» / «тревога»
  String toggle;  ///< switch: термостат зоны / мониторинг датчика (пусто — не управляется)
};

/** Окно «Отопление»: котёл, режим, зоны. */
struct HeatingCfg {
  String boiler;                ///< switch котла (дублирует status.boiler, если пусто)
  String mode;                  ///< select режима котла
  std::vector<ZoneCfg> zones;
};

/** Окно «Безопасность»: вода, зоны защиты, воздух. */
struct SafetyCfg {
  std::vector<ZoneCfg> zones;     ///< датчики протечки: entity — тревога, toggle — мониторинг
  std::vector<DeviceCfg> valves;  ///< краны/приводы (switch)
  String reset;                   ///< button «Сброс тревоги»
  String coLevel, coStatus;       ///< угарный газ: уровень (ppm) и статус
  String gasLevel, gasAlarm;      ///< метан: уровень (%) и binary_sensor тревоги
};

/** Вся конфигурация панели. */
struct PanelCfg {
  String name;                    ///< отображаемое имя панели (комната на экране и в HA)
  HaCfg ha;
  std::vector<DeviceCfg> header;  ///< датчики в шапке (до 3)
  StatusCfg status;
  std::vector<RoomCfg> rooms;
  std::vector<QuickCfg> quick;    ///< быстрая панель внизу (до 3)
  VacuumCfg vacuum;               ///< экран пылесоса (пустой — экран скрыт)
  std::vector<TileCfg> tiles;     ///< тайлы главного экрана слева направо
  int startTile = 0;              ///< индекс тайла, на котором панель стартует
  HeatingCfg heating;             ///< окно «Отопление»
  SafetyCfg safety;               ///< окно «Безопасность»
};

/// Пределы: кэш HA рассчитан на 64 сущности, на экране удобно до 8 комнат.
constexpr size_t MaxRooms = 8;
constexpr size_t MaxHeader = 3;
constexpr size_t MaxLeaks = 8;
constexpr size_t MaxQuick = 3;
constexpr size_t MaxVacRooms = 7;  ///< сетка 4×2: 7 комнат + ячейка «Все»
constexpr size_t MaxTiles = 6;
constexpr size_t MaxZones = 8;   ///< зон отопления и зон защиты (каждых)
constexpr size_t MaxValves = 3;
constexpr size_t MaxNameLen = 32;  ///< «отображаемое имя» панели

/// Сущности по умолчанию для блока status (если в /panel.json его нет).
extern const char* const DefaultOutdoor;
extern const char* const DefaultBoiler;

/**
 * @brief Загружает /panel.json; если файла нет или он битый — встроенный пример.
 * @return true, если настройки взяты из файла.
 */
bool load(PanelCfg& cfg);

/** Атомарно записывает документ в /panel.json (tmp + rename). */
bool save(const JsonDocument& doc);

/** Разбирает JSON в структуру с проверкой и ограничениями. */
bool fromJson(JsonVariantConst root, PanelCfg& out);

/** Собирает JSON из структуры; токен включается только при withToken. */
void toJson(const PanelCfg& cfg, JsonDocument& doc, bool withToken);

/** Тип карточки по префиксу entity_id (light., switch., climate. ...). */
DevType typeFromEntity(const char* entityId);

/** Регистрирует все сущности конфигурации в кэше HA (до старта клиента). */
void registerEntities(const PanelCfg& cfg);

}  // namespace panel
