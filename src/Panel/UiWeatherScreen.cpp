#include "UiWeatherScreen.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "HaForecast.h"
#include "UiIcons.h"
#include "UiModel.h"
#include "UiTheme.h"
#include "UiUtil.h"
#include "UiWeather.h"

namespace panel {
namespace ui {
namespace wxscreen {

namespace {

using ha::FcItem;
using ha::HaForecast;

// ── Геометрия окна (docs/weather-screen.html, 480×480) ──
constexpr int W = 480;
constexpr int H = 480;
constexpr int HDR_H = 56;
constexpr int CAP1_Y = 58;                    ///< «Почасовой прогноз»
constexpr int HOUR_Y = 86, HOUR_COL_W = 58;   ///< столбики часов
constexpr int HOUR_COL_H = 92;
constexpr int HOUR_ICON = 38;
constexpr int PILL_W = 52, PILL_H = 20, PILL_Y = 72;
constexpr int CURVE_X = 8, CURVE_Y = 182, CURVE_W = 464, CURVE_H = 116;
constexpr int CURVE_TOP = 34;  ///< верхняя граница точек в canvas (место под подпись)
constexpr int CURVE_BOT = 106;  ///< нижняя граница точек
constexpr int SEP_Y = 300;
constexpr int CAP2_Y = 304;                   ///< «На неделю»
constexpr int DAY_Y = 334, DAY_COL_W = 66;    ///< столбцы дней (66 — при 7 днях)
constexpr int DAY_COL_H = 138;
constexpr int DAY_ICON = 44;
// Шаг центров столбиков графика (464 px / 8 столбцов)
constexpr int PT_DX = CURVE_W / HaForecast::MAX_HOURS;
constexpr int PT_X0 = PT_DX / 2;

// Цвета макета экрана погоды (не из ui-mockup-v2)
constexpr uint32_t PillBg = 0x151B26;    ///< плашка осадков
constexpr uint32_t PillText = 0xCFE0F5;  ///< текст осадков
constexpr uint32_t CurveLine = 0xE8EEF7; ///< линия и точки графика
constexpr uint32_t SepCol = 0x1A1F2B;    ///< разделитель секций

struct View {
  lv_obj_t* root = nullptr;
  lv_obj_t* room = nullptr;  ///< «Улица · сейчас +19°»
  lv_obj_t* hourCol[HaForecast::MAX_HOURS] = {};
  lv_obj_t* hourTime[HaForecast::MAX_HOURS] = {};
  lv_obj_t* hourIco[HaForecast::MAX_HOURS] = {};
  lv_color_t* hourBuf[HaForecast::MAX_HOURS] = {};
  lv_obj_t* hourPill[HaForecast::MAX_HOURS] = {};
  lv_obj_t* hourPct[HaForecast::MAX_HOURS] = {};
  lv_obj_t* curve = nullptr;  ///< canvas 464×112 (линия температуры)
  lv_color_t* curveBuf = nullptr;
  lv_obj_t* curveTxt[HaForecast::MAX_HOURS] = {};
  lv_obj_t* dayCol[HaForecast::MAX_DAYS] = {};
  lv_obj_t* dayName[HaForecast::MAX_DAYS] = {};
  lv_obj_t* dayIco[HaForecast::MAX_DAYS] = {};
  lv_color_t* dayBuf[HaForecast::MAX_DAYS] = {};
  lv_obj_t* dayHi[HaForecast::MAX_DAYS] = {};
  lv_obj_t* dayLo[HaForecast::MAX_DAYS] = {};
  int lastDayColW = 0;  ///< ширина столбца недели в прошлой раскладке (0 — ещё не раскладывали)
  uint32_t drawnFcRev = 0xFFFFFFFFu;  ///< версия прогноза, уже нарисованная на экране
};

View g_v;
bool g_built = false;

// ── События ──

void onBack(lv_event_t*) { close(); }

// ── canvas ──

/// Canvas w×h с буфером в PSRAM (как у значков дайяла); указатель — в bufOut.
lv_obj_t* mkCanvas(lv_obj_t* parent, int w, int h, lv_color_t** bufOut) {
  lv_obj_t* cv = lv_canvas_create(parent);
  const size_t bytes = LV_CANVAS_BUF_SIZE_TRUE_COLOR(w, h);
  void* p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p) p = lv_mem_alloc(bytes);
  *bufOut = static_cast<lv_color_t*>(p);
  if (p) lv_canvas_set_buffer(cv, p, w, h, LV_IMG_CF_TRUE_COLOR);
  lv_obj_clear_flag(cv, LV_OBJ_FLAG_SCROLLABLE);
  return cv;
}

// ── Текст из ISO-времени HA ──

/// Значок в canvas — только если буфер выделен (PSRAM не отдал — пропускаем).
void drawIcon(lv_obj_t* cv, const lv_color_t* buf, WxState st, int size) {
  if (buf) weather::draw(cv, st, size);
}

/// "2026-10-16T13:00:00" -> "13:00" (иначе строка как есть).
const char* hourText(const char* iso) {
  static char b[8];
  if (iso && strlen(iso) >= 16 && iso[10] == 'T') {
    b[0] = iso[11];
    b[1] = iso[12];
    b[2] = ':';
    b[3] = iso[14];
    b[4] = iso[15];
    b[5] = '\0';
    return b;
  }
  return iso ? iso : "";
}

/// Первый день — «Сегодня», дальше день недели по дате из ISO.
const char* dayText(const char* iso, int idx) {
  if (idx == 0) return "Сегодня";
  int y = 0, m = 0, d = 0;
  if (!iso || sscanf(iso, "%d-%d-%d", &y, &m, &d) != 3 || m < 1 || m > 12) return "";
  static const char* const wd[7] = {"Вс", "Пн", "Вт", "Ср", "Чт", "Пт", "Сб"};
  static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};  // Sakamoto
  if (m < 3) y -= 1;
  int w = (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;  // 0 = воскресенье
  if (w < 0) w += 7;
  return wd[w];
}

// ── График температуры ──

/// Кривая по значениям часов + подписи над точками. Меньше двух точек или
/// есть NaN — рисуем пусто (подписи прячем).
void drawCurve(const FcItem* h, int n) {
  if (!g_v.curveBuf) return;  // буфер не выделен — графика нет
  lv_canvas_fill_bg(g_v.curve, lv_color_hex(theme::Bg), LV_OPA_COVER);
  for (int i = 0; i < HaForecast::MAX_HOURS; i++)
    lv_obj_add_flag(g_v.curveTxt[i], LV_OBJ_FLAG_HIDDEN);
  if (n < 2) return;

  float mn = h[0].temp, mx = h[0].temp;
  for (int i = 0; i < n; i++) {
    if (isnan(h[i].temp)) return;
    if (h[i].temp < mn) mn = h[i].temp;
    if (h[i].temp > mx) mx = h[i].temp;
  }
  if (isnan(mn) || isnan(mx)) return;
  float span = mx - mn;
  if (span < 1.0f) span = 1.0f;  // ровный ряд — не растягиваем в ноль

  constexpr int yTop = CURVE_TOP, yBot = CURVE_BOT;
  lv_point_t pts[HaForecast::MAX_HOURS];
  for (int i = 0; i < n; i++) {
    pts[i].x = PT_X0 + i * PT_DX;
    pts[i].y = yBot - (lv_coord_t)lroundf((h[i].temp - mn) / span * (yBot - yTop));
  }

  lv_draw_line_dsc_t ld;
  lv_draw_line_dsc_init(&ld);
  ld.color = lv_color_hex(CurveLine);
  ld.width = 3;
  ld.round_start = true;
  ld.round_end = true;
  lv_canvas_draw_line(g_v.curve, pts, (uint32_t)n, &ld);

  for (int i = 0; i < n; i++) {
    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.bg_color = lv_color_hex(theme::Bg);
    rd.bg_opa = LV_OPA_COVER;
    rd.border_color = lv_color_hex(CurveLine);
    rd.border_width = 3;
    rd.radius = LV_RADIUS_CIRCLE;
    lv_canvas_draw_rect(g_v.curve, pts[i].x - 4, pts[i].y - 4, 9, 9, &rd);

    char b[8];
    snprintf(b, sizeof(b), "%d°", (int)lroundf(h[i].temp));
    util::setText(g_v.curveTxt[i], b);
    lv_coord_t ly = pts[i].y - 30;  // подпись над точкой (шрифт 20 = ~26 px)
    if (ly < 0) ly = 0;
    lv_obj_set_pos(g_v.curveTxt[i], CURVE_X + pts[i].x - 24, CURVE_Y + ly);
    lv_obj_clear_flag(g_v.curveTxt[i], LV_OBJ_FLAG_HIDDEN);
  }
}

// ── Сборка ──

/// Столбик часа: время сверху, значок, плашка осадков.
void mkHourCol(int i) {
  const int x = 8 + i * HOUR_COL_W;
  lv_obj_t* col = util::box(g_v.root, HOUR_COL_W, HOUR_COL_H, x, HOUR_Y);
  g_v.hourCol[i] = col;

  g_v.hourTime[i] = util::label(col, FONT_M, theme::Muted);
  lv_obj_set_width(g_v.hourTime[i], HOUR_COL_W);
  lv_obj_set_style_text_align(g_v.hourTime[i], LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(g_v.hourTime[i], 0, 0);

  g_v.hourIco[i] = mkCanvas(col, HOUR_ICON, HOUR_ICON, &g_v.hourBuf[i]);
  lv_obj_set_pos(g_v.hourIco[i], (HOUR_COL_W - HOUR_ICON) / 2, 30);

  g_v.hourPill[i] = util::box(col, PILL_W, PILL_H, (HOUR_COL_W - PILL_W) / 2, PILL_Y);
  lv_obj_set_style_bg_color(g_v.hourPill[i], lv_color_hex(PillBg), 0);
  lv_obj_set_style_bg_opa(g_v.hourPill[i], LV_OPA_COVER, 0);
  lv_obj_set_style_radius(g_v.hourPill[i], 8, 0);
  lv_obj_t* dr = icons::create(g_v.hourPill[i], icons::Drop, FONT_ICO_S);
  lv_obj_set_style_text_color(dr, lv_color_hex(PillText), 0);
  lv_obj_align(dr, LV_ALIGN_LEFT_MID, 5, 0);
  g_v.hourPct[i] = util::label(g_v.hourPill[i], FONT_S, PillText);
  lv_obj_align(g_v.hourPct[i], LV_ALIGN_LEFT_MID, 20, 0);
}

/// Столбец дня: день сверху, значок, дневная и ночная.
void mkDayCol(int i) {
  const int x = (W - HaForecast::MAX_DAYS * DAY_COL_W) / 2 + i * DAY_COL_W;
  lv_obj_t* col = util::box(g_v.root, DAY_COL_W, DAY_COL_H, x, DAY_Y);
  g_v.dayCol[i] = col;

  g_v.dayName[i] = util::label(col, FONT_M, i == 0 ? theme::Ink : theme::Muted);
  lv_obj_set_width(g_v.dayName[i], DAY_COL_W);
  lv_obj_set_style_text_align(g_v.dayName[i], LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(g_v.dayName[i], 0, 0);

  g_v.dayIco[i] = mkCanvas(col, DAY_ICON, DAY_ICON, &g_v.dayBuf[i]);
  lv_obj_set_pos(g_v.dayIco[i], (DAY_COL_W - DAY_ICON) / 2, 28);

  g_v.dayHi[i] = util::label(col, FONT_L, theme::Ink);
  lv_obj_set_width(g_v.dayHi[i], DAY_COL_W);
  lv_obj_set_style_text_align(g_v.dayHi[i], LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(g_v.dayHi[i], 0, 74);

  g_v.dayLo[i] = util::label(col, FONT_M, theme::Dim);
  lv_obj_set_width(g_v.dayLo[i], DAY_COL_W);
  lv_obj_set_style_text_align(g_v.dayLo[i], LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(g_v.dayLo[i], 0, 112);
}

/// Раскладка недели под фактические дни: сколько пришло — столько столбцов,
/// и они делят ширину экрана поровну (6 дней — шире, пустого места нет).
void layoutDays(int colW, int nd) {
  const int x0 = (W - colW * nd) / 2;  // остаток от деления — поровну по краям
  for (int i = 0; i < HaForecast::MAX_DAYS; i++) {
    lv_obj_set_pos(g_v.dayCol[i], x0 + i * colW, DAY_Y);
    lv_obj_set_size(g_v.dayCol[i], colW, DAY_COL_H);
    lv_obj_set_width(g_v.dayName[i], colW);
    lv_obj_set_pos(g_v.dayIco[i], (colW - DAY_ICON) / 2, 28);
    lv_obj_set_width(g_v.dayHi[i], colW);
    lv_obj_set_width(g_v.dayLo[i], colW);
  }
}

void build(lv_obj_t* parent) {
  View& v = g_v;
  v.root = util::box(parent, W, H, 0, 0);
  lv_obj_add_flag(v.root, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(v.root, LV_OBJ_FLAG_CLICKABLE);  // перекрывает тачи основного экрана
  lv_obj_set_style_bg_color(v.root, lv_color_hex(theme::Bg), 0);
  lv_obj_set_style_bg_opa(v.root, LV_OPA_COVER, 0);

  // Шапка: «‹ Назад | Погода | Улица · сейчас +19°»
  lv_obj_t* hdr = util::box(v.root, W, HDR_H, 0, 0);
  lv_obj_t* back = util::box(hdr, 96, 44, 14, 6);
  lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(back, onBack, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* chev = icons::create(back, icons::ChevronLeft, FONT_ICO);
  lv_obj_set_style_text_color(chev, lv_color_hex(theme::Muted), 0);
  lv_obj_align(chev, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_t* bt = util::label(back, FONT_S, theme::Muted, "Назад");
  lv_obj_align(bt, LV_ALIGN_LEFT_MID, 24, 0);
  lv_obj_t* title = util::label(hdr, FONT_M, theme::Ink, "Погода");
  lv_obj_align(title, LV_ALIGN_LEFT_MID, 96, 0);
  v.room = util::label(hdr, FONT_M, theme::Dim);
  lv_obj_align(v.room, LV_ALIGN_RIGHT_MID, -14, 0);

  // «Почасовой прогноз»: столбики и кривая температуры
  lv_obj_t* cap1 = util::label(v.root, FONT_M, theme::Ink, "Почасовой прогноз");
  lv_obj_set_pos(cap1, 12, CAP1_Y);
  for (int i = 0; i < HaForecast::MAX_HOURS; i++) mkHourCol(i);

  v.curve = mkCanvas(v.root, CURVE_W, CURVE_H, &v.curveBuf);
  lv_obj_set_pos(v.curve, CURVE_X, CURVE_Y);
  for (int i = 0; i < HaForecast::MAX_HOURS; i++) {
    v.curveTxt[i] = util::label(v.root, FONT_M, theme::Ink);
    lv_obj_set_width(v.curveTxt[i], 48);
    lv_obj_set_style_text_align(v.curveTxt[i], LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_flag(v.curveTxt[i], LV_OBJ_FLAG_HIDDEN);
  }

  lv_obj_t* sep = util::box(v.root, W - 32, 1, 16, SEP_Y);
  lv_obj_set_style_bg_color(sep, lv_color_hex(SepCol), 0);
  lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);

  // «На неделю»
  lv_obj_t* cap2 = util::label(v.root, FONT_M, theme::Ink, "На неделю");
  lv_obj_set_pos(cap2, 12, CAP2_Y);
  for (int i = 0; i < HaForecast::MAX_DAYS; i++) mkDayCol(i);

  g_built = true;
}

// ── Синхронизация ──

void syncOne() {
  View& v = g_v;
  const bool show = (g_model.overlay == Overlay::Weather);
  util::show(v.root, show);
  if (!show) return;

  // Шапка: текущая температура улицы
  char b[48];
  if (g_model.dial.outdoorValid) {
    const int t = (int)lroundf(g_model.dial.outdoor);
    if (t < 0) snprintf(b, sizeof(b), "Улица · сейчас −%d°", -t);
    else snprintf(b, sizeof(b), "Улица · сейчас +%d°", t);
    util::setText(v.room, b);
  } else {
    util::setText(v.room, "Улица · нет данных");
  }

  // Значки (canvas) и кривая дорогие: перерисовываем, только когда пришёл новый прогноз.
  // Раньше они рисовались заново на каждое изменение модели, пока окно открыто.
  const uint32_t fcRev = ha::forecast().rev();
  if (fcRev == v.drawnFcRev) return;
  v.drawnFcRev = fcRev;

  // Часы
  FcItem h[HaForecast::MAX_HOURS];
  const int nh = ha::forecast().hours(h, HaForecast::MAX_HOURS);
  for (int i = 0; i < HaForecast::MAX_HOURS; i++) {
    if (i >= nh) {
      lv_obj_add_flag(v.hourCol[i], LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    lv_obj_clear_flag(v.hourCol[i], LV_OBJ_FLAG_HIDDEN);
    util::setText(v.hourTime[i], hourText(h[i].time));
    drawIcon(v.hourIco[i], v.hourBuf[i], weather::fromHa(h[i].cond), HOUR_ICON);
    // Плашка осадков: вероятность, если интеграция её отдаёт, иначе — мм осадков.
    // Нет ни того, ни другого (или осадков ноль) — строку прячем.
    char p[12] = {0};
    if (h[i].prob >= 0) snprintf(p, sizeof(p), "%d%%", (int)h[i].prob);
    else if (h[i].prec > 0.01f) {
      if (h[i].prec < 9.95f) snprintf(p, sizeof(p), "%.1f", (double)h[i].prec);
      else snprintf(p, sizeof(p), "%.0f", (double)h[i].prec);
    }
    if (p[0]) {
      util::setText(v.hourPct[i], p);
      lv_obj_clear_flag(v.hourPill[i], LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(v.hourPill[i], LV_OBJ_FLAG_HIDDEN);
    }
  }
  drawCurve(h, nh);

  // Дни
  FcItem d[HaForecast::MAX_DAYS];
  const int nd = ha::forecast().days(d, HaForecast::MAX_DAYS);
  if (nd > 0 && W / nd != v.lastDayColW) {
    v.lastDayColW = W / nd;
    layoutDays(v.lastDayColW, nd);
  }
  for (int i = 0; i < HaForecast::MAX_DAYS; i++) {
    if (i >= nd) {
      lv_obj_add_flag(v.dayCol[i], LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    lv_obj_clear_flag(v.dayCol[i], LV_OBJ_FLAG_HIDDEN);
    util::setText(v.dayName[i], dayText(d[i].time, i));
    drawIcon(v.dayIco[i], v.dayBuf[i], weather::fromHa(d[i].cond), DAY_ICON);
    if (isnan(d[i].temp)) util::setText(v.dayHi[i], "—");
    else {
      snprintf(b, sizeof(b), "%d°", (int)lroundf(d[i].temp));
      util::setText(v.dayHi[i], b);
    }
    if (isnan(d[i].low)) util::setText(v.dayLo[i], "");
    else {
      snprintf(b, sizeof(b), "%d°", (int)lroundf(d[i].low));
      util::setText(v.dayLo[i], b);
    }
  }
}

}  // namespace

void create(lv_obj_t* parent) { build(parent); }

void sync() {
  if (!g_built) return;
  syncOne();
}

void open() {
  g_model.overlay = Overlay::Weather;
  touch();
}

void close() {
  g_model.overlay = Overlay::None;
  touch();
}

}  // namespace wxscreen
}  // namespace ui
}  // namespace panel
