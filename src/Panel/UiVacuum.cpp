#include "UiVacuum.h"

#include <stdio.h>
#include <string.h>
#include <vector>

#include "UiBinding.h"
#include "UiIcons.h"
#include "UiModel.h"
#include "UiShade.h"
#include "UiTheme.h"
#include "UiUtil.h"

namespace panel {
namespace ui {
namespace vacuum {

namespace {

// Геометрия тайла (docs/ui-mockup-v2.html, .vtop/.rg/.vb)
constexpr int W = 480;
constexpr int BODY_H = 364;
constexpr int RING_X = 16, RING_Y = 10, RING_S = 120;  ///< кольцо батареи
constexpr float RING_R = 52;                          ///< радиус линии (SVG r=52)
constexpr float RING_W = 11;                          ///< толщина линии
constexpr int INFO_X = 156;                           ///< колонка статуса
constexpr int INFO_Y = 20;
constexpr int GRID_Y = 140;                           ///< сетка комнат 4×2
constexpr int ROOM_W = 106, ROOM_H = 56, ROOM_G = 8;
constexpr int BTNS_Y = 272, BTNS_H = 56;              ///< кнопки управления

struct VView {
  lv_obj_t* root = nullptr;
  lv_obj_t* ring = nullptr;
  lv_obj_t* pct = nullptr;
  lv_obj_t* battIco = nullptr;
  lv_obj_t* dot = nullptr;
  lv_obj_t* stTxt = nullptr;
  lv_obj_t* sub1 = nullptr;
  lv_obj_t* device = nullptr;
  lv_obj_t* chip1 = nullptr;
  lv_obj_t* chip1Ico = nullptr;
  lv_obj_t* chip1Txt = nullptr;
  lv_obj_t* chip2 = nullptr;
  lv_obj_t* chip2Ico = nullptr;
  lv_obj_t* chip2Txt = nullptr;
  lv_obj_t* rooms[8] = {nullptr, nullptr, nullptr, nullptr,
                        nullptr, nullptr, nullptr, nullptr};
  lv_obj_t* roomIco[8] = {nullptr, nullptr, nullptr, nullptr,
                          nullptr, nullptr, nullptr, nullptr};
  lv_obj_t* btnPause = nullptr;
  lv_obj_t* pauseIco = nullptr;
  lv_obj_t* pauseTxt = nullptr;
  lv_obj_t* btnDock = nullptr;
  lv_obj_t* btnStop = nullptr;
  lv_obj_t* btnGo = nullptr;

  lv_obj_t* battBody = nullptr;   ///< контурная батарейка (как i-batt в макете)
  lv_obj_t* battNub = nullptr;
  lv_obj_t* dockTxt = nullptr;
  lv_obj_t* stopTxt = nullptr;

  float lastBatt = -1;
  bool lastCleaning = false;
  bool lastPaused = false;
  int lastPulse = -1;             ///< пульс точки статуса запущен (1) / нет (0)
};

std::vector<VView> g_views;

// ── Отрисовка кольца батареи ──

void drawArcSeg(lv_draw_ctx_t* ctx, const lv_point_t& c, uint16_t a0, uint16_t a1,
                lv_color_t color, bool rounded) {
  lv_draw_arc_dsc_t d;
  lv_draw_arc_dsc_init(&d);
  d.color = color;
  d.width = (lv_coord_t)RING_W;
  d.rounded = rounded;
  lv_draw_arc(ctx, &d, &c, (uint16_t)RING_R, a0, a1);
}

void ringDraw(lv_event_t* e) {
  lv_obj_t* obj = lv_event_get_target(e);
  lv_draw_ctx_t* ctx = lv_event_get_draw_ctx(e);
  lv_area_t co;
  lv_obj_get_coords(obj, &co);
  const lv_point_t c = {(lv_coord_t)(co.x1 + RING_S / 2), (lv_coord_t)(co.y1 + RING_S / 2)};

  const int batt = g_model.vac.battery < 0 ? 0 : g_model.vac.battery;  // -1 — заряд неизвестен
  // Пауза и низкий заряд — жёлтое кольцо (макет 5б), иначе зелёное
  const lv_color_t ind = lv_color_hex((batt < 20 || g_model.vac.paused) ? theme::Yellow : theme::Green);

  // Трек — полный круг
  drawArcSeg(ctx, c, 0, 359, lv_color_hex(theme::Track), false);
  // Индикатор заряда: сверху по часовой; конец может «перевалить» за 360°
  const float sweep = 359.0f * (float)batt / 100.0f;
  if (sweep > 1.0f) {
    const float end = 270.0f + sweep;
    if (end < 360.0f) {
      drawArcSeg(ctx, c, 270, (uint16_t)end, ind, true);
    } else {
      drawArcSeg(ctx, c, 270, 359, ind, false);
      drawArcSeg(ctx, c, 0, (uint16_t)(end - 360.0f), ind, true);
    }
  }
}

// ── Ввод ──

/// Тап по комнате (user_data — индекс в g_model.vacRooms).
void onRoom(lv_event_t* e) {
  binding::onVacRoom((int)(intptr_t)lv_event_get_user_data(e));
}

/// Кнопки управления: 0 — пауза/продолжить, 1 — домой, 2 — стоп, 3 — пуск.
void onBtn(lv_event_t* e) {
  binding::onVacBtn((int)(intptr_t)lv_event_get_user_data(e));
}

// ── Сборка ──

lv_obj_t* mkChip(VView& v, lv_obj_t* parent, bool second) {
  lv_obj_t* chip = util::box(parent, LV_SIZE_CONTENT, 27);
  lv_obj_set_style_bg_color(chip, lv_color_hex(theme::Card), 0);
  lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(chip, 10, 0);
  lv_obj_set_flex_flow(chip, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(chip, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(chip, 5, 0);
  lv_obj_set_style_pad_left(chip, 10, 0);
  lv_obj_set_style_pad_right(chip, 10, 0);
  // Площадь — значок i-area из макета (рисуется рамкой), время — часы из шрифта
  lv_obj_t* ic = second ? icons::area(chip, 16, theme::Muted) : icons::create(chip, icons::Clock, FONT_ICO_S);
  if (!second) lv_obj_set_style_text_color(ic, lv_color_hex(theme::Muted), 0);
  lv_obj_t* t = util::label(chip, FONT_S, theme::Muted, "");
  if (second) {
    v.chip2 = chip;
    v.chip2Ico = ic;
    v.chip2Txt = t;
  } else {
    v.chip1 = chip;
    v.chip1Ico = ic;
    v.chip1Txt = t;
  }
  return chip;
}

/// Кнопка с иконкой и подписью (flex: иконка + текст по центру).
lv_obj_t* mkBtn(lv_obj_t* parent, uint32_t code) {
  lv_obj_t* b = lv_btn_create(parent);
  lv_obj_set_style_radius(b, 14, 0);
  lv_obj_set_style_bg_color(b, lv_color_hex(theme::Card), 0);
  lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(b, 8, 0);
  lv_obj_add_event_cb(b, onBtn, LV_EVENT_CLICKED,
                      reinterpret_cast<void*>(static_cast<intptr_t>(code)));
  return b;
}

VView* build(lv_obj_t* parent) {
  // Адреса VView уходят в user_data событий: вектор не должен перевыделяться
  constexpr size_t kMaxViews = 3;
  if (g_views.empty()) g_views.reserve(kMaxViews);
  if (g_views.size() >= kMaxViews) return nullptr;
  g_views.push_back(VView());
  VView& v = g_views.back();

  v.root = util::box(parent, W, BODY_H, 0, 0);

  // Кольцо батареи + проценты в центре
  v.ring = util::box(v.root, RING_S, RING_S, RING_X, RING_Y);
  lv_obj_add_event_cb(v.ring, ringDraw, LV_EVENT_DRAW_MAIN, nullptr);
  v.pct = util::label(v.ring, FONT_L, theme::Ink, "100%");
  lv_obj_set_width(v.pct, RING_S);
  lv_obj_set_style_text_align(v.pct, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(v.pct, LV_ALIGN_TOP_MID, 0, 34);
  // Батарейка — горизонтальный контур, как i-batt в макете (у MDI она вертикальная)
  v.battBody = util::box(v.ring, 17, 11, (RING_S - 20) / 2, 72);
  lv_obj_set_style_border_width(v.battBody, 2, 0);
  lv_obj_set_style_radius(v.battBody, 3, 0);
  v.battNub = util::box(v.ring, 2, 5, (RING_S - 20) / 2 + 18, 75);
  lv_obj_set_style_bg_opa(v.battNub, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(v.battNub, 1, 0);

  // Статус: точка + текст, под ним подстроки и чипы
  v.dot = util::box(v.root, 10, 10, INFO_X, INFO_Y + 8);
  lv_obj_set_style_radius(v.dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(v.dot, LV_OPA_COVER, 0);  // util::box прозрачный — без этого точки не было
  v.stTxt = util::label(v.root, FONT_M, theme::Ink, "");
  lv_obj_set_pos(v.stTxt, INFO_X + 19, INFO_Y);
  v.sub1 = util::label(v.root, FONT_S, theme::Muted, "");
  lv_obj_set_pos(v.sub1, INFO_X, INFO_Y + 32);
  v.device = util::label(v.root, FONT_S, theme::Muted, "");
  lv_obj_set_pos(v.device, INFO_X, INFO_Y + 54);

  // Ряд чипов (flex по содержимому — ширина под текст)
  lv_obj_t* chips = util::box(v.root, LV_SIZE_CONTENT, 27, INFO_X, INFO_Y + 76);
  lv_obj_set_flex_flow(chips, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(chips, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(chips, 8, 0);
  mkChip(v, chips, false);
  mkChip(v, chips, true);

  // Сетка комнат 4×2
  for (int i = 0; i < 8; i++) {
    lv_obj_t* b = lv_btn_create(v.root);
    lv_obj_set_size(b, ROOM_W, ROOM_H);
    lv_obj_set_pos(b, 16 + (i % 4) * (ROOM_W + ROOM_G), GRID_Y + (i / 4) * (ROOM_H + ROOM_G));
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(b, 5, 0);
    lv_obj_add_event_cb(b, onRoom, LV_EVENT_CLICKED,
                        reinterpret_cast<void*>(static_cast<intptr_t>(i)));
    v.roomIco[i] = icons::create(b, icons::Check, FONT_ICO_S);
    lv_obj_add_flag(v.roomIco[i], LV_OBJ_FLAG_HIDDEN);
    util::label(b, FONT_S, theme::Muted, "");
    v.rooms[i] = b;
  }

  // Кнопки: пауза · домой · стоп · пуск
  v.btnPause = mkBtn(v.root, 0);
  v.pauseIco = icons::create(v.btnPause, icons::Pause, FONT_ICO);
  v.pauseTxt = util::label(v.btnPause, FONT_S, theme::Ink, "Пауза");
  v.btnDock = mkBtn(v.root, 1);
  {
    lv_obj_t* i = icons::create(v.btnDock, icons::Home, FONT_ICO);
    lv_obj_set_style_text_color(i, lv_color_hex(theme::Green), 0);
    v.dockTxt = util::label(v.btnDock, FONT_S, theme::Green, "Домой");
  }
  v.btnStop = mkBtn(v.root, 2);
  {
    lv_obj_t* i = icons::create(v.btnStop, icons::Stop, FONT_ICO);
    lv_obj_set_style_text_color(i, lv_color_hex(theme::Red), 0);
    v.stopTxt = util::label(v.btnStop, FONT_S, theme::Red, "Стоп");
  }
  v.btnGo = mkBtn(v.root, 3);
  lv_obj_set_style_bg_color(v.btnGo, lv_color_hex(theme::Accent), 0);
  {
    lv_obj_t* i = icons::create(v.btnGo, icons::Play, FONT_ICO);
    lv_obj_set_style_text_color(i, lv_color_hex(theme::Ink), 0);
    util::label(v.btnGo, FONT_S, theme::Ink, "");
  }
  return &v;
}

/// Стиль комнаты по VacMark (макет: .rc.sel/.rc.act/.rc.done/.rc.all).
void applyMark(VView& v, int i, VacMark mark, bool locked) {
  lv_obj_t* b = v.rooms[i];
  lv_obj_t* ic = v.roomIco[i];
  uint32_t bg = theme::Card, border = 0, fg = theme::Muted;
  bool bw2 = false, showIco = false;
  switch (mark) {
    case VacMark::None: break;
    case VacMark::Sel:
      bg = theme::SelBg;
      border = theme::Accent;
      fg = theme::Ink;
      bw2 = true;
      showIco = true;
      break;
    case VacMark::Active:
      bg = theme::VacBg;
      border = theme::Green;
      fg = theme::Ink;
      bw2 = true;
      break;
    case VacMark::Done:
      fg = theme::Dim;
      showIco = true;
      break;
    case VacMark::Pau:
      bg = theme::OnBg;
      border = theme::Yellow;
      fg = theme::Ink;
      bw2 = true;
      break;
    case VacMark::All:
      fg = theme::Accent;
      break;
  }
  util::setBgColor(b, bg);
  util::setBgOpa(b, LV_OPA_COVER);
  util::styleNum(b, LV_STYLE_BORDER_WIDTH, bw2 ? 2 : 0);
  if (bw2) util::setBorderColor(b, lv_color_hex(border));
  util::setTextColor(b, fg);
  // Цвет задаём самой подписи: у util::label он свой и стиль кнопки его не перекрывает —
  // из-за этого «Все» не была синей, а выбранная комната — белой
  util::setTextColor(lv_obj_get_child(b, 1), fg);
  util::setOpa(b, locked ? LV_OPA_90 : LV_OPA_COVER);
  if (showIco) {
    util::show(ic, true);
    util::setTextColor(ic, fg);
  } else {
    util::show(ic, false);
  }
}

/// Показать/скрыть кнопки и задать раскладку (две схемы макета).
void layoutBtns(VView& v) {
  const VacCtrl& c = g_model.vacCtrl;
  const int y = BTNS_Y;

  if (c.btnGo) {
    // «Домой» (может быть disabled) + широкий «Пуск»
    util::show(v.btnPause, false);
    util::show(v.btnStop, false);
    if (c.btnDock) {
      util::show(v.btnDock, true);
      lv_obj_set_size(v.btnDock, 146, BTNS_H);
      lv_obj_set_pos(v.btnDock, 16, y);
      util::setOpa(v.btnDock, c.dockEnabled ? LV_OPA_COVER : LV_OPA_30);
    } else {
      util::show(v.btnDock, false);
    }
    util::show(v.btnGo, true);
    lv_obj_set_size(v.btnGo, 292, BTNS_H);
    lv_obj_set_pos(v.btnGo, 172, y);
    return;
  }

  // Пауза/продолжить · Домой · Стоп — по три равные
  util::show(v.btnGo, false);
  const bool vis[3] = {c.btnPause, c.btnDock, c.btnStop};
  lv_obj_t* btns[3] = {v.btnPause, v.btnDock, v.btnStop};
  int n = 0;
  for (bool x : vis) n += x ? 1 : 0;
  const int w = (n > 0) ? (448 - 10 * (n - 1)) / n : 0;
  int x = 16;
  for (int i = 0; i < 3; i++) {
    if (!vis[i]) {
      util::show(btns[i], false);
      continue;
    }
    util::show(btns[i], true);
    lv_obj_set_size(btns[i], w, BTNS_H);
    lv_obj_set_pos(btns[i], x, y);
    x += w + 10;
    if (btns[i] == v.btnDock) util::setOpa(btns[i], LV_OPA_COVER);
  }
}

void syncOne(VView& v) {
  const Model& m = g_model;
  const VacuumM& vac = m.vac;
  char buf[32];

  // Кольцо и проценты
  if (vac.battery >= 0) snprintf(buf, sizeof(buf), "%d%%", vac.battery);
  else snprintf(buf, sizeof(buf), "—");
  util::setText(v.pct, buf);
  const lv_color_t battCol = lv_color_hex(vac.battery < 0                    ? theme::Dim
                                          : (vac.battery < 20 || vac.paused) ? theme::Yellow
                                                                             : theme::Green);
  util::setBorderColor(v.battBody, battCol);
  util::setBgColor(v.battNub, battCol);
  if (vac.battery != v.lastBatt || vac.cleaning != v.lastCleaning || vac.paused != v.lastPaused) {
    v.lastBatt = (float)vac.battery;
    v.lastCleaning = vac.cleaning;
    v.lastPaused = vac.paused;
    lv_obj_invalidate(v.ring);
  }

  // Статус: точка (зелёная, на паузе жёлтая, ошибка красная, нет данных серая) пульсирует при уборке
  util::setText(v.stTxt, vac.status);
  const uint32_t dotCol = vac.dot == VacDot::Yellow ? theme::Yellow
                        : vac.dot == VacDot::Red    ? theme::Red
                        : vac.dot == VacDot::Dim    ? theme::Dim
                                                    : theme::Green;
  util::setBgColor(v.dot, dotCol);
  // Пульс — только когда его видно: бесконечная анимация на скрытом тайле или в
  // дежурном режиме не давала задаче UI спать (каждые 30 мс — шаг анимации).
  const bool visible = m.tile == binding::vacuumTile() && m.overlay == Overlay::None &&
                       !shade::isDimmed();
  const int pulse = (vac.cleaning && visible) ? 1 : 0;
  if (pulse != v.lastPulse) {
    v.lastPulse = pulse;
    lv_anim_del(v.dot, nullptr);
    if (pulse) {
      lv_anim_t a;
      lv_anim_init(&a);
      lv_anim_set_var(&a, v.dot);
      lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_30);
      lv_anim_set_time(&a, 600);
      lv_anim_set_playback_time(&a, 600);
      lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
      lv_anim_set_exec_cb(&a, [](void* o, int32_t val) {
        lv_obj_set_style_bg_opa(static_cast<lv_obj_t*>(o), (lv_opa_t)val, 0);
      });
      lv_anim_start(&a);
    } else {
      util::setBgOpa(v.dot, LV_OPA_COVER);
    }
  }
  util::setText(v.sub1, vac.sub1);
  util::setText(v.device, vac.device);

  // Чипы: показываются только при наличии данных
  if (vac.chip1) {
    util::show(v.chip1, true);
    icons::set(v.chip1Ico, icons::Clock);
    util::setText(v.chip1Txt, vac.chip1);
  } else {
    util::show(v.chip1, false);
  }
  if (vac.chip2) {
    util::show(v.chip2, true);
    util::setText(v.chip2Txt, vac.chip2);
  } else {
    util::show(v.chip2, false);
  }

  // Комната: имя, отметка, блокировка. Скрытую ранее ячейку возвращаем: число комнат
  // меняется (демо-сцена без комнат → конфиг), а раньше ячейки оставались скрытыми навсегда.
  for (int i = 0; i < m.vacRoomCount && i < 8; i++) {
    if (!v.rooms[i]) continue;
    if (lv_obj_has_flag(v.rooms[i], LV_OBJ_FLAG_HIDDEN))
      util::show(v.rooms[i], true);
    util::setText(lv_obj_get_child(v.rooms[i], 1), m.vacRooms[i].name);
    applyMark(v, i, m.vacRooms[i].mark, m.vacRooms[i].locked);
  }
  for (int i = m.vacRoomCount; i < 8; i++) {
    if (v.rooms[i]) util::show(v.rooms[i], false);
  }

  // Кнопки: вид, раскладка, иконка/подпись паузы
  layoutBtns(v);
  if (v.btnPause) {
    // Уборка — «Пауза» жёлтым; на паузе — синяя «Продолжить» (макет 5б: .vb .cont)
    const bool cont = !vac.cleaning;
    icons::set(v.pauseIco, cont ? icons::Play : icons::Pause);
    util::setText(v.pauseTxt, cont ? "Продолжить" : "Пауза");
    const uint32_t col = cont ? theme::Ink : theme::Yellow;
    util::setTextColor(v.pauseIco, col);
    util::setTextColor(v.pauseTxt, col);
    util::setBgColor(v.btnPause, cont ? theme::Accent : theme::Card);
  }
  if (v.btnGo) util::setText(lv_obj_get_child(v.btnGo, 1), m.vacCtrl.goText ? m.vacCtrl.goText : "");
}

}  // namespace

void create(lv_obj_t* parent) { build(parent); }

void sync() {
  for (VView& v : g_views) syncOne(v);
}

}  // namespace vacuum
}  // namespace ui
}  // namespace panel
