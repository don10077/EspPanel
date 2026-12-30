/**
 * @file UiWeatherScreen.h
 * @brief Экран «Погода» — оверлей поверх основного экрана (docs/weather-screen.html).
 *
 * Открывается тапом по блоку погоды на дайяле. Сверху «Почасовой прогноз»:
 * 8 столбиков (время · цветной значок · вероятность осадков) и под ними кривая
 * температуры с подписями. Ниже — «На неделю»: 7 столбцов (день · значок ·
 * дневная · ночная). Данные часов/дней — ha::forecast() (weather.get_forecasts),
 * текущие улица/значок — g_model.
 */
#pragma once

#include <lvgl.h>

namespace panel {
namespace ui {
namespace wxscreen {

/**
 * @brief Создаёт окно погоды (скрыто, пока overlay != Weather).
 * @param parent Слой поверх остальных (lv_layer_top).
 */
void create(lv_obj_t* parent);

/** Заполняет окно из модели и кэша прогноза (вызывать из ui::tick). */
void sync();

/** Открыть экран «Погода». */
void open();

/** Вернуться на основной экран (тайл текущего термостата). */
void close();

}  // namespace wxscreen
}  // namespace ui
}  // namespace panel
