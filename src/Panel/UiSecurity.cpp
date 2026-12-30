#include "UiSecurity.h"

#include <Arduino.h>
#include <stdio.h>
#include <string.h>
#include <vector>

#include "UiBinding.h"
#include "UiIcons.h"
#include "UiModel.h"
#include "UiTheme.h"
#include "UiUtil.h"

namespace panel {
namespace ui {
namespace security {

namespace {

// Геометрия (docs/ui-mockup-v2.html, .sf/.cx): контент под шапкой 56 px
constexpr int W = 480;
constexpr int H = 480;
constexpr int HDR_H = 56;
constexpr int SF_X = 14, SF_W = 452;  ///< padding:0 14px
constexpr int CX1_Y = 56, CX1_H = 214;  ///< карточка «ВОДА»
constexpr int CX2_Y = 280, CX2_H = 111; ///< карточка «ВОЗДУХ»
constexpr int HINT_Y = 401;             ///< подсказка / кнопка удержания
constexpr int HOLD_H = 56;
constexpr int CARD_PAD = 12;
constexpr uint32_t HoldTxt = 0xDCE6FF;  ///< мелкий текст на кнопке удержания
constexpr uint32_t HoldMs = 2000;       ///< удержание «Открыть воду», мс

struct SView {
  lv_obj_t* root = nullptr;
  lv_obj_t* resetBtn = nullptr;
  lv_obj_t* valve[2] = {nullptr, nullptr};
  lv_obj_t* valveSt[2] = {nullptr, nullptr};
  lv_obj_t* valveNm[2] = {nullptr, nullptr};
  lv_obj_t* valveBtn[2] = {nullptr, nullptr};     ///< «Открыть» / «Закрыть»
  lv_obj_t* valveBtnTxt[2] = {nullptr, nullptr};
  lv_obj_t* zoneSw[6] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};  ///< защита вкл/выкл
  lv_obj_t* zones[6] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
  lv_obj_t* zoneDot[6] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
  lv_obj_t* zoneTxt[6] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
  lv_obj_t* zoneOff[6] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
  lv_obj_t* airVal[2] = {nullptr, nullptr};
  lv_obj_t* airUnit[2] = {nullptr, nullptr};
  bool airLaid = false;  ///< подписи «ppm»/«%» уже выставлены по ширине чисел
  lv_obj_t* hint = nullptr;
  lv_obj_t* holdBtn = nullptr;
  lv_obj_t* holdFill = nullptr;
};

std::vector<SView> g_views;
lv_timer_t* g_holdTick = nullptr;
uint32_t g_holdStart = 0;
bool g_holdActive = false;

// ── Кнопка удержания «Открыть воду» ──

void setFill(SView& v, float p) {
  if (p < 0) p = 0;
  if (p > 1) p = 1;
  lv_obj_set_width(v.holdFill, (lv_coord_t)(SF_W * p));
}

void holdStop(SView& v, bool fire) {
  if (g_holdTick) {
    lv_timer_del(g_holdTick);
    g_holdTick = nullptr;
  }
  g_holdActive = false;
  if (fire) binding::onSecOpenWater();  // сброс тревоги + открыть краны
  else setFill(v, g_model.sec.holdProgress);
}

void holdTickCb(lv_timer_t* t) {
  SView* v = static_cast<SView*>(t->user_data);
  const float p = (float)(millis() - g_holdStart) / (float)HoldMs;
  setFill(*v, p);
  if (p >= 1.0f) holdStop(*v, true);
}

void onHold(lv_event_t* e) {
  SView* v = static_cast<SView*>(lv_event_get_user_data(e));
  switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
      if (g_holdActive) return;
      g_holdActive = true;
      g_holdStart = millis();
      if (g_holdTick) lv_timer_del(g_holdTick);
      g_holdTick = lv_timer_create(holdTickCb, 40, v);
      break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_CANCEL:
      if (g_holdActive) holdStop(*v, false);
      break;
    default:
      break;
  }
}

// ── Прочие события ──

void onReset(lv_event_t* e) {
  (void)e;
  binding::onSecReset();
}

void onZone(lv_event_t* e) {
  binding::onSecZone((int)(intptr_t)lv_event_get_user_data(e));
}

void onValve(lv_event_t* e) {
  binding::onSecValve((int)(intptr_t)lv_event_get_user_data(e));
}

// ── Сборка ──

/// Заголовок секции в карточке (13 px, разрядка — как letter-spacing в макете).
lv_obj_t* mkSection(lv_obj_t* card, const char* title) {
  lv_obj_t* l = util::label(card, FONT_S, theme::Dim, title);
  lv_obj_set_pos(l, CARD_PAD, CARD_PAD);
  return l;
}

SView* build(lv_obj_t* parent) {
  if (g_views.empty()) g_views.reserve(2);
  g_views.push_back(SView());
  SView& v = g_views.back();

  v.root = util::box(parent, W, H, 0, 0);
  // Непрозрачный фон: окно лежит поверх главного экрана, и без фона сквозь
  // промежутки между карточками были видны дуга, режимы и нижняя панель
  lv_obj_set_style_bg_color(v.root, lv_color_hex(theme::Bg), 0);
  lv_obj_set_style_bg_opa(v.root, LV_OPA_COVER, 0);
  lv_obj_add_flag(v.root, LV_OBJ_FLAG_CLICKABLE);  // тапы не проходят на экран под окном
  lv_obj_add_flag(v.root, LV_OBJ_FLAG_HIDDEN);

  // ── Карточка «ВОДА» ──
  lv_obj_t* cx1 = util::box(v.root, SF_W, CX1_H, SF_X, CX1_Y);
  lv_obj_set_style_bg_color(cx1, lv_color_hex(theme::Card), 0);
  lv_obj_set_style_bg_opa(cx1, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(cx1, 16, 0);
  mkSection(cx1, "ВОДА");

  v.resetBtn = lv_btn_create(cx1);
  lv_obj_set_size(v.resetBtn, 130, 36);
  lv_obj_set_pos(v.resetBtn, SF_W - CARD_PAD - 130, 3);
  lv_obj_set_style_radius(v.resetBtn, 10, 0);
  lv_obj_set_style_bg_color(v.resetBtn, lv_color_hex(theme::Card2), 0);
  {
    lv_obj_t* t = util::label(v.resetBtn, FONT_S, theme::Ink, "Сброс тревоги");
    lv_obj_center(t);
  }
  lv_obj_add_event_cb(v.resetBtn, onReset, LV_EVENT_CLICKED, nullptr);

  // Два крана: иконка + имя + состояние справа
  const int valveW = (SF_W - 2 * CARD_PAD - 8) / 2;
  static const char* const kValve[2] = {"Ввод", "Бак"};
  for (int i = 0; i < 2; i++) {
    lv_obj_t* box = util::box(cx1, valveW, 52, CARD_PAD + i * (valveW + 8), 56);
    lv_obj_set_style_bg_color(box, lv_color_hex(theme::Card2), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, 12, 0);
    lv_obj_t* ic = icons::create(box, icons::Drop, FONT_ICO);
    lv_obj_set_style_text_color(ic, lv_color_hex(theme::Muted), 0);
    lv_obj_align(ic, LV_ALIGN_LEFT_MID, 12, 0);
    // Имя и состояние — в две строки слева, кнопка действия — справа
    lv_obj_t* nm = util::label(box, FONT_S, theme::Ink, kValve[i]);
    lv_obj_set_pos(nm, 40, 7);
    lv_obj_t* st = util::label(box, FONT_S, theme::Green, "");
    lv_obj_set_pos(st, 40, 27);
    lv_obj_t* vb = lv_btn_create(box);
    lv_obj_set_size(vb, 92, 38);
    lv_obj_align(vb, LV_ALIGN_RIGHT_MID, -7, 0);
    lv_obj_set_style_radius(vb, 10, 0);
    lv_obj_set_style_shadow_width(vb, 0, 0);
    lv_obj_add_event_cb(vb, onValve, LV_EVENT_CLICKED,
                        reinterpret_cast<void*>(static_cast<intptr_t>(i)));
    lv_obj_t* vbt = util::label(vb, FONT_S, theme::Ink, "");
    lv_obj_center(vbt);
    v.valveBtn[i] = vb;
    v.valveBtnTxt[i] = vbt;
    v.valve[i] = box;
    v.valveSt[i] = st;
    v.valveNm[i] = nm;
  }

  // Сетка зон защиты 3×2
  const int zoneW = (SF_W - 2 * CARD_PAD - 2 * 6) / 3;
  for (int i = 0; i < 6; i++) {
    lv_obj_t* box = util::box(cx1, zoneW, 40, CARD_PAD + (i % 3) * (zoneW + 6),
                              116 + (i / 3) * 46);
    lv_obj_set_style_bg_color(box, lv_color_hex(theme::Shade), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, 10, 0);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box, onZone, LV_EVENT_CLICKED,
                        reinterpret_cast<void*>(static_cast<intptr_t>(i)));
    lv_obj_t* dot = util::box(box, 9, 9, 10, 16);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);  // util::box прозрачный — без этого точки не было видно
    lv_obj_t* nm = util::label(box, FONT_S, theme::Muted, "");
    lv_obj_set_pos(nm, 26, 12);
    lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
    lv_obj_set_width(nm, zoneW - 26 - 48);
    lv_obj_set_height(nm, lv_font_get_line_height(FONT_S));  // одна строка: иначе перенос вместо «…»
    lv_obj_t* off = util::label(box, FONT_S, theme::Dim, "выкл");
    lv_obj_align(off, LV_ALIGN_RIGHT_MID, -10, 0);
    lv_obj_add_flag(off, LV_OBJ_FLAG_HIDDEN);
    // Переключатель защиты зоны: только показывает состояние, нажатие ловит вся плитка
    lv_obj_t* sw = lv_switch_create(box);
    lv_obj_set_size(sw, 36, 20);
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, -8, 0);
    lv_obj_clear_flag(sw, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(sw, lv_color_hex(theme::Track), LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw, lv_color_hex(theme::Green), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, lv_color_hex(theme::Ink), LV_PART_KNOB);
    lv_obj_set_style_pad_all(sw, -2, LV_PART_KNOB);
    lv_obj_add_flag(sw, LV_OBJ_FLAG_HIDDEN);
    v.zoneSw[i] = sw;
    v.zones[i] = box;
    v.zoneDot[i] = dot;
    v.zoneTxt[i] = nm;
    v.zoneOff[i] = off;
  }

  // ── Карточка «ВОЗДУХ» ──
  lv_obj_t* cx2 = util::box(v.root, SF_W, CX2_H, SF_X, CX2_Y);
  lv_obj_set_style_bg_color(cx2, lv_color_hex(theme::Card), 0);
  lv_obj_set_style_bg_opa(cx2, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(cx2, 16, 0);
  mkSection(cx2, "ВОЗДУХ");

  const int tileW = (SF_W - 2 * CARD_PAD - 8) / 2;
  static const char* const kAir[2] = {"Угарный газ (CO)", "Метан (CH4)"};
  for (int i = 0; i < 2; i++) {
    lv_obj_t* box = util::box(cx2, tileW, 62, CARD_PAD + i * (tileW + 8), 37);
    lv_obj_set_style_bg_color(box, lv_color_hex(theme::Shade), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, 12, 0);
    lv_obj_t* nm = util::label(box, FONT_S, theme::Dim, kAir[i]);
    lv_obj_set_pos(nm, 14, 12);
    v.airVal[i] = util::label(box, FONT_M, theme::Green, "");
    lv_obj_set_pos(v.airVal[i], 14, 32);
    v.airUnit[i] = util::label(box, FONT_S, theme::Muted, "");
    lv_obj_set_pos(v.airUnit[i], 14, 36);
  }

  // ── Подсказка либо кнопка удержания ──
  v.hint = util::label(v.root, FONT_S, theme::Dim,
                       "Тап по зоне — защита вкл/выкл; краны — кнопкой на плитке");
  lv_obj_set_width(v.hint, W);
  lv_obj_set_style_text_align(v.hint, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(v.hint, 0, HINT_Y);
  lv_obj_add_flag(v.hint, LV_OBJ_FLAG_HIDDEN);

  v.holdBtn = util::box(v.root, SF_W, HOLD_H, SF_X, HINT_Y);
  lv_obj_set_style_bg_color(v.holdBtn, lv_color_hex(theme::Card2), 0);
  lv_obj_set_style_bg_opa(v.holdBtn, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(v.holdBtn, 14, 0);
  lv_obj_add_flag(v.holdBtn, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(v.holdBtn, LV_OBJ_FLAG_HIDDEN);
  v.holdFill = util::box(v.holdBtn, 0, HOLD_H, 0, 0);
  lv_obj_set_style_bg_color(v.holdFill, lv_color_hex(theme::Accent), 0);
  lv_obj_set_style_bg_opa(v.holdFill, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(v.holdFill, 14, 0);
  lv_obj_t* ht = util::label(v.holdBtn, FONT_S, theme::Ink, "Открыть воду");
  lv_obj_set_width(ht, SF_W);
  lv_obj_set_style_text_align(ht, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(ht, 0, 10);
  lv_obj_t* hs = util::label(v.holdBtn, FONT_S, HoldTxt, "удерживайте 2 с");
  lv_obj_set_width(hs, SF_W);
  lv_obj_set_style_text_align(hs, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(hs, 0, 28);
  lv_obj_add_event_cb(v.holdBtn, onHold, LV_EVENT_PRESSED, &v);
  lv_obj_add_event_cb(v.holdBtn, onHold, LV_EVENT_RELEASED, &v);
  lv_obj_add_event_cb(v.holdBtn, onHold, LV_EVENT_CANCEL, &v);
  return &v;
}

void syncOne(SView& v) {
  const Model& m = g_model;
  const SecurityM& s = m.sec;
  char buf[24];

  // Видимость окна
  const bool show = (m.overlay == Overlay::Security);
  util::show(v.root, show);
  if (!show) return;

  // Всё ниже — через проверяющие помощники (util::show/setBgColor/…): sync приходит
  // на каждое изменение модели, и без проверок окно перерисовывалось целиком.

  // Краны: имя из конфига, состояние из HA; крана нет — плитка скрыта
  for (int i = 0; i < 2; i++) {
    util::show(v.valve[i], s.valves[i] != nullptr);
    if (!s.valves[i]) continue;
    util::setText(v.valveNm[i], s.valves[i]);
    const char* st = s.valveNa[i] ? "нет связи" : (s.valveClosed[i] ? "закрыт" : "открыт");
    const uint32_t col = s.valveNa[i] ? theme::Dim : (s.valveClosed[i] ? theme::Orange : theme::Green);
    util::setText(v.valveSt[i], st);
    util::setTextColor(v.valveSt[i], col);
    // Кнопка: открыт — «Закрыть»; закрыт — «Открыть» (во время протечки неактивна:
    // открыть воду можно только удержанием внизу окна)
    util::show(v.valveBtn[i], !s.valveNa[i]);
    if (!s.valveNa[i]) {
      const bool closed = s.valveClosed[i];
      util::setText(v.valveBtnTxt[i], closed ? "Открыть" : "Закрыть");
      util::setBgColor(v.valveBtn[i], closed ? theme::Accent : theme::Card);
      util::setTextColor(v.valveBtnTxt[i], closed ? theme::Ink : theme::Orange);
      util::setOpa(v.valveBtn[i], (closed && s.leak) ? LV_OPA_40 : LV_OPA_COVER);
    }
  }

  // Зоны защиты: тап включает/выключает, красная — тревога; зоны нет — ячейка скрыта
  for (int i = 0; i < 6; i++) {
    util::show(v.zones[i], s.zones[i] != nullptr);
    if (!s.zones[i]) continue;
    util::setText(v.zoneTxt[i], s.zones[i]);
    uint32_t dot = theme::Green, bg = theme::Shade, fg = theme::Muted;
    bool off = false;
    switch (s.zoneSt[i]) {
      case ZoneSt::Ok: break;
      case ZoneSt::Off:
        dot = theme::Dim;
        off = true;
        break;
      case ZoneSt::Bad:
        dot = theme::Red;
        bg = theme::BadBg;
        fg = theme::Ink;
        break;
    }
    util::setBgColor(v.zones[i], bg);
    util::setBgOpa(v.zones[i], LV_OPA_COVER);
    util::setTextColor(v.zoneTxt[i], fg);
    util::setBgColor(v.zoneDot[i], dot);
    // Длинное имя («Стиральная машина») обрезается многоточием по месту, которое
    // осталось после переключателя или «выкл» — раньше оно налезало на соседнюю ячейку
    // (lv_obj_set_width сам ничего не делает, если ширина та же)
    {
      const lv_coord_t zw = lv_obj_get_width(v.zones[i]);
      const lv_coord_t tail = s.zoneToggle[i] ? 36 + 8 + 6 : (off ? 44 : 10);
      lv_obj_set_width(v.zoneTxt[i], zw - 26 - tail);
    }
    // Есть выключатель мониторинга — переключатель; нет — подпись «выкл» (датчик не отвечает)
    util::show(v.zoneSw[i], s.zoneToggle[i]);
    if (s.zoneToggle[i]) util::setState(v.zoneSw[i], LV_STATE_CHECKED, !off);
    util::show(v.zoneOff[i], !s.zoneToggle[i] && off);
  }

  // Воздух: значения и цвет тревоги
  const uint32_t airCol[2] = {s.coBad ? theme::Red : theme::Green,
                              s.gasBad ? theme::Red : theme::Green};
  const uint32_t airBg[2] = {s.coBad ? theme::BadBg : theme::Shade,
                             s.gasBad ? theme::BadBg : theme::Shade};
  // Нет датчика или значения — прочерк, а не ноль
  bool airCh[2];
  if (s.coValid) snprintf(buf, sizeof(buf), "%d", s.co);
  else snprintf(buf, sizeof(buf), "—");
  airCh[0] = util::setText(v.airVal[0], buf);
  util::setText(v.airUnit[0], s.coValid ? "ppm" : "");
  if (s.gasValid) snprintf(buf, sizeof(buf), "%.2f", (double)s.gas);
  else snprintf(buf, sizeof(buf), "—");
  airCh[1] = util::setText(v.airVal[1], buf);
  util::setText(v.airUnit[1], s.gasValid ? "%" : "");
  for (int i = 0; i < 2; i++) {
    util::setTextColor(v.airVal[i], airCol[i]);
    lv_obj_t* tile = lv_obj_get_parent(v.airVal[i]);
    util::setBgColor(tile, airBg[i]);
    util::setBgOpa(tile, LV_OPA_COVER);
    // Ширина подписи после setText пересчитывается только на разметке — без
    // принудительного пересчёта брали старую ширину, и «ppm»/«%» налезали на число.
    // Пересчёт — только когда число действительно сменилось (или при первом показе).
    if (airCh[i] || !v.airLaid) {
      lv_obj_update_layout(v.airVal[i]);
      lv_obj_set_x(v.airUnit[i], lv_obj_get_x(v.airVal[i]) + lv_obj_get_width(v.airVal[i]) + 4);
    }
  }
  v.airLaid = true;

  // Подсказка или кнопка удержания (прогресс заполняется за 2 с)
  util::show(v.hint, !s.hold);
  util::show(v.holdBtn, s.hold);
  if (s.hold && !g_holdActive) setFill(v, s.holdProgress);
}

}  // namespace

void create(lv_obj_t* parent) { build(parent); }

void sync() {
  for (SView& v : g_views) syncOne(v);
}

}  // namespace security
}  // namespace ui
}  // namespace panel
