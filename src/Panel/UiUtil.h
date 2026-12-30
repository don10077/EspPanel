/**
 * @file UiUtil.h
 * @brief Мелкие хелперы LVGL для виджетов UI: контейнеры, подписи, смена текста.
 */
#pragma once

#include <lvgl.h>

#include <string.h>

namespace panel {
namespace ui {
namespace util {

/**
 * @brief Создаёт пустой контейнер без стилей темы (позиция и размер явные).
 * @param parent  родитель
 * @param w, h    размер
 * @param x, y    позиция
 */
inline lv_obj_t* box(lv_obj_t* parent, int w, int h, int x = 0, int y = 0) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, w, h);
  lv_obj_set_pos(o, x, y);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

/**
 * @brief Подпись с явным шрифтом и цветом.
 * @param text  исходная строка (LVGL делает копию)
 */
inline lv_obj_t* label(lv_obj_t* parent, const lv_font_t* font, uint32_t color,
                       const char* text = "") {
  lv_obj_t* l = lv_label_create(parent);
  lv_label_set_text(l, text);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
  return l;
}

/**
 * @brief Ставит текст, только если он отличается (не дёргает инвалидацию LVGL).
 * @return true — текст изменился (ширина подписи пересчитается на разметке).
 */
inline bool setText(lv_obj_t* l, const char* text) {
  if (!l) return false;
  if (strcmp(lv_label_get_text(l), text) == 0) return false;
  lv_label_set_text(l, text);
  return true;
}

// ── Стили и видимость «только при изменении» ──
//
// В LVGL 8 любой lv_obj_set_style_*() и lv_obj_clear_flag(HIDDEN) инвалидирует
// объект (а то и пересчитывает разметку), даже если значение то же самое.
// sync() окон вызывается на каждое изменение модели, поэтому без этих проверок
// открытое окно перерисовывалось целиком от любой мелочи (влажность, пылесос…).

/// Локальное свойство-цвет: ставим, только если оно другое.
inline void styleColor(lv_obj_t* o, lv_style_prop_t prop, lv_color_t c, lv_style_selector_t sel = 0) {
  if (!o) return;
  lv_style_value_t v;
  if (lv_obj_get_local_style_prop(o, prop, &v, sel) == LV_RES_OK && v.color.full == c.full) return;
  v.color = c;
  lv_obj_set_local_style_prop(o, prop, v, sel);
}

/// Локальное числовое свойство (прозрачность, толщина…): ставим, только если другое.
inline void styleNum(lv_obj_t* o, lv_style_prop_t prop, int32_t n, lv_style_selector_t sel = 0) {
  if (!o) return;
  lv_style_value_t v;
  if (lv_obj_get_local_style_prop(o, prop, &v, sel) == LV_RES_OK && v.num == n) return;
  v.num = n;
  lv_obj_set_local_style_prop(o, prop, v, sel);
}

inline void setBgColor(lv_obj_t* o, uint32_t hex) { styleColor(o, LV_STYLE_BG_COLOR, lv_color_hex(hex)); }
inline void setTextColor(lv_obj_t* o, uint32_t hex) { styleColor(o, LV_STYLE_TEXT_COLOR, lv_color_hex(hex)); }
inline void setTextColor(lv_obj_t* o, lv_color_t c) { styleColor(o, LV_STYLE_TEXT_COLOR, c); }
inline void setBorderColor(lv_obj_t* o, lv_color_t c) { styleColor(o, LV_STYLE_BORDER_COLOR, c); }
inline void setBgColor(lv_obj_t* o, lv_color_t c) { styleColor(o, LV_STYLE_BG_COLOR, c); }
inline void setBgOpa(lv_obj_t* o, lv_opa_t opa) { styleNum(o, LV_STYLE_BG_OPA, opa); }
inline void setOpa(lv_obj_t* o, lv_opa_t opa) { styleNum(o, LV_STYLE_OPA, opa); }

/// Показать/спрятать: флаг HIDDEN трогаем, только если видимость меняется.
inline void show(lv_obj_t* o, bool visible) {
  if (!o) return;
  const bool hidden = lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN);
  if (visible == !hidden) return;
  if (visible) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

/// Состояние (CHECKED и т. п.): трогаем, только если оно меняется.
inline void setState(lv_obj_t* o, lv_state_t st, bool on) {
  if (!o || lv_obj_has_state(o, st) == on) return;
  if (on) lv_obj_add_state(o, st);
  else lv_obj_clear_state(o, st);
}

}  // namespace util
}  // namespace ui
}  // namespace panel
