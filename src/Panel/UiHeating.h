/**
 * @file UiHeating.h
 * @brief Тело окна «Отопление» (под шапкой UiHeader, вид Heating): котёл и его
 *        режим, зоны — «греет сейчас» и вкл/выкл термостата зоны
 *        (docs/ui-mockup-v2.html, сцена 12). Открывается тапом по «котёл» на дайяле.
 */
#pragma once

#include <lvgl.h>

namespace panel {
namespace ui {
namespace heating {

/**
 * @brief Создаёт окно поверх экрана (скрыто, пока overlay != Heating).
 * @param parent слой оверлеев (480×480)
 */
void create(lv_obj_t* parent);

/**
 * @brief Синхронизирует окно с g_model.heat (видимость, котёл, режим, зоны).
 * @note Вызывать при изменении g_modelRev.
 */
void sync();

}  // namespace heating
}  // namespace ui
}  // namespace panel
