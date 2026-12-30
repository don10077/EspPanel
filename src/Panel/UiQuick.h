/**
 * @file UiQuick.h
 * @brief Нижняя quick-панель (60 px): 3 ячейки свет/ёлка/пылесос либо
 *        плашка автономного режима (docs/ui-mockup-v2.html, .quick/.qc/.strip).
 */
#pragma once

#include <lvgl.h>

namespace panel {
namespace ui {
namespace quick {

/// Обработчик кнопки «Wi-Fi» в плашке автономного режима (открыть экран Wi-Fi).
void setWifiHandler(void (*fn)());

/// Переход на экран пылесоса (удержание ячейки пылесоса / «Уборки»).
void setVacuumHandler(void (*fn)());

/**
 * @brief Создаёт панель внизу тайла (координаты внутри тайла 480×424).
 * @param parent контейнер тайла комнаты
 */
void create(lv_obj_t* parent);

/**
 * @brief Синхронизирует панель с g_model (ячейки или плашка).
 * @note Вызывать при изменении g_modelRev.
 */
void sync();

}  // namespace quick
}  // namespace ui
}  // namespace panel
