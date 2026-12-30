/**
 * @file UiVacuum.h
 * @brief Тайл Коридора: пылесос (кольцо батареи, статус, сетка комнат,
 *        кнопки управления; docs/ui-mockup-v2.html, .vtop/.rg/.vb).
 */
#pragma once

#include <lvgl.h>

namespace panel {
namespace ui {
namespace vacuum {

/**
 * @brief Создаёт тайл пылесоса внутри родителя (тело тайла 480×364).
 * @param parent контейнер тайла
 */
void create(lv_obj_t* parent);

/**
 * @brief Синхронизирует тайл с g_model.
 * @note Вызывать при изменении g_modelRev.
 */
void sync();

}  // namespace vacuum
}  // namespace ui
}  // namespace panel
