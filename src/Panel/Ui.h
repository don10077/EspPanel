/**
 * @file Ui.h
 * @brief Интерфейс панели: шапка с общей информацией, комнаты и нижняя навигация.
 */
#pragma once

#include "PanelConfig.h"

namespace panel {
namespace ui {

/**
 * @brief Создаёт все экраны один раз. Дальше виджеты только обновляются.
 * @note Вызывать из задачи интерфейса после display::begin().
 */
void begin(const PanelCfg& cfg);

/**
 * @brief Подтягивает изменения из кэша HA в виджеты (раз в ~100 мс).
 * @note Перерисовываются только те виджеты, у которых изменился rev.
 */
void tick();

/** Время последнего прохода задачи UI (millis), 0 — проходов ещё не было. */
uint32_t lastTickMs();

}  // namespace ui
}  // namespace panel
