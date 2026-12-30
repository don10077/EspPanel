#include "UiHeating.h"

#include <stdio.h>
#include <string.h>

#include "UiBinding.h"
#include "UiIcons.h"
#include "UiModel.h"
#include "UiTheme.h"
#include "UiUtil.h"

namespace panel {
namespace ui {
namespace heating {

namespace {

// Геометрия (docs/ui-mockup-v2.html, сцена 12: .sf/.cx/.rowx/.zr)
constexpr int W = 480;
constexpr int H = 480;
constexpr int SF_X = 14, SF_W = 452;   ///< padding 0 14px
constexpr int CX1_Y = 56;              ///< карточка «Котёл / Режим»
constexpr int ROWX_H = 44;
constexpr int CX_PAD = 10;
constexpr int CX1_H = 2 * ROWX_H + 2 * CX_PAD;
constexpr int CX2_Y = CX1_Y + CX1_H + 10;  ///< карточка «ЗОНЫ»
constexpr int ZR_H = 40;
constexpr int ZONES_VIS = 5;           ///< строк без прокрутки (как в макете)
constexpr int ZONES_MAX = 8;
constexpr int HINT_Y = 426;

struct HView {
  lv_obj_t* root = nullptr;
  lv_obj_t* boilSw = nullptr;
  lv_obj_t* boilNa = nullptr;
  lv_obj_t* modeRow = nullptr;
  lv_obj_t* modeVal = nullptr;
  lv_obj_t* zoneBox = nullptr;
  lv_obj_t* zoneEmpty = nullptr;
  lv_obj_t* zr[ZONES_MAX] = {};
  lv_obj_t* zDot[ZONES_MAX] = {};
  lv_obj_t* zName[ZONES_MAX] = {};
  lv_obj_t* zSt[ZONES_MAX] = {};
  lv_obj_t* zSw[ZONES_MAX] = {};
};

HView g_v;

/// Переключатель как .tg макета: синий, когда включён. Нажатие ловит вся строка.
lv_obj_t* mkSwitch(lv_obj_t* parent) {
  lv_obj_t* sw = lv_switch_create(parent);
  lv_obj_set_size(sw, 46, 26);
  lv_obj_align(sw, LV_ALIGN_RIGHT_MID, -12, 0);
  lv_obj_clear_flag(sw, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_bg_color(sw, lv_color_hex(0x3A4256), LV_PART_MAIN);
  lv_obj_set_style_bg_color(sw, lv_color_hex(theme::Accent), LV_PART_INDICATOR | LV_STATE_CHECKED);
  lv_obj_set_style_bg_color(sw, lv_color_hex(theme::Ink), LV_PART_KNOB);
  lv_obj_set_style_pad_all(sw, -3, LV_PART_KNOB);
  return sw;
}

void setSwitch(lv_obj_t* sw, bool on) {
  if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
  else lv_obj_clear_state(sw, LV_STATE_CHECKED);
}

void onBoiler(lv_event_t*) { binding::onHeatBoiler(); }
void onMode(lv_event_t*) { binding::onHeatMode(); }
void onZone(lv_event_t* e) { binding::onHeatZone((int)(intptr_t)lv_event_get_user_data(e)); }

/// Строка карточки «Котёл»: значок, подпись слева (.rowx).
lv_obj_t* mkRow(lv_obj_t* card, int y, uint32_t ico, const char* text) {
  lv_obj_t* r = util::box(card, SF_W, ROWX_H, 0, y);
  lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_t* i = icons::create(r, ico, FONT_ICO);
  lv_obj_set_style_text_color(i, lv_color_hex(theme::Muted), 0);
  lv_obj_align(i, LV_ALIGN_LEFT_MID, 12, 0);
  lv_obj_t* t = util::label(r, FONT_M, theme::Ink, text);
  lv_obj_align(t, LV_ALIGN_LEFT_MID, 46, 0);
  return r;
}

lv_obj_t* mkCard(lv_obj_t* parent, int y, int h) {
  lv_obj_t* c = util::box(parent, SF_W, h, SF_X, y);
  lv_obj_set_style_bg_color(c, lv_color_hex(theme::Card), 0);
  lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(c, 16, 0);
  return c;
}

void build(lv_obj_t* parent) {
  HView& v = g_v;
  v.root = util::box(parent, W, H, 0, 0);
  lv_obj_set_style_bg_color(v.root, lv_color_hex(theme::Bg), 0);  // окно непрозрачное
  lv_obj_set_style_bg_opa(v.root, LV_OPA_COVER, 0);
  lv_obj_add_flag(v.root, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(v.root, LV_OBJ_FLAG_HIDDEN);

  // ── Котёл и режим ──
  lv_obj_t* c1 = mkCard(v.root, CX1_Y, CX1_H);
  lv_obj_t* rb = mkRow(c1, CX_PAD, icons::Boiler, "Котёл");
  lv_obj_add_event_cb(rb, onBoiler, LV_EVENT_CLICKED, nullptr);
  v.boilSw = mkSwitch(rb);
  v.boilNa = util::label(rb, FONT_S, theme::Dim, "нет связи");
  lv_obj_align(v.boilNa, LV_ALIGN_RIGHT_MID, -14, 0);

  v.modeRow = mkRow(c1, CX_PAD + ROWX_H, icons::Clock, "Режим");
  lv_obj_add_event_cb(v.modeRow, onMode, LV_EVENT_CLICKED, nullptr);
  v.modeVal = util::label(v.modeRow, FONT_S, theme::Muted, "");
  lv_obj_align(v.modeVal, LV_ALIGN_RIGHT_MID, -14, 0);

  // ── Зоны ──
  const int boxH = ZONES_VIS * ZR_H;
  lv_obj_t* c2 = mkCard(v.root, CX2_Y, 36 + boxH + 8);
  lv_obj_t* h3 = util::label(c2, FONT_S, theme::Dim, "ЗОНЫ");
  lv_obj_set_style_text_letter_space(h3, 1, 0);
  lv_obj_set_pos(h3, 12, 12);
  v.zoneBox = util::box(c2, SF_W, boxH, 0, 36);
  lv_obj_set_flex_flow(v.zoneBox, LV_FLEX_FLOW_COLUMN);
  lv_obj_add_flag(v.zoneBox, LV_OBJ_FLAG_SCROLLABLE);   // больше 5 зон — прокрутка
  lv_obj_set_scroll_dir(v.zoneBox, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(v.zoneBox, LV_SCROLLBAR_MODE_OFF);
  v.zoneEmpty = util::label(v.zoneBox, FONT_S, theme::Dim, "Зон нет — задайте их в веб-интерфейсе");
  lv_obj_set_style_pad_left(v.zoneEmpty, 12, 0);
  for (int i = 0; i < ZONES_MAX; i++) {
    lv_obj_t* r = util::box(v.zoneBox, SF_W, ZR_H, 0, 0);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, onZone, LV_EVENT_CLICKED, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
    v.zDot[i] = util::box(r, 10, 10, 12, (ZR_H - 10) / 2);
    lv_obj_set_style_radius(v.zDot[i], LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(v.zDot[i], LV_OPA_COVER, 0);
    v.zName[i] = util::label(r, FONT_M, theme::Ink, "");
    lv_label_set_long_mode(v.zName[i], LV_LABEL_LONG_DOT);
    lv_obj_set_width(v.zName[i], 230);
    lv_obj_align(v.zName[i], LV_ALIGN_LEFT_MID, 32, 0);
    v.zSt[i] = util::label(r, FONT_S, theme::Dim, "");
    lv_obj_set_width(v.zSt[i], 80);
    lv_obj_set_style_text_align(v.zSt[i], LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(v.zSt[i], LV_ALIGN_RIGHT_MID, -12 - 46 - 10, 0);
    v.zSw[i] = mkSwitch(r);
    v.zr[i] = r;
  }

  lv_obj_t* hint = util::label(v.root, FONT_S, theme::Dim, "Переключатель — термостат зоны вкл/выкл");
  lv_obj_set_width(hint, W);
  lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(hint, 0, HINT_Y);
}

}  // namespace

void create(lv_obj_t* parent) { build(parent); }

void sync() {
  HView& v = g_v;
  if (!v.root) return;
  const Model& m = g_model;
  const bool show = (m.overlay == Overlay::Heating);
  util::show(v.root, show);
  if (!show) return;
  const HeatingM& h = m.heat;

  // Котёл: переключатель; не задан / не отвечает — «нет связи»
  if (h.boilerNa) {
    util::show(v.boilSw, false);
    util::show(v.boilNa, true);
  } else {
    util::show(v.boilSw, true);
    util::show(v.boilNa, false);
    setSwitch(v.boilSw, h.boilerOn);
  }

  // Режим: «AUTO ›» — тап переключает на следующий (select.select_next)
  if (h.mode) {
    util::show(v.modeRow, true);
    char b[40];
    snprintf(b, sizeof(b), "%s \xE2\x80\xBA", h.mode);
    util::setText(v.modeVal, b);
  } else {
    util::setText(v.modeVal, "—");
  }

  // Зоны: точка и «греет» оранжевые; иначе «ждёт» (вкл) / «выкл»
  const int n = h.zoneCount < ZONES_MAX ? h.zoneCount : ZONES_MAX;
  util::show(v.zoneEmpty, n == 0);
  for (int i = 0; i < ZONES_MAX; i++) {
    if (i >= n || !h.zones[i]) {
      util::show(v.zr[i], false);
      continue;
    }
    util::show(v.zr[i], true);
    util::setText(v.zName[i], h.zones[i]);
    const bool heat = h.zHeat[i];
    util::setBgColor(v.zDot[i], heat ? theme::Orange : 0x3A4256);
    util::setText(v.zSt[i], heat ? "греет" : h.zOn[i] ? "ждёт" : "выкл");
    util::setTextColor(v.zSt[i], heat ? theme::Orange : theme::Dim);
    if (h.zToggle[i]) {
      util::show(v.zSw[i], true);
      setSwitch(v.zSw[i], h.zOn[i]);
    } else {
      util::show(v.zSw[i], false);
    }
  }
}

}  // namespace heating
}  // namespace ui
}  // namespace panel
