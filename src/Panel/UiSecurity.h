/**
 * @file UiSecurity.h
 * @brief Тело окна «Безопасность» (под шапкой UiHeader, security=true):
 *        вода (краны + зоны защиты), воздух (CO/метан), сброс тревоги и
 *        удержание «Открыть воду» (docs/ui-mockup-v2.html, .sf/.cx).
 */
#pragma once

#include <lvgl.h>

namespace panel {
namespace ui {
namespace security {

/**
 * @brief Создаёт тело окна поверх экрана (скрыто, пока overlay != Security).
 * @param parent слой или контейнер оверлея (480×480)
 */
void create(lv_obj_t* parent);

/**
 * @brief Синхронизирует окно с g_model (видимость, зоны, датчики, удержание).
 * @note Вызывать при изменении g_modelRev.
 */
void sync();

}  // namespace security
}  // namespace ui
}  // namespace panel
