/**
 * @file UiIcons.h
 * @brief Кодпоинты иконочного шрифта и хелперы для вывода иконок в lv_label.
 *
 * Иконки — одноцветные глифы Material Design Icons, извлечённые из
 * demo/Guition-ESP32/fonts/materialdesignicons-webfont.ttf (scripts/gen_fonts.ps1).
 * Каждый глиф отвечает за свой SVG-символ из docs/ui-mockup-v2.html.
 */
#pragma once

#include <lvgl.h>
#include <string.h>

#include "UiTheme.h"

namespace panel {
namespace ui {
namespace icons {

// Один в один из <symbol id="i-*"> макета
constexpr uint32_t Wifi = 0xF05A9;          ///< i-wifi
constexpr uint32_t WifiOff = 0xF05AA;       ///< i-wifioff
constexpr uint32_t Shield = 0xF0565;        ///< i-shield (щит с галкой)
constexpr uint32_t Drop = 0xF058C;          ///< i-drop
constexpr uint32_t Therm = 0xF050F;         ///< i-therm
constexpr uint32_t Flame = 0xF0238;         ///< i-flame (запрос тепла)
constexpr uint32_t Boiler = 0xF0438;        ///< i-boiler (котёл)
constexpr uint32_t Bulb = 0xF0336;          ///< i-bulb (лампочка)
constexpr uint32_t Tree = 0xF0405;          ///< i-tree (ёлка)
constexpr uint32_t Vac = 0xF070D;           ///< i-vac (пылесос)
constexpr uint32_t Home = 0xF02DC;          ///< i-home
constexpr uint32_t Stop = 0xF04DB;          ///< i-stop
constexpr uint32_t Play = 0xF040A;          ///< i-play
constexpr uint32_t Pause = 0xF03E4;         ///< i-pause
constexpr uint32_t Check = 0xF012C;         ///< i-check
constexpr uint32_t Batt = 0xF0079;          ///< i-batt
constexpr uint32_t Clock = 0xF0150;         ///< i-clock
constexpr uint32_t Area = 0xF0570;          ///< i-area (сетка комнат)
constexpr uint32_t Sun = 0xF05A8;           ///< i-sun (яркость)
constexpr uint32_t Lock = 0xF0341;          ///< i-lock
constexpr uint32_t Moon = 0xF0594;          ///< i-moon (ночной)
constexpr uint32_t Power = 0xF0425;         ///< i-power (перезагрузка)
constexpr uint32_t Up = 0xF005D;            ///< i-up (тренд ↑)
constexpr uint32_t Down = 0xF0045;          ///< i-down (тренд ↓)
constexpr uint32_t Warn = 0xF0026;          ///< i-warn (треугольник)
constexpr uint32_t Alert = 0xF1502;         ///< i-alert (капля с «!»)
constexpr uint32_t ChevronLeft = 0xF0141;   ///< ‹ (соседняя комната)
constexpr uint32_t ChevronRight = 0xF0142;  ///< ›
constexpr uint32_t Minus = 0xF0374;         ///< кнопка − на дайяле
constexpr uint32_t Plus = 0xF0415;          ///< кнопка + на дайяле
constexpr uint32_t Spark = 0xF0674;         ///< i-spark (MDI creation; прежний значок гирлянды)
// Значки ячеек нижней панели (те же глифы MDI, что в превью веб-редактора)
constexpr uint32_t Strip = 0xF1051;         ///< подсветка (MDI led-strip-variant)
constexpr uint32_t Garland = 0xF12BA;       ///< гирлянда (MDI string-lights)
constexpr uint32_t Socket = 0xF07E7;        ///< розетка (MDI power-socket-eu)
constexpr uint32_t Fan = 0xF0210;           ///< вентилятор (MDI fan)

/** Кодпоинт -> UTF-8 (в буфер помещается до 4 байт + '\0'). */
inline void encode(uint32_t cp, char* buf) {
  int n = 0;
  if (cp < 0x80) {
    buf[n++] = (char)cp;
  } else if (cp < 0x800) {
    buf[n++] = (char)(0xC0 | (cp >> 6));
    buf[n++] = (char)(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    buf[n++] = (char)(0xE0 | (cp >> 12));
    buf[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
    buf[n++] = (char)(0x80 | (cp & 0x3F));
  } else {
    buf[n++] = (char)(0xF0 | (cp >> 18));
    buf[n++] = (char)(0x80 | ((cp >> 12) & 0x3F));
    buf[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
    buf[n++] = (char)(0x80 | (cp & 0x3F));
  }
  buf[n] = '\0';
}

/** Ставит глиф в уже созданный lv_label. */
inline void set(lv_obj_t* label, uint32_t cp) {
  char buf[8];
  encode(cp, buf);
  // Тот же значок — не трогаем: lv_label_set_text инвалидирует подпись всегда
  if (strcmp(lv_label_get_text(label), buf) == 0) return;
  lv_label_set_text(label, buf);
}

/**
 * @brief Создаёт lv_label с иконкой.
 * @param parent  родитель
 * @param cp      кодпоинт из icons::*
 * @param font    шрифт: FONT_ICO (20…26 px) или FONT_ICO_S (15…18 px)
 * @return созданный label
 */
inline lv_obj_t* create(lv_obj_t* parent, uint32_t cp, const lv_font_t* font = FONT_ICO) {
  lv_obj_t* l = lv_label_create(parent);
  set(l, cp);
  lv_obj_set_style_text_font(l, font, 0);
  return l;
}

/**
 * @brief Значок i-area из макета (квадрат, «шапка» и левая колонка) — рамкой из
 *        объектов LVGL: в шрифте MDI такого глифа нет (view-grid — другой рисунок).
 * @param parent родитель
 * @param s      сторона значка, px (24 — как FONT_ICO, 16 — как FONT_ICO_S)
 * @param color  цвет линий
 * @return контейнер значка (позиционируется как обычный объект)
 */
inline lv_obj_t* area(lv_obj_t* parent, int s, uint32_t color) {
  const int pad = s / 8, w = s - 2 * pad, t = s >= 20 ? 2 : 1;  // поле и толщина линий
  lv_obj_t* box = lv_obj_create(parent);
  lv_obj_remove_style_all(box);
  lv_obj_set_size(box, s, s);
  lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_t* frame = lv_obj_create(box);
  lv_obj_remove_style_all(frame);
  lv_obj_set_size(frame, w, w);
  lv_obj_set_pos(frame, pad, pad);
  lv_obj_set_style_border_width(frame, t, 0);
  lv_obj_set_style_border_color(frame, lv_color_hex(color), 0);
  lv_obj_set_style_radius(frame, t + 1, 0);
  lv_obj_t* hl = lv_obj_create(box);  // линия «шапки» (y = 9 из 24)
  lv_obj_remove_style_all(hl);
  lv_obj_set_size(hl, w, t);
  lv_obj_set_pos(hl, pad, pad + w / 3 - t / 2);
  lv_obj_set_style_bg_color(hl, lv_color_hex(color), 0);
  lv_obj_set_style_bg_opa(hl, LV_OPA_COVER, 0);
  lv_obj_t* vl = lv_obj_create(box);  // левая колонка (x = 9 из 24)
  lv_obj_remove_style_all(vl);
  lv_obj_set_size(vl, t, w - w / 3);
  lv_obj_set_pos(vl, pad + w / 3 - t / 2, pad + w / 3);
  lv_obj_set_style_bg_color(vl, lv_color_hex(color), 0);
  lv_obj_set_style_bg_opa(vl, LV_OPA_COVER, 0);
  return box;
}

}  // namespace icons
}  // namespace ui
}  // namespace panel
