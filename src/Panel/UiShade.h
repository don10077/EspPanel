/**
 * @file UiShade.h
 * @brief Шторка настроек (свайп вниз от шапки) и список демо-сцен
 *        (долгий тап по футеру шторки; docs/ui-mockup-v2.html, .shade).
 */
#pragma once

#include <lvgl.h>

namespace panel {
namespace ui {
namespace shade {

/// Обработчик кнопки «Сменить» (открыть экран настройки Wi-Fi).
void setWifiHandler(void (*fn)());

/**
 * @brief Обработчик входа в дежурный режим (вызывается один раз на каждый вход).
 * @note Шторку и список демо-сцен шторка закрывает сама; обработчик решает,
 *       куда перейти (Ui.cpp: стартовый экран, если включён shade.returnStart).
 */
void setDimHandler(void (*fn)());

/**
 * @brief Создаёт шторку и селектор сцен (скрыты) на слое оверлея.
 * @param parent слой или контейнер оверлея (480×480)
 */
void create(lv_obj_t* parent);

/**
 * @brief Синхронизирует видимость и яркость с g_model.
 * @note Вызывать при изменении g_modelRev.
 */
void sync();

/**
 * @brief Применяет яркость подсветки: базовую либо приглушённую по таймеру
 *        бездействия (g_model.shade.dimSec; 0 — не гасить). Вызывать из ui::tick().
 */
void tick();

/**
 * @brief Экран сейчас в дежурном режиме (приглушён по таймеру бездействия).
 * @note В дежурке uiTask работает с пониженным приоритетом (см. tick()):
 *       ядро 1 достаётся loop() — вебу и MQTT. Приложение может опрашивать
 *       её, чтобы продлить интервал ожидания в uiTask.
 */
bool isDimmed();

}  // namespace shade
}  // namespace ui
}  // namespace panel
