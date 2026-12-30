/**
 * @file UiHeader.h
 * @brief Шапка экрана (56 px): Wi-Fi, щит, переключатель комнат, часы;
 *        вариант «Безопасность» (назад + заголовок + плашка) и красный
 *        режим тревоги (docs/ui-mockup-v2.html, .hd).
 */
#pragma once

#include <lvgl.h>

namespace panel {
namespace ui {
namespace header {

/// Указатели на интерактивные элементы — их событиями занимается Ui.cpp.
struct View {
  lv_obj_t* root = nullptr;
  lv_obj_t* shield = nullptr;      ///< щит: тап → окно «Безопасность»
  lv_obj_t* back = nullptr;        ///< ‹ в шапке «Безопасность»
  lv_obj_t* alarmHide = nullptr;   ///< «Скрыть» в режиме тревоги
  lv_obj_t* gesture = nullptr;     ///< объект для свайпа вниз (шторка)
  lv_obj_t* time = nullptr;        ///< часы: долгий тап → сервисный экран GPIO
};

/// Вид шапки: главная или шапка окна (назад + заголовок + плашка).
enum Kind : int { Main = 0, Security = 1, Heating = 2 };

/**
 * @brief Создаёт шапку.
 * @param parent контейнер (экран или оверлей)
 * @param kind   Main — главная; Security / Heating — шапка окна. Часы в шапке окна
 *               видны только в режиме тревоги (в макете их там нет).
 * @return указатели на кнопки; событийные подписки делает вызывающая сторона
 */
View create(lv_obj_t* parent, int kind);

/**
 * @brief Синхронизирует шапки с g_model: тревога, комнаты, связь, часы/дата.
 * @note Вызывать, когда в g_dirty стоит dirty::Header.
 */
void sync();

/**
 * @brief Только часы и дата (перерисовка — лишь при смене минуты).
 * @note Достаточно раз в секунду; раньше время проверялось на каждом проходе задачи UI.
 */
void tickClock();

}  // namespace header
}  // namespace ui
}  // namespace panel
