/**
 * @file UiWeather.h
 * @brief Цветные значки погоды для панели — рисование на lv_canvas.
 *
 * Значки собраны из простых фигур (docs/weather-icons.html): 8 состояний,
 * бокс 40 px. Одним глифом иконочного шрифта многоцветный значок не нарисовать,
 * поэтому значки рисуются процедурно: геометрия задана в юнитах макета (0…100),
 * масштабируется в пиксели канвы.
 */
#pragma once

#include <lvgl.h>

#include "UiModel.h"

namespace panel {
namespace ui {
namespace weather {

/**
 * @brief Состояние HA (weather.*::state) -> базовый значок (8 видов).
 * @param state Строка состояния HA (sunny, cloudy, rainy, snowy-rainy …).
 * @return Значок состояния; для неизвестных/пустых — «переменно».
 */
WxState fromHa(const char* state);

/**
 * @brief Короткое название состояния по-русски («Ясно», «Дождь» …).
 * @param st Значок состояния.
 * @return Строка-литерал (живёт всё время работы программы).
 */
const char* name(WxState st);

/**
 * @brief Перерисовывает значок в canvas под состояние.
 * @param canvas lv_canvas с буфером TRUE_COLOR (см. dial::blkWeather), сторона size.
 * @param st     Состояние погоды.
 * @param size   Сторона канвы в пикселях (макет масштабируется из юнитов 0…100).
 */
void draw(lv_obj_t* canvas, WxState st, int size);

}  // namespace weather
}  // namespace ui
}  // namespace panel
