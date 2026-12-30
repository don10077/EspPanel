/**
 * @file UiDial.h
 * @brief Дайял термостата (docs/ui-mockup-v2.html, .dial): дуга 270° с
 *        градиентом, маркер текущей температуры, свечение при запросе тепла,
 *        центральные значения, боковые колонки, кнопки −/+ и режимы.
 */
#pragma once

#include <lvgl.h>

namespace panel {
namespace ui {
namespace dial {

/**
 * @brief Создаёт дайял внутри родителя (480×364 — тело экрана).
 * @param parent контейнер тайла комнаты
 * @param tile   номер тайла: дайял показывает данные этого тайла (Model::tileDial)
 * @note Можно вызывать несколько раз (по дайялу на комнату, до MaxDialTiles).
 */
void create(lv_obj_t* parent, int tile);

/**
 * @brief Синхронизирует все созданные дайялы с g_model (каждый — со своим тайлом).
 * @note Вызывать, когда в g_dirty стоит dirty::Dial.
 */
void sync();

/// Палец держит ручку какого-то дайяла (свайп в это время страницы не листает).
bool dragging();

}  // namespace dial
}  // namespace ui
}  // namespace panel
