/**
 * @file ha_client.h
 * @brief Клиент WebSocket API Home Assistant (фоновая задача FreeRTOS).
 */
#pragma once

#include <Arduino.h>

namespace ha {

/** Состояние связи с HA. */
enum class Link : uint8_t { Down, Auth, Online, Failed };

/**
 * @brief Запускает клиента в отдельной задаче (ядро 0).
 * @param host  Адрес HA.
 * @param port  Порт (обычно 8123).
 * @param token Долгосрочный токен доступа.
 * @note Все нужные сущности должны быть уже добавлены в haCache().
 */
void begin(const char* host, uint16_t port, const char* token);

/** Текущее состояние связи (для индикатора в шапке). */
Link link();

// Команды ставятся в очередь и отправляются фоновой задачей — UI не блокируется.
void toggle(int idx);               ///< homeassistant.toggle
void setBrightness(int idx, int pct); ///< light.turn_on, brightness_pct 1..100
void setTemperature(int idx, float t); ///< climate.set_temperature

/** Вид команды пылесоса (vacuum.*). */
enum class Vac : uint8_t { Stop, Start, Dock, Pause };

/**
 * @brief climate.set_hvac_mode одной из масок hvac::Off/Heat/Auto/Eco.
 * @note Если режим недоступен (нет в hvac_modes), HA команду проигнорирует.
 */
void setHvacMode(int idx, uint8_t modeBit);

/** vacuum.stop / vacuum.start / vacuum.return_to_base / vacuum.pause. */
void vacuumCmd(int idx, Vac cmd);

/** Сколько сегментов уходит одной командой (= сетка комнат на экране). */
constexpr int MaxSegments = 7;

/**
 * @brief Уборка выбранных комнат одной командой (Roborock, протокол miio):
 *        vacuum.send_command, command app_segment_clean, params [id, …].
 * @note Нажимать подряд несколько button.*_segment_* нельзя: каждое нажатие
 *       начинает новую уборку и отменяет предыдущую.
 */
void vacuumSegments(int idx, const uint8_t* ids, int n);

/** homeassistant.turn_on — для scene.* / script.* (у них нет toggle) и открытия крана. */
void turnOn(int idx);

/** homeassistant.turn_off — явное выключение (закрыть кран). */
void turnOff(int idx);

/** select.select_next (по кругу) — следующий режим котла. */
void selectNext(int idx);

/** button.press — запуск сегмента уборки пылесоса. */
void press(int idx);

}  // namespace ha
