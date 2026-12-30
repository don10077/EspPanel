#include "UiShade.h"

#include <Arduino.h>
#include <Esp.h>
#include <Preferences.h>
#include <esp_log.h>
#include <math.h>
#include <stdio.h>
#include <vector>

#include "Display.h"
#include "UiIcons.h"
#include "UiMock.h"
#include "UiModel.h"
#include "UiTheme.h"
#include "UiUtil.h"

namespace panel {
namespace ui {
namespace shade {

namespace {

static const char* TAG = "shade";

// Геометрия (docs/ui-mockup-v2.html, .shade). Высота выросла на ползунок дежурной
// яркости и строки «Погасить экран», «Листание» и «Возврат на стартовый экран».
constexpr int W = 480, H = 480;
constexpr int SHADE_H = 452;      ///< высота шторки сверху вниз
constexpr int ROW_X = 16, ROW_W = 448;
constexpr int ROW1_Y = 31, ROW1_H = 64;   ///< Wi-Fi
constexpr int ROW2_Y = 103, ROW2_H = 32;  ///< яркость
constexpr int ROW2B_Y = 143, ROW2B_H = 32; ///< дежурная яркость
// Строки с кнопкой справа: шаг 48 px при кнопке 40 px — между кнопками 8 px.
// (Было: шаг 40 при кнопке 44 — соседние кнопки наезжали и сливались в одну.)
constexpr int ROW3_Y = 183, ROW3_H = 32;  ///< пригушение по таймеру
constexpr int ROW4_Y = 231;               ///< листание страниц: плавно / быстро
constexpr int ROW5_Y = 279;               ///< возврат на стартовый экран в дежурном режиме
constexpr int ROWBTN_W = 90, ROWBTN_H = 40;  ///< кнопка-значение строки (центр — по центру подписи)
constexpr int TILES_Y = 327, TILE_H = 70;
constexpr int FOOT_Y = 409;
constexpr int SLIDER_X = 48, SLIDER_W = 332, SLIDER_Y = 113;  ///< яркость
constexpr int SLIDER2_Y = 153;  ///< дежурная яркость
constexpr int SLIDER_PAD = 16;  ///< зона касания шире дорожки: дотянуть до 0 и 100 %
constexpr int PICK_X = 30, PICK_Y = 16, PICK_W = 420, PICK_H = 448;

/// Цикл таймера пригушения, с: 15 с → 30 с → 1 мин → 15 с…
const int kDimOptions[] = {15, 30, 60};

void (*g_wifiFn)() = nullptr;
void (*g_dimFn)() = nullptr;  ///< вход в дежурный режим (Ui.cpp: переход на стартовый экран)
bool g_pickerOpen = false;
bool g_dimmed = false;  ///< дежурный режим (см. tick() и isDimmed())

struct ShView {
  lv_obj_t* root = nullptr;      ///< затемнение
  lv_obj_t* shade = nullptr;     ///< панель шторки
  lv_obj_t* ssid = nullptr;      ///< строка Wi-Fi: имя сети
  lv_obj_t* wifiInfo = nullptr;  ///< строка Wi-Fi: сигнал/IP
  lv_obj_t* brightFill = nullptr;
  lv_obj_t* brightKnob = nullptr;
  lv_obj_t* brightTxt = nullptr;
  lv_obj_t* dimFill = nullptr;   ///< дежурная яркость
  lv_obj_t* dimKnob = nullptr;
  lv_obj_t* dimBrightTxt = nullptr;
  lv_obj_t* dimTxt = nullptr;    ///< значение «Погасить» (кнопка-переключатель)
  lv_obj_t* pagesTxt = nullptr;  ///< значение «Листание»: «Плавно» / «Быстро»
  lv_obj_t* startTxt = nullptr;  ///< значение «Возврат на стартовый»: «Вкл» / «Выкл»
  lv_obj_t* foot = nullptr;      ///< футер: подпись демо-режима
  lv_obj_t* picker = nullptr;    ///< список демо-сцен
};

std::vector<ShView> g_views;

// ── Сохранение настроек шторки (NVS) ──
// Раньше яркость, таймер и листание жили только в модели и сбрасывались при
// перезагрузке. Пишем при закрытии шторки и только если что-то поменялось.

constexpr const char* kPrefsNs = "ui";

/// Сохранённые значения: с ними сравниваем, чтобы не трогать flash впустую.
struct SavedShade {
  int brightness, dimBrightness, dimSec;
  bool smoothPages, returnStart;
};
SavedShade g_saved{};

SavedShade snapshot() {
  const ShadeM& s = g_model.shade;
  return SavedShade{s.brightness, s.dimBrightness, s.dimSec, s.smoothPages, s.returnStart};
}

bool sameAsSaved(const SavedShade& a) {
  return a.brightness == g_saved.brightness && a.dimBrightness == g_saved.dimBrightness &&
         a.dimSec == g_saved.dimSec && a.smoothPages == g_saved.smoothPages &&
         a.returnStart == g_saved.returnStart;
}

/// Прочитать настройки из NVS (нет записи — остаются значения модели по умолчанию).
void loadPrefs() {
  Preferences p;
  if (p.begin(kPrefsNs, true)) {  // нет пространства (первый запуск) — begin вернёт false
    ShadeM& s = g_model.shade;
    s.brightness = p.getUChar("bright", (uint8_t)s.brightness);
    s.dimBrightness = p.getUChar("dimBright", (uint8_t)s.dimBrightness);
    s.dimSec = p.getUShort("dimSec", (uint16_t)s.dimSec);
    s.smoothPages = p.getBool("smooth", s.smoothPages);
    s.returnStart = p.getBool("retStart", s.returnStart);
    p.end();
  }
  g_saved = snapshot();
}

/// Записать настройки, если они отличаются от сохранённых.
void savePrefs() {
  const SavedShade cur = snapshot();
  if (sameAsSaved(cur)) return;
  Preferences p;
  if (!p.begin(kPrefsNs, false)) return;
  p.putUChar("bright", (uint8_t)cur.brightness);
  p.putUChar("dimBright", (uint8_t)cur.dimBrightness);
  p.putUShort("dimSec", (uint16_t)cur.dimSec);
  p.putBool("smooth", cur.smoothPages);
  p.putBool("retStart", cur.returnStart);
  p.end();
  g_saved = cur;
  ESP_LOGI(TAG, "settings saved");
}

// ── Ввод шторки ──

void onDimmer(lv_event_t* e) {
  (void)e;
  if (g_pickerOpen) {
    g_pickerOpen = false;
  } else {
    model::setShadeOpen(false);
  }
  touch();
}

void onWifi(lv_event_t* e) {
  (void)e;
  if (g_wifiFn) g_wifiFn();
}

/// Ползунок яркости: тап/перетаскивание по полосе. Обновляет модель и UI локально,
/// touch() — только на отпускании (иначе каждый пиксель тача перерисовывает весь экран).
void onSlider(lv_event_t* e) {
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST || code == LV_EVENT_CANCEL) {
    touch();
    return;
  }
  if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING) return;
  lv_indev_t* indev = lv_indev_get_act();
  if (!indev) return;
  lv_point_t p;
  lv_indev_get_point(indev, &p);
  float f = (float)(p.x - SLIDER_X) / (float)SLIDER_W;
  if (f < 0) f = 0;
  if (f > 1) f = 1;
  const int pct = (int)(f * 100.0f + 0.5f);
  if (pct != g_model.shade.brightness) {
    g_model.shade.brightness = pct;
    for (ShView& v : g_views) {
      char buf[8];
      snprintf(buf, sizeof(buf), "%d%%", pct);
      util::setText(v.brightTxt, buf);
      lv_obj_set_width(v.brightFill, (lv_coord_t)(SLIDER_W * pct / 100));
      lv_obj_set_x(v.brightKnob, SLIDER_X + (lv_coord_t)(SLIDER_W * pct / 100) - 14);
    }
  }
}

/// Ползунок дежурной яркости (приглушение по таймеру).
void onDimSlider(lv_event_t* e) {
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST || code == LV_EVENT_CANCEL) {
    touch();
    return;
  }
  if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING) return;
  lv_indev_t* indev = lv_indev_get_act();
  if (!indev) return;
  lv_point_t p;
  lv_indev_get_point(indev, &p);
  float f = (float)(p.x - SLIDER_X) / (float)SLIDER_W;
  if (f < 0) f = 0;
  if (f > 1) f = 1;
  const int pct = (int)(f * 100.0f + 0.5f);
  if (pct != g_model.shade.dimBrightness) {
    g_model.shade.dimBrightness = pct;
    for (ShView& v : g_views) {
      char buf[8];
      snprintf(buf, sizeof(buf), "%d%%", pct);
      util::setText(v.dimBrightTxt, buf);
      lv_obj_set_width(v.dimFill, (lv_coord_t)(SLIDER_W * pct / 100));
      lv_obj_set_x(v.dimKnob, SLIDER_X + (lv_coord_t)(SLIDER_W * pct / 100) - 14);
    }
  }
}

/// Тап по значению «Погасить»: следующий вариант таймера (15 с → 30 с → 1 мин → 15 с…).
void onPages(lv_event_t* e) {
  (void)e;
  g_model.shade.smoothPages = !g_model.shade.smoothPages;  // ui::tick применит к страницам
  touch();
}

/// Тап по значению «Возврат на стартовый экран»: вкл ↔ выкл.
void onReturnStart(lv_event_t* e) {
  (void)e;
  g_model.shade.returnStart = !g_model.shade.returnStart;
  touch(dirty::Shade);
}

void onDimTimer(lv_event_t* e) {
  (void)e;
  const int n = (int)(sizeof(kDimOptions) / sizeof(kDimOptions[0]));
  int idx = 0;
  for (int i = 0; i < n; i++) {
    if (kDimOptions[i] == g_model.shade.dimSec) {
      idx = i;
      break;
    }
  }
  g_model.shade.dimSec = kDimOptions[(idx + 1) % n];
  touch();
}

/// Плитки: блокировка (просто закрыть), ночной режим, перезагрузка.
void onTile(lv_event_t* e) {
  switch ((int)(intptr_t)lv_event_get_user_data(e)) {
    case 0:  // Блок. 30 с — в демо просто закрываем шторку
      model::setShadeOpen(false);
      touch();
      break;
    case 1:  // Ночной: минимальная яркость
      g_model.shade.brightness = 10;
      touch();
      break;
    default:  // Перезагрузка
      esp_restart();
      break;
  }
}

/// Тап по строке сцены: применить и закрыть селектор.
void onScene(lv_event_t* e) {
  g_pickerOpen = false;
  mock::setScene((int)(intptr_t)lv_event_get_user_data(e));
}

/// Долгий тап по футеру — список демо-сцен.
void onFoot(lv_event_t* e) {
  if (lv_event_get_code(e) != LV_EVENT_LONG_PRESSED) return;
  g_pickerOpen = true;
  model::setShadeOpen(false);  // шторка убирается, селектор остаётся
  touch();
}

// ── Сборка ──

/**
 * Зона касания ползунка: невидимая полоса во всю строку (высота 40) поверх дорожки и ручки.
 * Раньше события ловила только дорожка 12 px, а ручка (обычный lv_obj, кликабельный
 * по умолчанию) забирала касание себе — потянуть за ручку было нельзя совсем.
 */
lv_obj_t* mkSliderHit(lv_obj_t* parent, int trackY, lv_event_cb_t cb) {
  // 40 px: строки ползунков идут через 40 px, зоны соседей не перекрываются
  lv_obj_t* hit = util::box(parent, SLIDER_W + 2 * SLIDER_PAD, 40, SLIDER_X - SLIDER_PAD,
                            trackY + 6 - 20);
  lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(hit, cb, LV_EVENT_PRESSED, nullptr);
  lv_obj_add_event_cb(hit, cb, LV_EVENT_PRESSING, nullptr);
  lv_obj_add_event_cb(hit, cb, LV_EVENT_RELEASED, nullptr);
  lv_obj_add_event_cb(hit, cb, LV_EVENT_PRESS_LOST, nullptr);
  return hit;
}

lv_obj_t* mkTile(lv_obj_t* parent, uint32_t code, uint32_t icon, const char* txt) {
  lv_obj_t* b = lv_btn_create(parent);
  lv_obj_set_style_radius(b, 14, 0);
  lv_obj_set_style_bg_color(b, lv_color_hex(theme::Card), 0);
  lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(b, 4, 0);
  lv_obj_add_event_cb(b, onTile, LV_EVENT_CLICKED,
                      reinterpret_cast<void*>(static_cast<intptr_t>(code)));
  lv_obj_t* ic = icons::create(b, icon, FONT_ICO);
  lv_obj_set_style_text_color(ic, lv_color_hex(theme::Ink), 0);
  util::label(b, FONT_S, theme::Muted, txt);
  return b;
}

ShView* build(lv_obj_t* parent) {
  if (g_views.empty()) g_views.reserve(2);
  g_views.push_back(ShView());
  ShView& v = g_views.back();

  // Затемнение: тап закрывает шторку или селектор
  v.root = util::box(parent, W, H, 0, 0);
  lv_obj_set_style_bg_color(v.root, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(v.root, LV_OPA_50, 0);
  lv_obj_add_flag(v.root, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(v.root, onDimmer, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_flag(v.root, LV_OBJ_FLAG_HIDDEN);

  // Панель шторки (скругление 22 по всей окружности: верхние углы у края экрана
  // не заметны, в LVGL 8.3 нет отдельного радиуса только для низа)
  v.shade = util::box(v.root, W, SHADE_H, 0, 0);
  lv_obj_set_style_bg_color(v.shade, lv_color_hex(theme::Shade), 0);
  lv_obj_set_style_bg_opa(v.shade, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(v.shade, 22, 0);
  lv_obj_add_flag(v.shade, LV_OBJ_FLAG_HIDDEN);

  lv_obj_t* grab = util::box(v.shade, 44, 5, (W - 44) / 2, 14);
  lv_obj_set_style_bg_color(grab, lv_color_hex(0x3A4256), 0);
  lv_obj_set_style_bg_opa(grab, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(grab, 3, 0);

  // Строка Wi-Fi
  lv_obj_t* r1 = util::box(v.shade, ROW_W, ROW1_H, ROW_X, ROW1_Y);
  lv_obj_set_style_bg_color(r1, lv_color_hex(theme::Card), 0);
  lv_obj_set_style_bg_opa(r1, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(r1, 14, 0);
  lv_obj_t* wi = icons::create(r1, icons::Wifi, FONT_ICO);
  lv_obj_set_style_text_color(wi, lv_color_hex(theme::Green), 0);
  lv_obj_align(wi, LV_ALIGN_LEFT_MID, 12, 0);
  v.ssid = util::label(r1, FONT_S, theme::Ink, "");
  lv_obj_set_pos(v.ssid, 44, 12);
  v.wifiInfo = util::label(r1, FONT_S, theme::Muted, "");
  lv_obj_set_pos(v.wifiInfo, 44, 32);
  lv_obj_t* wbtn = lv_btn_create(r1);
  lv_obj_set_size(wbtn, 90, 44);
  lv_obj_set_pos(wbtn, ROW_W - 12 - 90, 10);
  lv_obj_set_style_radius(wbtn, 11, 0);
  lv_obj_set_style_bg_color(wbtn, lv_color_hex(theme::Card2), 0);
  {
    lv_obj_t* t = util::label(wbtn, FONT_S, theme::Ink, "Сменить");
    lv_obj_center(t);
  }
  lv_obj_add_event_cb(wbtn, onWifi, LV_EVENT_CLICKED, nullptr);
  // Тексты ssid/wifiInfo фиксируются из модели в sync()

  // Строка яркости: иконка + ползунок + процент
  lv_obj_t* si = icons::create(v.shade, icons::Sun, FONT_ICO);
  lv_obj_set_style_text_color(si, lv_color_hex(theme::Muted), 0);
  lv_obj_set_pos(si, ROW_X + 12, ROW2_Y + 4);

  lv_obj_t* track = util::box(v.shade, SLIDER_W, 12, SLIDER_X, SLIDER_Y);
  lv_obj_set_style_bg_color(track, lv_color_hex(theme::Track), 0);
  lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(track, 6, 0);
  lv_obj_clear_flag(track, LV_OBJ_FLAG_CLICKABLE);  // касания ловит mkSliderHit
  v.brightFill = util::box(track, 0, 12, 0, 0);
  lv_obj_set_style_bg_color(v.brightFill, lv_color_hex(theme::Accent), 0);
  lv_obj_set_style_bg_opa(v.brightFill, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(v.brightFill, 6, 0);
  v.brightKnob = util::box(v.shade, 28, 28, 0, SLIDER_Y + 6 - 14);
  lv_obj_set_style_bg_color(v.brightKnob, lv_color_white(), 0);
  lv_obj_set_style_bg_opa(v.brightKnob, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(v.brightKnob, LV_RADIUS_CIRCLE, 0);
  lv_obj_clear_flag(v.brightKnob, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(v.brightFill, LV_OBJ_FLAG_CLICKABLE);
  mkSliderHit(v.shade, SLIDER_Y, onSlider);
  v.brightTxt = util::label(v.shade, FONT_S, theme::Muted, "0%");
  lv_obj_set_width(v.brightTxt, 44);
  lv_obj_set_style_text_align(v.brightTxt, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_pos(v.brightTxt, ROW_X + ROW_W - 12 - 44, ROW2_Y + 8);

  // Строка дежурной яркости: иконка + ползунок + процент
  lv_obj_t* si2 = icons::create(v.shade, icons::Moon, FONT_ICO);
  lv_obj_set_style_text_color(si2, lv_color_hex(theme::Muted), 0);
  lv_obj_set_pos(si2, ROW_X + 12, ROW2B_Y + 4);

  lv_obj_t* track2 = util::box(v.shade, SLIDER_W, 12, SLIDER_X, SLIDER2_Y);
  lv_obj_set_style_bg_color(track2, lv_color_hex(theme::Track), 0);
  lv_obj_set_style_bg_opa(track2, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(track2, 6, 0);
  lv_obj_clear_flag(track2, LV_OBJ_FLAG_CLICKABLE);
  v.dimFill = util::box(track2, 0, 12, 0, 0);
  lv_obj_set_style_bg_color(v.dimFill, lv_color_hex(theme::Accent), 0);
  lv_obj_set_style_bg_opa(v.dimFill, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(v.dimFill, 6, 0);
  v.dimKnob = util::box(v.shade, 28, 28, 0, SLIDER2_Y + 6 - 14);
  lv_obj_set_style_bg_color(v.dimKnob, lv_color_white(), 0);
  lv_obj_set_style_bg_opa(v.dimKnob, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(v.dimKnob, LV_RADIUS_CIRCLE, 0);
  lv_obj_clear_flag(v.dimKnob, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(v.dimFill, LV_OBJ_FLAG_CLICKABLE);
  mkSliderHit(v.shade, SLIDER2_Y, onDimSlider);
  v.dimBrightTxt = util::label(v.shade, FONT_S, theme::Muted, "0%");
  lv_obj_set_width(v.dimBrightTxt, 44);
  lv_obj_set_style_text_align(v.dimBrightTxt, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_pos(v.dimBrightTxt, ROW_X + ROW_W - 12 - 44, ROW2B_Y + 8);

  // Строка «Погасить экран»: иконка + подпись + значение-кнопка (цикл таймера)
  lv_obj_t* di = icons::create(v.shade, icons::Moon, FONT_ICO);
  lv_obj_set_style_text_color(di, lv_color_hex(theme::Muted), 0);
  lv_obj_set_pos(di, ROW_X + 12, ROW3_Y + 4);
  util::label(v.shade, FONT_S, theme::Ink, "Погасить экран");
  lv_obj_set_pos(lv_obj_get_child(v.shade, -1), ROW_X + 44, ROW3_Y + 8);

  lv_obj_t* dbtn = lv_btn_create(v.shade);
  lv_obj_set_size(dbtn, ROWBTN_W, ROWBTN_H);
  lv_obj_set_pos(dbtn, ROW_X + ROW_W - 12 - ROWBTN_W, ROW3_Y - 4);
  lv_obj_set_style_radius(dbtn, 11, 0);
  lv_obj_set_style_bg_color(dbtn, lv_color_hex(theme::Card2), 0);
  lv_obj_add_event_cb(dbtn, onDimTimer, LV_EVENT_CLICKED, nullptr);
  v.dimTxt = util::label(dbtn, FONT_S, theme::Ink, "Выкл");
  lv_obj_center(v.dimTxt);

  // Строка «Листание»: плавно (страница едет за пальцем, ≈12–15 кадров) или быстро
  // (сразу по свайпу, без анимации). Тап по значению — переключить.
  lv_obj_t* pi = icons::area(v.shade, 24, theme::Muted);  // значок i-area, как в макете
  lv_obj_set_pos(pi, ROW_X + 12, ROW4_Y + 4);
  util::label(v.shade, FONT_S, theme::Ink, "Листание страниц");
  lv_obj_set_pos(lv_obj_get_child(v.shade, -1), ROW_X + 44, ROW4_Y + 8);

  lv_obj_t* pbtn = lv_btn_create(v.shade);
  lv_obj_set_size(pbtn, ROWBTN_W, ROWBTN_H);
  lv_obj_set_pos(pbtn, ROW_X + ROW_W - 12 - ROWBTN_W, ROW4_Y - 4);
  lv_obj_set_style_radius(pbtn, 11, 0);
  lv_obj_set_style_bg_color(pbtn, lv_color_hex(theme::Card2), 0);
  lv_obj_add_event_cb(pbtn, onPages, LV_EVENT_CLICKED, nullptr);
  v.pagesTxt = util::label(pbtn, FONT_S, theme::Ink, "Плавно");
  lv_obj_center(v.pagesTxt);

  // Строка «Возврат на стартовый экран»: при входе в дежурный режим панель закрывает
  // окна и переходит на стартовый экран (после пробуждения — он). Выкл — остаётся где была.
  lv_obj_t* hi = icons::create(v.shade, icons::Home, FONT_ICO);
  lv_obj_set_style_text_color(hi, lv_color_hex(theme::Muted), 0);
  lv_obj_set_pos(hi, ROW_X + 12, ROW5_Y + 4);
  util::label(v.shade, FONT_S, theme::Ink, "Возврат на стартовый экран");
  lv_obj_set_pos(lv_obj_get_child(v.shade, -1), ROW_X + 44, ROW5_Y + 8);

  lv_obj_t* rbtn = lv_btn_create(v.shade);
  lv_obj_set_size(rbtn, ROWBTN_W, ROWBTN_H);
  lv_obj_set_pos(rbtn, ROW_X + ROW_W - 12 - ROWBTN_W, ROW5_Y - 4);
  lv_obj_set_style_radius(rbtn, 11, 0);
  lv_obj_set_style_bg_color(rbtn, lv_color_hex(theme::Card2), 0);
  lv_obj_add_event_cb(rbtn, onReturnStart, LV_EVENT_CLICKED, nullptr);
  v.startTxt = util::label(rbtn, FONT_S, theme::Ink, "Вкл");
  lv_obj_center(v.startTxt);

  // Три плитки действий
  static const int kW[3] = {143, 143, 142};
  int x = ROW_X;
  lv_obj_t* tiles[3];
  tiles[0] = mkTile(v.shade, 0, icons::Lock, "Блок. 30 с");
  tiles[1] = mkTile(v.shade, 1, icons::Moon, "Ночной");
  tiles[2] = mkTile(v.shade, 2, icons::Power, "Перезагрузка");
  for (int i = 0; i < 3; i++) {
    lv_obj_set_size(tiles[i], kW[i], TILE_H);
    lv_obj_set_pos(tiles[i], x, TILES_Y);
    x += kW[i] + 10;
  }

  // Футер: долгий тап открывает список демо-сцен
  v.foot = util::box(v.shade, W, 20, 0, FOOT_Y);
  lv_obj_add_flag(v.foot, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(v.foot, onFoot, LV_EVENT_LONG_PRESSED, nullptr);
  lv_obj_t* ft = util::label(v.foot, FONT_S, theme::Dim, "");
  lv_obj_set_width(ft, W);
  lv_obj_set_style_text_align(ft, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(ft, 0, 2);

  // Селектор демо-сцен (поверх всего)
  v.picker = lv_obj_create(v.root);
  lv_obj_set_size(v.picker, PICK_W, PICK_H);
  lv_obj_set_pos(v.picker, PICK_X, PICK_Y);
  lv_obj_set_style_bg_color(v.picker, lv_color_hex(theme::Card), 0);
  lv_obj_set_style_bg_opa(v.picker, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(v.picker, 16, 0);
  lv_obj_set_style_pad_all(v.picker, 8, 0);
  lv_obj_set_style_pad_row(v.picker, 2, 0);
  lv_obj_set_flex_flow(v.picker, LV_FLEX_FLOW_COLUMN);
  lv_obj_add_flag(v.picker, LV_OBJ_FLAG_HIDDEN);

  lv_obj_t* title = util::label(v.picker, FONT_M, theme::Ink, "Демо-сцены");
  lv_obj_set_style_pad_left(title, 8, 0);
  lv_obj_set_style_pad_top(title, 4, 0);
  lv_obj_set_style_pad_bottom(title, 6, 0);

  for (int i = 0; i < mock::sceneCount(); i++) {
    lv_obj_t* it = lv_btn_create(v.picker);
    lv_obj_set_size(it, PICK_W - 16, 34);
    lv_obj_set_style_radius(it, 10, 0);
    lv_obj_set_style_bg_opa(it, LV_OPA_TRANSP, 0);
    lv_obj_set_flex_flow(it, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(it, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_left(it, 10, 0);
    lv_obj_add_event_cb(it, onScene, LV_EVENT_CLICKED,
                        reinterpret_cast<void*>(static_cast<intptr_t>(i)));
    util::label(it, FONT_S, theme::Muted, mock::sceneName(i));
  }
  return &v;
}

/// Текст значения таймера пригушения: «15 с» / «30 с» / «1 мин» («Выкл» — для 0).
void dimText(int sec, char* buf, size_t n) {
  if (sec <= 0) {
    snprintf(buf, n, "Выкл");
  } else if (sec % 60 == 0) {
    snprintf(buf, n, "%d мин", sec / 60);
  } else {
    snprintf(buf, n, "%d с", sec);
  }
}

void syncOne(ShView& v) {
  const Model& m = g_model;

  // ssid/wifiInfo в строке Wi-Fi
  util::setText(v.ssid, m.shade.ssid);
  util::setText(v.wifiInfo, m.shade.wifiInfo);
  // Футер
  util::setText(lv_obj_get_child(v.foot, 0), m.shade.footer);

  // Яркость
  const int b = m.shade.brightness;
  char buf[8];
  snprintf(buf, sizeof(buf), "%d%%", b);
  util::setText(v.brightTxt, buf);
  const lv_coord_t fill = (lv_coord_t)(SLIDER_W * b / 100);
  lv_obj_set_width(v.brightFill, fill);
  lv_obj_set_x(v.brightKnob, SLIDER_X + fill - 14);

  // Дежурная яркость
  const int db = m.shade.dimBrightness;
  snprintf(buf, sizeof(buf), "%d%%", db);
  util::setText(v.dimBrightTxt, buf);
  const lv_coord_t fill2 = (lv_coord_t)(SLIDER_W * db / 100);
  lv_obj_set_width(v.dimFill, fill2);
  lv_obj_set_x(v.dimKnob, SLIDER_X + fill2 - 14);

  // Таймер пригушения
  char dbuf[12];
  dimText(m.shade.dimSec, dbuf, sizeof(dbuf));
  util::setText(v.dimTxt, dbuf);
  util::setText(v.pagesTxt, m.shade.smoothPages ? "Плавно" : "Быстро");
  util::setText(v.startTxt, m.shade.returnStart ? "Вкл" : "Выкл");

  // Видимость
  util::show(v.root, m.shade.open || g_pickerOpen);
  util::show(v.shade, m.shade.open);
  // Селектор поверх: его затемнение — общий dimmer, панель отдельно
  util::show(v.picker, g_pickerOpen);
}

/// Яркость подсветки из модели: базовая либо дежурная (dimBrightness).
uint8_t levelFor(bool dimmed) {
  const int pct = dimmed ? g_model.shade.dimBrightness : g_model.shade.brightness;
  return (uint8_t)((255 * pct) / 100);
}

}  // namespace

void setWifiHandler(void (*fn)()) { g_wifiFn = fn; }

void setDimHandler(void (*fn)()) { g_dimFn = fn; }

void create(lv_obj_t* parent) {
  build(parent);
  // Сохранённые настройки — один раз, при создании первой шторки
  static bool loaded = false;
  if (!loaded) {
    loaded = true;
    loadPrefs();
    touch();  // яркость, листание и подписи шторки — из прочитанных значений
  }
}

void sync() {
  for (ShView& v : g_views) syncOne(v);
}

/// Плавность подсветки: время перехода на полный диапазон 0 ↔ 100 %.
constexpr float FADE_DOWN_MS = 1500.0f;  ///< уход в дежурную яркость — медленно, не дёргает глаз
constexpr float FADE_UP_MS = 250.0f;     ///< пробуждение от касания — быстро, но без вспышки

void tick() {
  if (g_views.empty()) return;
  // Таймер бездействия LVGL сбрасывается при каждом касании (все экраны).
  const uint32_t idleMs = lv_disp_get_inactive_time(nullptr);
  const uint32_t timeoutMs = (uint32_t)g_model.shade.dimSec * 1000U;
  // Дежурный режим — на любой странице, в том числе при открытой шторке
  // (раньше открытая шторка не давала экрану погаснуть вовсе).
  const bool dimmed = (timeoutMs > 0) && (idleMs >= timeoutMs);
  const float target = (float)levelFor(dimmed);

  // Дежурный режим — время отдать ядро 1 остальным: uiTask понижается до
  // приоритета loop() (веб/MQTT ждали его пауз по 2…30 мс), при пробуждении
  // возвращается на боевой. Вызывается из самой ui-задачи — хэндл не нужен.
  // Приоритеты обязаны совпадать с xTaskCreatePinnedToCore в main.cpp.
  constexpr UBaseType_t kActivePrio = 2;
  constexpr UBaseType_t kDimPrio = 1;
  if (dimmed != g_dimmed) {
    g_dimmed = dimmed;
    if (dimmed) {
      // Шторку и список демо-сцен закрываем: после пробуждения — обычный экран
      if (g_model.shade.open || g_pickerOpen) {
        g_pickerOpen = false;
        model::setShadeOpen(false);
      }
      if (g_dimFn) g_dimFn();  // стартовый экран — если включён returnStart
    }
    vTaskPrioritySet(nullptr, dimmed ? kDimPrio : kActivePrio);
    touch(dirty::Vac);  // пульс статуса пылесоса в дежурном режиме останавливается
    ESP_LOGI(TAG, "%s: ui priority %u", dimmed ? "dim" : "wake",
             (unsigned)(dimmed ? kDimPrio : kActivePrio));
  }

  // Шторку закрыли (рукой или дежурным режимом) — сохранить изменённые настройки
  static bool wasOpen = false;
  if (wasOpen && !g_model.shade.open) savePrefs();
  wasOpen = g_model.shade.open;

  // Текущий уровень плавно догоняет целевой; шаг считается от реального времени,
  // поэтому скорость не зависит от того, как часто вызывается tick().
  static float cur = -1.0f;
  static uint32_t lastMs = 0;
  static int lastOut = -1;
  const uint32_t now = millis();
  if (cur < 0.0f || g_model.shade.open) {
    cur = target;  // первый вызов и ползунок в шторке — сразу, без задержки
  } else if (cur != target) {
    const float fullMs = (target < cur) ? FADE_DOWN_MS : FADE_UP_MS;
    const float step = 255.0f * (float)(now - lastMs) / fullMs;
    if (fabsf(target - cur) <= step) cur = target;
    else cur += (target > cur) ? step : -step;
  }
  lastMs = now;

  const int out = (int)lroundf(cur);
  if (out != lastOut) {
    lastOut = out;
    display::setBacklight((uint8_t)out);
  }
}

bool isDimmed() { return g_dimmed; }

}  // namespace shade
}  // namespace ui
}  // namespace panel
