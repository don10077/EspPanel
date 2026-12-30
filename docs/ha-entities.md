# Полезные сущности HA (снимок от 2026-10-14, пылесос — 2026-10-17)

Источник: REST API `http://192.168.7.111:8123/api/states` + `/api/template` (areas).
Всего: 208 sensor, 34 switch, 27 binary_sensor, 18 button, 4 climate, 8 media_player, 6 script, 6 number, 6 select, 1 vacuum, 2 light, 1 weather, 1 image.

## Климат (4 термостата)

| Entity | Комната (area) | Тип | Режим | Уставка | Текущая | hvac_action | След. точка расписания |
|---|---|---|---|---|---|---|---|
| `climate.beokdima` | Дима | Beok | heat | 23.0 | 26.5 | idle | `next_target`=24.0, `next_time`=13:30 |
| `climate.beokolesya` | Олеся | Beok | auto | 23.0 | 26.5 | idle | 24.0 в 13:30 |
| `climate.beokroom` | Спальня | Beok | auto | 24.0 | 27.0 | idle | 23.0 в 23:00 |
| `climate.wbr3` | Кухня | WBR3, **тёплый пол** | heat | 19.5 | 21.3 | idle | 24.0 в 23:00 |

Все: `off/auto/heat`, 5–35 °C, шаг 0.5, пресеты none/eco, friendly_name по-русски («Термостат Димы/Олеси/Спальни», «WBR3»).

**Атрибуты расписания**: `next_time` (строка «HH:MM») + `next_target` (число) — следующая запланированная точка из auto-графика прошивки. Для UI: строка «→ 24° в 13:30» под уставкой. **Важно**: JSON-фильтр в `HaClient.cpp` сейчас пропускает только brightness/current_temperature/temperature/unit_of_measurement — эти два атрибута надо добавить в фильтр, иначе в кэш не попадут.

**В Кухню добавится новая панель (`climate.panel_XXX`)** — второй климат рядом с WBR3.

## Комнаты (areas, всего 10; Гостиная и Чехова 375 пустые)

### Кухня
- климат: `climate.wbr3` (тёплый пол)
- свет: `switch.sonoff_mini_r2_lampkitchen` — **«Подсветка»** (фартук)
- медиа: `media_player.tv_ue40eh5300` (+ `_2`, `_3`), `media_player.yandex_station_r10mdag001rwsg` («Кухня меди»)
- газ: `sensor.gasdetector_gasdetector_methane_ch4` (1.47), `binary_sensor.gasdetector_gasdetector_gas`, `binary_sensor.gasdetector_gasdetector_sensor_fault`
- CO: `sensor.kukhnia_kontrol_ugarnogo_gaza_co_detector_co_level` (9 ppm), `..._co_detector_status` (БЕЗОПАСНО)
- растения: Ананас (3c4d), Финик (3da1)
- **система отопления** (вся физически в Кухне, логически отдельный блок):
  - `switch.kukhnia_sistema_otopleniia_kotel` — Котёл
  - `select.kukhnia_sistema_otopleniia_rezhim` — Режим (AUTO)
  - зоны: binary_sensor `..._termostat_{kukhnia|olesia|spalnia|pol}` = «греет сейчас», switch `..._termostat_*_vkl` = «термостат зоны вкл»
  - `button.kukhnia_sistema_otopleniia_perezagruzit` — перезагрузка
  - `switch.termo_termostat_dima_vkl` + `binary_sensor.termo_termostat_dima` — Дима (отдельный префикс)
- power: `switch.kitchenpower_1` — «Гирлянда» (реле power-метра), `sensor.kitchenpower_*` (voltage, power, temperature)

### Спальня
- климат: `climate.beokroom` («Термостат Спальни»)
- свет: `switch.spalnia_liustra` — «Свет»
- пылесос: `script.pylesos_v_spalne`
- медиа: `media_player.dune_hd` (on), `media_player.denon_avr_x4000` (on), `media_player.spalnia_dune_hd_max_8k_dune_e6b3` (unavailable)
- BLE: `sensor.atc_c515_*` (T 26.1°, Влажность 55.5%, бат 94%), `binary_sensor.atc_c515_opening` (**on** — дверь/окно открыто!), `binary_sensor.atc_c515_power`
- растение: Мирт (7e8a) — **problem** (plant.flower_mirt)
- IR: `button.irblaster_dune`, `switch.irblaster_irblaster_ir_receiver`, `remote.uniremote`
- power: `switch.power_room_1` — «Гирлянда», `sensor.power_room_*`

### Дима
- климат: `climate.beokdima` («Термостат Димы»)
- свет: `switch.sonoff_mini_r2` — «Свет», `switch.dima_tasmota` — «Гирлянда»
- принтеры: Samsung SCX-3400, Canon IP7200 (тонеры/краски)

### Олеся
- климат: `climate.beokolesya` («Термостат Олеси»)
- свет: `switch.sonoff_mini_r2_lampolesya` — «Гирлянда», `switch.sonoff_mini_r2_lampolesya_2` — «Свет»
- медиа: `media_player.yandex_station_*` («Максимка», paused)

### Коридор (база Roborock + WLED)
- пылесос: `vacuum.s5_max` (официальная интеграция Roborock) — см. раздел «Пылесос», комнаты 16…22
- свет: `switch.sonoff_mini_r2_lamphall` — «Свет»
- WLED (сезонный, unavailable): `light.wled`, `light.wled_new_year_main`, `switch.wled_nightlight`, `number.wled_speed/intensity`, `select.wled_preset/playlist/color_palette`, `button.wled_restart`
- сеть: `sensor.mikrotik_router_download_speed` / `_upload_speed` / `_external_ip`, `binary_sensor.mikrotik_router_wan_status`
- вода: `switch.aqua_filter` / `aqua_light` / `aqua_pump`

### Кладовка
- `switch.storagepower_1` — «Свет» (реле power-метра)
- `sensor.storagepower_power` / `_energy_total` / `_temperature`

### Туалет — **защита от протечки** (вся система)
- тревоги: `binary_sensor.water_datchik_{kukhnia|vanna|stiralnaia_mashina|tualet|vvod|bak}_trevoga` (все off)
- мониторинг: `switch.water_datchik_*_monitoring` (тualet off, остальные on)
- приводы: `switch.water_privod_{vvod|bak}`, автопрофилактика `..._avto_profilaktika`, binary `..._neispravnost` / `..._polozhenie_ne_podtverzhdeno`
- профилактика: `number.water_privod_*_{chas|min}_profil`
- кнопки: `button.water_sbros_trevogi` (Сброс тревоги), `button.water_perezagruzit`
- ошибки плат: `binary_sensor.water_plata_{datchikov|rele}_otkaz`, `binary_sensor.water_knopki_indikatsiia_otkaz`

## Пылесос (Roborock S5 Max)

С 2026-10-17 основная — **официальная интеграция Roborock** (приложение Roborock, облако +
локальное управление). Состояние у неё стандартное, есть текущая комната, время и площадь.

| Сущность | Что | Для панели (`vacuum.*` в panel.json) |
|---|---|---|
| `vacuum.s5_max` | пылесос: cleaning / paused / returning / docked / idle / error | `entity` |
| `sensor.s5_max_status` | подробный статус: segment_cleaning, returning_home, charging, mapping… | `status` |
| `sensor.s5_max_battery` | заряд, % | `battery` |
| `sensor.s5_max_cleaning_time` | время текущей/последней уборки, мин | `cleanTime` |
| `sensor.s5_max_cleaning_area` | площадь текущей/последней уборки, м² | `cleanArea` |
| `sensor.s5_max_current_room` | **текущая комната** (Hall, Kitchen, …) | `currentRoom` |
| `binary_sensor.s5_max_cleaning` / `_charging` | идёт уборка / заряжается | — |
| `sensor.s5_max_vacuum_error` | код ошибки (none, main_brush_jammed…) | — |
| `sensor.s5_max_last_clean_begin` / `_end` | начало/конец последней уборки | — |
| `select.s5_max_cleaning_mode` / `_mop_intensity` / `_selected_map` | режим, швабра, выбранная карта | — |
| `image.koridor_s5_max_home` | карта «Home» (2026-10-17); `image.koridor_s5_max_map_0` и «Двушка» — старые | — |
| `sensor.s5_max_*_time_left` | ресурс щёток, фильтра, датчиков | — |

Комнаты карты «Home» (`roborock.get_maps`, 2026-10-17). Уборка — `vacuum.send_command
app_segment_clean [номера]` на `vacuum.s5_max`; «Имя на карте» — значение `sensor.s5_max_current_room`.

| № | Имя на карте | Комната |
|---|---|---|
| 16 | Hall | Коридор |
| 17 | Kitchen | Кухня |
| 18 | Olesya | У Олеси |
| 19 | Dima | У Димы |
| 20 | WC | Туалет |
| 21 | BathRoom | Ванная |
| 22 | BedRoom | Спальня |

### Устарело (Xiaomi Miot / Cloud Map Extractor — для панели не использовать, можно удалить из HA)

- `button.roborock_s5e_9e52_segment_16..24` — **номера от старой карты**: после новой карты
  16 = Коридор (было Спальня) и т. д. — уборка не тех комнат

- `vacuum.roborock_s5e_9e52_robot_cleaner` — всегда `unknown`
- `sensor.roborock_s5e_9e52_status` (sweeping / selected sweeping / paused / go charging / charging),
  `_battery_level`, `_props_clean_area`, `_props_clean_time` (unavailable), `select.roborock_s5e_9e52_mode`
- `button.roborock_s5e_9e52_start_sweep` / `_stop_sweeping` / `_start_charge` — есть `vacuum.s5_max`
- `image.roborock_s5_max_live_map`, `sensor.roborock_s5_max_rooms`, `button.roborock_s5_max_force_map_update` —
  Cloud Map Extractor, не обновляется с 2026-09-30 (облако Xiaomi tw/us недоступно)

## Свет — имена в HA уже русские

| Entity | Имя | Комната |
|---|---|---|
| `switch.sonoff_mini_r2_lampkitchen` | **Подсветка** | Кухня (фартук) |
| `switch.sonoff_mini_r2_lamphall` | Свет | Коридор |
| `switch.spalnia_liustra` | Свет | Спальня (люстра) |
| `switch.sonoff_mini_r2` | Свет | Дима |
| `switch.sonoff_mini_r2_lampolesya` | Гирлянда | Олеся |
| `switch.sonoff_mini_r2_lampolesya_2` | Свет | Олеся |
| `switch.dima_tasmota` | Гирлянда | Дима |
| `switch.kitchenpower_1` | Гирлянда | Кухня (power-реле) |
| `switch.power_room_1` | Гирлянда | Спальня (power-реле) |
| `switch.wled_nightlight` | Ночник | Коридор (unavailable) |

Весь свет — домен `switch` (Sonoff Mini R2 без димming). Подписи в quick-панели = friendly_name («Подсветка», «Свет», «Гирлянда»).

## Медиа

- `media_player.dune_hd` — Спальня (on)
- `media_player.denon_avr_x4000` — Спальня (on)
- `media_player.yandex_station_r10mdag001rwsg` — Кухня «Кухня меди» (idle)
- `media_player.yandex_station_xr...` — Олеся «Максимка» (paused)
- `media_player.tv_ue40eh5300` (+ `_2`, `_3`) — Кухня TV

## Безопасность (новое — бейджи в шапке панели!)

| Сущность | Статус | Смысл |
|---|---|---|
| `binary_sensor.gasdetector_gasdetector_gas` | off | Метан |
| `sensor.gasdetector_gasdetector_status` | БЕЗОПАСНО | Статус газа |
| `sensor.kukhnia_kontrol_ugarnogo_gaza_co_detector_status` | БЕЗОПАСНО | Угарный газ |
| `binary_sensor.water_datchik_*_trevoga` (6 шт.) | off | Протечка |
| `binary_sensor.atc_c515_opening` | **on** | Открытие (спальня) |

Логика панели: если любая тревога/on → красный бейдж в шапке, тап — детали.

## Датчики (интересные)

- `sensor.atc_c515_temperature` / `_humidity` / `_battery` — BLE в Спальне
- Растения: Ананас/Финик/Мирт (Мирт — **problem**)
- Power-метры: kitchenpower, power_room, storagepower (voltage/power/energy/temperature)
- `weather.forecast_home_assistant` — partlycloudy, 16.7°, hum 95% (для шапки/заставки)
- MikroTik: download/upload speed, external IP, wan status

## Сценарии / кнопки

- `script.pylesos_v_spalne` — «Пылесос в спальне»
- `script.wled_newyear_on/off`, `wled_elka_*` — гирлянда
- `button.water_sbros_trevogi` — сброс тревоги протечки
- `button.kukhnia_sistema_otopleniia_perezagruzit` — перезагрузка отопления

## Что из этого важно для панели

1. **Имена света уже русские** — quick-панель берёт friendly_name как есть («Подсветка», «Свет», «Гирлянда»)
2. **Пылесос: `vacuum.s5_max`** + `sensor.s5_max_*` (статус, заряд, время, площадь, текущая комната); комнаты — номера карты «Home» (16…22)
3. **Климат: 4 термостата** — Beok: Дима/Олеся/Спальня; WBR3: Кухня (тёплый пол). Панель встанет в Кухню вторым climate
4. **Система отопления** (`kukhnia_sistema_otopleniia_*` + `termo_*`): котёл, режим AUTO, бинарники «зона греет» + вкл/выкл термостата зоны, перезагрузка — блок «Котёл/Отопление» в UI
5. **Безопасность в шапке**: газ (метан + CO), протечка (6 датчиков), открытие ATC — при тревоге красный бейдж
6. **Комнаты без climate** (Коридор, Туалет, Кладовка) — тайлы `plain`/`widget`; Коридор = пылесос
7. **Карта Roborock** (`image.koridor_s5_max_home`) — можно показывать на тайле коридора, если размер позволяет
8. **WLED** — сезонный, unavailable; quick-панель скрывает unavailable
9. **Пустые areas** (Гостиная, Чехова 375) — не рисовать в tileview
10. **Гирлянды на power-метрах** (kitchenpower_1, power_room_1) — релейные «Гирлянды», тоже toggle

## Автообнаружение (/api/template)

```jinja
{# Комнаты с climate + светом #}
{% set ns = namespace(rooms=[]) %}
{% for aid in areas() %}
  {% set ents = area_entities(aid) %}
  {% set clim = ents | select('search', 'climate.') | list %}
  {% set sw = ents | select('search', 'switch.') | list %}
  {% if clim or sw %}
    {% set ns.rooms = ns.rooms + [{
      'name': area_name(aid), 'climate': clim, 'switches': sw
    }] %}
  {% endif %}
{% endfor %}
{{ {'rooms': ns.rooms} | tojson }}

{# Пылесос-комнаты #}
{{ states.button | selectattr('entity_id', 'search', 'segment_')
   | map(attribute='entity_id') | list }}

{# Своя комната панели #}
{% set aid = area_id('climate.panel_XXX') %}
{{ {'room': area_name(aid)} | tojson if aid else {} }}
```

Замечания:
- `areas` — функция `areas()` (HA 2026.x); `area_entities` возвращает entity_id (строки)
- `friendly_name` в REST отдаётся в UTF-8 — на ESP32 парсить как есть
