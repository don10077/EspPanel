#include "UiDial.h"

#include <esp_heap_caps.h>
#include <math.h>
#include <stdio.h>
#include <vector>

#include "UiIcons.h"
#include "UiBinding.h"
#include "UiModel.h"
#include "UiTheme.h"
#include "UiUtil.h"
#include "UiWeather.h"
#include "UiWeatherScreen.h"

namespace panel {
namespace ui {
namespace dial {

namespace {

// ── Геометрия дайяла (docs/ui-mockup-v2.html, .dial) ──

constexpr int W = 480;         ///< ширина экрана
constexpr int BODY_H = 364;    ///< тело: 480 − шапка 56 − quick 60
constexpr int RING_X = 90;     ///< кольцо 300×300 по центру экрана
constexpr float RING_R = 118;  ///< радиус дуги (SVG: C=150, R=118)
constexpr float RING_C = 150;  ///< центр кольца 300×300
constexpr float ARC_W = 18;    ///< толщина дуги
constexpr float A_START = 135; ///< старт шкалы: 0° = восток, по часовой (как SVG)
constexpr float A_SPAN = 270;  ///< размах шкалы
constexpr float T_MIN = 5.0f;  ///< низ шкалы, °C
constexpr float T_MAX = 35.0f; ///< верх шкалы, °C
constexpr int ARC_SEGS = 48;   ///< сегментов градиента цветной дуги
constexpr int ARC_SEGS_DRAG = 16;  ///< пока палец держит ручку: разница скрыта под пальцем
constexpr float MIN_GRAD = 14.0f / A_SPAN;  ///< мин. протяжка градиента (14° из макета)

// Центральный блок: как в макете .center (300×250, top 14) — только уставка и
// текущая температура. Строки взвешены по flex: big 66px + sub 32px + gap 3px.
constexpr int BIG_Y = 117;     ///< big: top + (250 − 66 − 32 − 3)/2
constexpr int DEG_Y = 145;     ///< °C у базовой линии цифр big
constexpr int SUB_Y = 186;     ///< sub: big + 66 + gap
constexpr int DEMAND_Y = 84;   ///< 🔥-иконка запроса тепла (без текста), только heat

constexpr int SIDE_Y = 62;     ///< боковые колонки
constexpr int SIDE_H = 160;
constexpr int BLK_H = 70;      ///< блок колонки: иконка + значение + подпись
constexpr int BLK2_Y = 90;     ///< второй блок (gap 20 макета)
// Левая колонка (влажность + погода) крупнее правой: значения FONT_L, значок 60 px.
// Колонка выше (170): низ цифры погоды совпадает с низом правой колонки (~226 px).
constexpr int SIDE_L_H = 170;  ///< левая колонка
constexpr int HUM_H = 72;      ///< блок влажности: иконка 24 + значение 32 + подпись 17
constexpr int HUM_V_Y = 20;    ///< значение влажности (FONT_L, строка 32)
constexpr int WX_Y = 82;       ///< блок погоды
constexpr int WX_H = 88;       ///< значок 60 + цифра FONT_L (заходит на пустое поле значка)
constexpr int WX_ICON = 60;    ///< сторона цветного значка погоды (canvas), px
constexpr int BOIL_H = 76;     ///< карточка «котёл»: 8 + иконка 24 + две подписи + 8
constexpr int PM_Y = 244;      ///< кнопки −/+
constexpr int MODES_Y = 300;   ///< полоса режимов (сегмент-контрол)
constexpr int MODES_H = 64;
constexpr int SEG_W = 328;     ///< сегмент-контрол: pad4 + 3×104 + 2×gap4
constexpr int SEG_X = (W - SEG_W) / 2;

// ── HSL-стопы градиента зон (макет: Z[]) ──

struct Hsl {
  float h, s, l;
};
struct Zone {
  Hsl d, m, b;  ///< тёмный, средний, светлый конец
};
const Zone kZones[3] = {
    {{214, 62, 32}, {214, 72, 48}, {210, 85, 68}},  ///< синий     < 18.0
    {{152, 60, 26}, {152, 58, 40}, {150, 62, 58}},  ///< зелёный   18.0 … 23.5
    {{20, 72, 38}, {26, 88, 48}, {32, 95, 62}},     ///< оранжевый > 23.5
};

/// Индекс зоны по уставке.
int zoneIdx(float t) { return t < 18.0f ? 0 : (t <= 23.5f ? 1 : 2); }

/// Доля шкалы 0…1 с ограничением 5…35 °C.
float scaleFrac(float t) {
  float v = t;
  if (v < T_MIN) v = T_MIN;
  if (v > T_MAX) v = T_MAX;
  return (v - T_MIN) / (T_MAX - T_MIN);
}

/// HSL (h — градусы, s/l — %) -> RGB, как hsl() из макета.
lv_color_t hslToRgb(Hsl c) {
  const float s = c.s / 100.0f;
  const float l = c.l / 100.0f;
  float k = fmodf(c.h / 60.0f, 6.0f);
  if (k < 0) k += 6;
  const float n = s * fminf(l, 1.0f - l);                     // хроматическая амплитуда
  const float a = n * (1.0f - fabsf(fmodf(k, 2.0f) - 1.0f));  // вторая ось RGB
  float r = 0, g = 0, b = 0;
  switch ((int)k) {
    case 0: r = n; g = a; b = 0; break;
    case 1: r = a; g = n; b = 0; break;
    case 2: r = 0; g = n; b = a; break;
    case 3: r = 0; g = a; b = n; break;
    case 4: r = a; g = 0; b = n; break;
    default: r = n; g = 0; b = a; break;
  }
  const float m = l - n / 2.0f;
  return lv_color_make((uint8_t)((r + m) * 255.0f), (uint8_t)((g + m) * 255.0f),
                       (uint8_t)((b + m) * 255.0f));
}

Hsl lerpHsl(Hsl a, Hsl b, float t) {
  return {a.h + (b.h - a.h) * t, a.s + (b.s - a.s) * t, a.l + (b.l - a.l) * t};
}

/// Цвет дуги на доле u ∈ [0,1] градиента зоны (d → m при 0.55 → b).
lv_color_t gradColor(const Zone& z, float u) {
  float v = u;
  if (v < 0) v = 0;
  if (v > 1) v = 1;
  Hsl c = (v < 0.55f) ? lerpHsl(z.d, z.m, v / 0.55f) : lerpHsl(z.m, z.b, (v - 0.55f) / 0.45f);
  // Ярче, чем в макете: матрица панели темнее монитора, и шкала выглядела тусклой.
  // Тёмный конец поднимаем сильнее (+12 % светлоты), светлый — меньше (до +4 %).
  c.l += 12.0f - 8.0f * v;
  c.s += 6.0f;
  if (c.l > 80.0f) c.l = 80.0f;
  if (c.s > 100.0f) c.s = 100.0f;
  return hslToRgb(c);
}

/// Угол доли шкалы, градусы (0° = восток, по часовой).
float angleOf(float f) { return A_START + A_SPAN * f; }

// ── Виджет одного дайяла ──

struct DialView {
  int tile = -1;                ///< номер тайла (страницы tileview), чьи данные показывает
  lv_obj_t* root = nullptr;
  lv_obj_t* ring = nullptr;     ///< lv_canvas 300×300: кольцо, отрисованное заранее
  lv_color_t* ringBuf = nullptr; ///< пиксели кольца (PSRAM, RGB565)
  uint32_t ringKey = 0;         ///< от чего зависит картинка кольца; 0 — не рисовалась
  lv_color_t* outIcoBuf = nullptr; ///< пиксели цветного значка погоды (PSRAM, RGB565)
  lv_obj_t* flame = nullptr;   ///< 🔥 при запросе тепла (скрыт без heat)
  lv_obj_t* big = nullptr;
  lv_obj_t* deg = nullptr;
  lv_obj_t* sub = nullptr;
  lv_obj_t* cur = nullptr;
  lv_obj_t* trend = nullptr;
  lv_obj_t* sideL = nullptr;
  lv_obj_t* sideR = nullptr;
  lv_obj_t* humV = nullptr;
  lv_obj_t* humS = nullptr;
  lv_obj_t* outV = nullptr;
  lv_obj_t* outIco = nullptr;
  lv_obj_t* boilIco = nullptr;
  lv_obj_t* boilS = nullptr;
  lv_obj_t* schedT = nullptr;
  lv_obj_t* schedV = nullptr;
  lv_obj_t* pmL = nullptr;
  lv_obj_t* pmR = nullptr;
  lv_obj_t* modes = nullptr;
  lv_obj_t* seg[3] = {nullptr, nullptr, nullptr};

  bool dragging = false;
  float lastTarget = -1000;
  float ringCur = -1000;  ///< значение метки, уже нарисованное на кольце
  int lastTrend = -1;
  int lastBoiler = -1;
  int lastHumSt = -2;  ///< влажность: -1 нет замера, 0 «не комфорт», 1 «комфорт»
  bool lastHeat = false;
  bool lastOff = false;  ///< нарисовано состояние «Выкл»
  bool lastSched = true;
  int lastOutIcon = -1;  ///< WxState значка погоды; -1 — ещё не рисовали
};

std::vector<DialView> g_views;
lv_timer_t* g_applyTimer = nullptr;
lv_timer_t* g_commitTimer = nullptr;  ///< отправка уставки после серии нажатий −/+

/// Данные, которые показывает дайял: текущий тайл — живая модель (её правит
/// пользователь), остальные — свои последние значения (binding держит их в tileDial).
const DialM& dialOf(const DialView& v) {
  const Model& m = g_model;
  if (!m.dialPerTile || v.tile == m.tile || v.tile < 0 || v.tile >= MaxDialTiles) return m.dial;
  return m.tileDial[v.tile];
}

/// Дайял текущего тайла (nullptr — текущий тайл не термостат).
DialView* currentView() {
  for (DialView& v : g_views)
    if (!g_model.dialPerTile || v.tile == g_model.tile) return &v;
  return nullptr;
}

// ── Таймер «правка уставки» ──
//
// Флаг editing — только для привязки: пока он стоит, уставку не перетираем
// значением из HA (эхо приходит позже нажатия). На вид дайяла он не влияет.

void applyTimerCb(lv_timer_t* t) {
  (void)t;
  g_applyTimer = nullptr;  // LVGL удалит таймер сам после счётчика повторов
  g_model.dial.editing = false;
}

void startApplyTimer() {
  if (g_applyTimer) {
    lv_timer_del(g_applyTimer);
    g_applyTimer = nullptr;
  }
  g_applyTimer = lv_timer_create(applyTimerCb, 1000, nullptr);
  lv_timer_set_repeat_count(g_applyTimer, 1);
}

// ── Отложенная отправка уставки ──
//
// Раньше каждый шаг ручки и каждое нажатие −/+ сразу уходили в HA (set_temperature):
// при перетаскивании это десятки команд, каждая возвращается эхом и снова
// перерисовывает экран. Теперь уставка уходит один раз: при отпускании ручки или
// через CommitDelayMs после последнего нажатия −/+.
constexpr uint32_t CommitDelayMs = 600;

void commitTimerCb(lv_timer_t*) {
  g_commitTimer = nullptr;  // одноразовый: LVGL удалит его сам
  binding::commitTarget();
}

void scheduleCommit() {
  if (g_commitTimer) lv_timer_del(g_commitTimer);
  g_commitTimer = lv_timer_create(commitTimerCb, CommitDelayMs, nullptr);
  lv_timer_set_repeat_count(g_commitTimer, 1);
}

// ── Отрисовка кольца в буфер ──
//
// Раньше кольцо (48 дуг с тригонометрией + свечение) рисовалось в LV_EVENT_DRAW_MAIN,
// то есть заново на КАЖДЫЙ кадр свайпа: тайл едет, весь его прямоугольник
// перерисовывается, и 48 масочных дуг съедали десятки миллисекунд.
// Теперь кольцо рисуется в canvas только при изменении уставки/текущей/heat/правки,
// а при прокрутке LVGL просто копирует готовые пиксели (прямой blit без альфы).
// Фон canvas — цвет экрана: дайял всегда лежит на theme::Bg, поэтому альфа не нужна
// (в LVGL 8 при LV_COLOR_DEPTH 16 ARGB-canvas не поддерживается).

constexpr int RING_PX = 300;  ///< сторона canvas

/// Выделяет буфер кольца в PSRAM (180 КБ), при неудаче — в общей куче LVGL.
lv_color_t* allocRingBuf() {
  const size_t bytes = LV_CANVAS_BUF_SIZE_TRUE_COLOR(RING_PX, RING_PX);
  void* p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p) p = lv_mem_alloc(bytes);
  return static_cast<lv_color_t*>(p);
}

/// Ключ кэша: любое изменение даёт другой ключ (бит 31 — «нарисовано»).
/// dragging влияет на картинку (грубее кольцо, крупнее ручка), поэтому тоже в ключе.
/// cur — не значение из модели, а то, что уже нарисовано (метка с мёртвой зоной).
uint32_t ringKeyOf(const DialM& d, bool dragging, float cur) {
  const uint32_t tgt = (uint32_t)lroundf(scaleFrac(d.target) * 255.0f);   // 8 бит
  const uint32_t curBits = (uint32_t)lroundf(scaleFrac(cur) * 1000.0f);   // 10 бит
  return 0x80000000u | tgt | (curBits << 8) | ((d.heat ? 1u : 0u) << 19) |
         ((dragging ? 1u : 0u) << 20) | ((d.off ? 1u : 0u) << 21);
}

// ── Подложка кольца: фон + свечение + серый трек ──
//
// От уставки она не зависит — только от heat. Раньше каждая перерисовка кольца
// заново рисовала 24 круга свечения и трек (≈25 вызовов lv_canvas_draw_* по PSRAM).
// Теперь подложка рисуется один раз на каждое значение heat, а дальше копируется
// memcpy в буфер canvas; поверх рисуются только дуга, ручка и метка.
lv_color_t* g_base[2] = {nullptr, nullptr};  ///< [0] без свечения, [1] со свечением (PSRAM)

/// Скруглённый торец дуги (linecap: round в макете). Координаты — внутри canvas.
void drawCap(lv_obj_t* cv, float deg, lv_color_t color) {
  const float a = deg * (float)M_PI / 180.0f;
  const lv_coord_t x = (lv_coord_t)lroundf(RING_C + RING_R * cosf(a));
  const lv_coord_t y = (lv_coord_t)lroundf(RING_C + RING_R * sinf(a));
  const lv_coord_t r = (lv_coord_t)(ARC_W / 2);
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = color;
  d.bg_opa = LV_OPA_COVER;
  d.radius = LV_RADIUS_CIRCLE;
  lv_canvas_draw_rect(cv, x - r, y - r, 2 * r + 1, 2 * r + 1, &d);
}

/// Полная перерисовка кольца в canvas.
void renderRing(DialView& v, const DialM& dm) {
  lv_obj_t* cv = v.ring;
  const lv_coord_t cx = (lv_coord_t)RING_C;
  const lv_coord_t cy = (lv_coord_t)RING_C;
  // В LVGL radius дуги — ВНЕШНИЙ край, толщина идёт внутрь. В SVG r=118 — середина
  // штриха. Без поправки полоса лежала на 100…118, а торцы, ручка и треугольник
  // (они считаются от середины 118) съезжали наружу на полтолщины.
  const lv_coord_t R = (lv_coord_t)(RING_R + ARC_W / 2);

  const float f = scaleFrac(dm.target);
  const Zone& z = kZones[zoneIdx(dm.target)];
  const size_t ringBytes = LV_CANVAS_BUF_SIZE_TRUE_COLOR(RING_PX, RING_PX);
  lv_color_t*& base = g_base[dm.heat ? 1 : 0];

  if (base) {
    memcpy(v.ringBuf, base, ringBytes);  // готовая подложка: фон + свечение + трек
  } else {
  lv_canvas_fill_bg(cv, lv_color_hex(theme::Bg), LV_OPA_COVER);

  // 1. Оранжевое свечение за диском при запросе тепла (.heat .glow):
  //    радиальный спад ≈ radial-gradient(circle, rgba(224,138,0,.26), transparent 70%)
  if (dm.heat) {
    //    Раньше: 15 вложенных слоёв по 5/255. На 16-битном экране (RGB565) прибавка
    //    ~2 % к тёмному фону теряется при округлении каналов — свечения почти не было.
    //    Теперь каждое кольцо НЕПРОЗРАЧНОЕ, его цвет заранее смешан с фоном:
    //    доля оранжевого растёт от 0 на краю (под внутренним краем дуги) до kPeak в центре.
    constexpr int kLayers = 24;
    constexpr int kOuter = (int)(RING_R - ARC_W / 2) - 4;  // чуть внутри дуги
    constexpr float kPeak = 0.38f;                         // макет .26 — на панели ярче
    const lv_color_t bg = lv_color_hex(theme::Bg);
    const lv_color_t org = lv_color_hex(theme::Orange);
    for (int gi = 0; gi < kLayers; gi++) {
      const float t = (float)(gi + 1) / kLayers;  // 0 — край, 1 — центр
      lv_draw_rect_dsc_t d;
      lv_draw_rect_dsc_init(&d);
      // плавнее к краю: t² (без резкой границы круга)
      d.bg_color = lv_color_mix(org, bg, (lv_opa_t)lroundf(255.0f * kPeak * t * t));
      d.bg_opa = LV_OPA_COVER;
      d.radius = LV_RADIUS_CIRCLE;
      const lv_coord_t gr = (lv_coord_t)(kOuter - gi * kOuter / kLayers);
      lv_canvas_draw_rect(cv, cx - gr, cy - gr, 2 * gr + 1, 2 * gr + 1, &d);
    }
  }

  // 2. Серый трек на весь размах шкалы
  {
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.color = lv_color_hex(theme::Track);
    d.width = (lv_coord_t)ARC_W;
    d.rounded = true;
    lv_canvas_draw_arc(cv, cx, cy, R, (int32_t)A_START, (int32_t)(A_START + A_SPAN), &d);
  }
  // Запомнить подложку (один раз на значение heat). Нет PSRAM — рисуем каждый раз, как раньше.
  base = static_cast<lv_color_t*>(heap_caps_malloc(ringBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (base) memcpy(base, v.ringBuf, ringBytes);
  }

  // 3. Цветная дуга до уставки — линейный градиент как в SVG:
  //    ось от точки начала дуги до точки конца заливки (хорда),
  //    цвет сегмента — проекция его середины на эту ось.
  //    Пока палец держит ручку, сегментов втрое меньше (ручка тянется с частыми
  //    перерисовками): разница скрыта под пальцем, после отпускания — полная дуга.
  //    Выключен — ни дуги, ни ручки: уставки нет (как у Beok в «Выкл»),
  //    остаётся серый трек и метка текущей температуры.
  const int segs = v.dragging ? ARC_SEGS_DRAG : ARC_SEGS;
  const float gradSpan = (f < MIN_GRAD) ? MIN_GRAD : f;
  if (!dm.off && f > 0.0005f) {
    const float a0 = angleOf(0) * (float)M_PI / 180.0f;
    const float a1 = angleOf(gradSpan) * (float)M_PI / 180.0f;
    const float qx0 = RING_R * cosf(a0), qy0 = RING_R * sinf(a0);
    const float qx1 = RING_R * cosf(a1), qy1 = RING_R * sinf(a1);
    const float gx = qx1 - qx0, gy = qy1 - qy0;
    const float gLen2 = gx * gx + gy * gy;
    for (int i = 0; i < segs; i++) {
      const float u0 = f * (float)i / segs;
      const float u1 = f * (float)(i + 1) / segs;
      const float am = angleOf((u0 + u1) * 0.5f) * (float)M_PI / 180.0f;
      const float px = RING_R * cosf(am) - qx0;
      const float py = RING_R * sinf(am) - qy0;
      const float t = (gLen2 > 0.001f) ? (px * gx + py * gy) / gLen2 : 0.0f;
      lv_draw_arc_dsc_t d;
      lv_draw_arc_dsc_init(&d);
      d.color = gradColor(z, t);
      d.width = (lv_coord_t)ARC_W;
      d.rounded = false;
      // +1° перекрытие — без щелей между сегментами
      lv_canvas_draw_arc(cv, cx, cy, R, (int32_t)(A_START + A_SPAN * u0),
                         (int32_t)(A_START + A_SPAN * u1 + 1.0f), &d);
    }
    drawCap(cv, A_START, gradColor(z, 0));
    drawCap(cv, angleOf(f), gradColor(z, 1));
  }

  // 4. Ручка уставки (крупнее, пока палец её держит)
  if (!dm.off) {
    const float a = angleOf(f) * (float)M_PI / 180.0f;
    const lv_coord_t kx = (lv_coord_t)lroundf(cx + RING_R * cosf(a));
    const lv_coord_t ky = (lv_coord_t)lroundf(cy + RING_R * sinf(a));
    const lv_coord_t r = v.dragging ? 15 : 12;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(theme::Ink);
    d.bg_opa = LV_OPA_COVER;
    d.radius = LV_RADIUS_CIRCLE;
    d.border_color = gradColor(z, 0.55f);
    d.border_width = v.dragging ? 5 : 4;
    d.border_opa = LV_OPA_COVER;
    lv_canvas_draw_rect(cv, kx - r, ky - r, 2 * r + 1, 2 * r + 1, &d);
  }

  // 5. Треугольная метка текущей температуры снаружи шкалы
  {
    const float a = angleOf(scaleFrac(v.ringCur)) * (float)M_PI / 180.0f;
    const float dx = cosf(a), dy = sinf(a);  // наружу
    const float px = -dy, py = dx;           // перпендикуляр
    auto pt = [&](float rad, float side) {
      lv_point_t p;
      p.x = (lv_coord_t)lroundf(cx + rad * dx + side * px);
      p.y = (lv_coord_t)lroundf(cy + rad * dy + side * py);
      return p;
    };
    const lv_point_t pts[3] = {pt(RING_R + 13, 0), pt(RING_R + 25, 8), pt(RING_R + 25, -8)};
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(dm.heat ? theme::Orange : theme::Muted);
    d.bg_opa = LV_OPA_COVER;
    lv_canvas_draw_polygon(cv, pts, 3, &d);
  }
  lv_obj_invalidate(cv);  // подложку скопировали memcpy мимо LVGL — сообщить о новых пикселях
}

// ── Синхронизация с моделью ──

void syncOne(DialView& v);

// ── Ввод: тап и перетаскивание по дуге ──

/// Точка касания -> уставка; false — палец вне дуги.
bool pointToTarget(lv_obj_t* ring, float& out) {
  lv_indev_t* indev = lv_indev_get_act();
  if (!indev) return false;
  lv_point_t p;
  lv_indev_get_point(indev, &p);
  lv_area_t co;
  lv_obj_get_coords(ring, &co);
  const float dx = (float)(p.x - (co.x1 + (lv_coord_t)RING_C));
  const float dy = (float)(p.y - (co.y1 + (lv_coord_t)RING_C));
  const float dist = sqrtf(dx * dx + dy * dy);
  if (dist < 70 || dist > 150) return false;

  float ang = atan2f(dy, dx) * 180.0f / (float)M_PI;
  if (ang < 0) ang += 360.0f;
  float d = ang - A_START;
  if (d < 0) d += 360.0f;
  // Ниша между 405° и 135°: ближе к концу шкалы — в конец, иначе — в начало
  if (d > A_SPAN) d = (d < A_SPAN + 45.0f) ? A_SPAN : 0.0f;

  float t = T_MIN + (d / A_SPAN) * (T_MAX - T_MIN);
  t = roundf(t * 2.0f) / 2.0f;  // снап к 0.5 °C
  out = t;
  return true;
}

/// Расстояние захвата ручки, px: палец ≈ 10 мм, ручка на экране ≈ 30 px.
constexpr float KNOB_GRAB_PX = 36.0f;

/// Касание началось на ручке (а не где-то на дуге)? Только так начинается перетаскивание:
/// случайный свайп по дуге при листании страниц больше не меняет уставку.
bool pointOnKnob(lv_obj_t* ring) {
  lv_indev_t* indev = lv_indev_get_act();
  if (!indev) return false;
  lv_point_t p;
  lv_indev_get_point(indev, &p);
  lv_area_t co;
  lv_obj_get_coords(ring, &co);
  const float rad = angleOf(scaleFrac(g_model.dial.target)) * (float)M_PI / 180.0f;
  const float kx = co.x1 + RING_C + RING_R * cosf(rad);
  const float ky = co.y1 + RING_C + RING_R * sinf(rad);
  const float dx = (float)p.x - kx;
  const float dy = (float)p.y - ky;
  return dx * dx + dy * dy <= KNOB_GRAB_PX * KNOB_GRAB_PX;
}

/// Блокирует/возвращает горизонтальную прокрутку страниц (tileview) на время правки дуги.
/// Иерархия: tileview → тайл → v.root → кольцо; сам tileview dial не знает.
void lockPageSwipe(const DialView& v, bool lock) {
  lv_obj_t* tileview = lv_obj_get_parent(lv_obj_get_parent(lv_obj_get_parent(v.ring)));
  if (!tileview) return;
  if (lock) lv_obj_clear_flag(tileview, LV_OBJ_FLAG_SCROLLABLE);
  else if (g_model.shade.smoothPages) lv_obj_add_flag(tileview, LV_OBJ_FLAG_SCROLLABLE);
  // В быстром режиме прокрутки нет вовсе (страницы переключает жест) — не включаем
}

void onRing(lv_event_t* e) {
  DialView* v = static_cast<DialView*>(lv_event_get_user_data(e));
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_PRESSED) {
    // Правится только дайял текущего тайла (его значения живые, у соседей — копия)
    if (g_model.dialPerTile && v->tile != g_model.tile) return;
    // Тянуть можно только за ручку. Тап по дуге в другом месте ничего не делает
    // (точная правка — кнопками −/+), а свайп по дуге листает страницы как обычно.
    if (g_model.dial.off) return;  // выключен: ручку не тянем
    if (!pointOnKnob(v->ring)) return;
    v->dragging = true;
    lockPageSwipe(*v, true);  // ручка схвачена: пока палец не отпущен, страницы не листаются
  } else if (code == LV_EVENT_PRESSING) {
    if (!v->dragging) return;
    float t;
    if (!pointToTarget(v->ring, t)) return;  // палец ушёл с дуги — уставку держим
    if (t == g_model.dial.target) return;
    // Палец проскочил нижнюю нишу шкалы: 35 ↔ 5 °C одним рывком — не принимаем
    if (fabsf(t - g_model.dial.target) > 8.0f) return;
    binding::onEditTarget(t);  // только модель: в HA/термостат уйдёт при отпускании
    syncOne(*v);
  } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
    if (!v->dragging) return;
    v->dragging = false;
    lockPageSwipe(*v, false);
    binding::commitTarget();  // одна команда на всё перетаскивание
    startApplyTimer();
    syncOne(*v);  // полная (не «черновая») дуга после отпускания
  }
}

/// Кнопка −/+ (user_data — шаг ×100, знак сохраняет направление).
void onStep(lv_event_t* e) {
  const float delta = (float)(intptr_t)lv_event_get_user_data(e) / 100.0f;
  binding::onStepTarget(delta);
  if (DialView* v = currentView()) syncOne(*v);
  scheduleCommit();  // серия нажатий −/+ — одна команда после паузы
  startApplyTimer();
}

/// Сегмент-кнопка режима (user_data — HvacMode).
void onMode(lv_event_t* e) {
  binding::onEditMode(static_cast<HvacMode>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e))));
  if (DialView* v = currentView()) syncOne(*v);
}

/// Тап по блоку погоды — экран «Погода».
/// Тап по «котёл» — окно «Отопление» (макет, сцена 12).
void onBoilerTap(lv_event_t*) {
  g_model.overlay = Overlay::Heating;
  touch();
}

void onWeatherTap(lv_event_t*) {
  wxscreen::open();
}

// ── Сборка ──

/// Иконка блока боковой колонки: по центру сверху.
lv_obj_t* blkIcon(lv_obj_t* b, uint32_t cp) {
  lv_obj_t* i = icons::create(b, cp, FONT_ICO);
  lv_obj_set_style_text_color(i, lv_color_hex(theme::Muted), 0);
  lv_obj_align(i, LV_ALIGN_TOP_MID, 0, 0);
  return i;
}

/// Значение блока: по центру под иконкой (FONT_M; в левой колонке — FONT_L).
lv_obj_t* blkValue(lv_obj_t* b, int y, const lv_font_t* font = FONT_M) {
  lv_obj_t* l = util::label(b, font, theme::Ink);
  lv_obj_set_width(l, 84);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
  return l;
}

/// Подпись блока: FONT_S внизу блока.
lv_obj_t* blkSmall(lv_obj_t* b, uint32_t color) {
  lv_obj_t* l = util::label(b, FONT_S, color);
  lv_obj_set_width(l, 84);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -2);
  return l;
}

/// Цветной значок погоды: canvas WX_ICON×WX_ICON с буфером в PSRAM, по центру сверху.
/// Многоцветный значок одним глифом шрифта не нарисовать — рисуем фигурами (UiWeather).
lv_obj_t* blkWeather(lv_obj_t* b, lv_color_t** bufOut) {
  lv_obj_t* cv = lv_canvas_create(b);
  const size_t bytes = LV_CANVAS_BUF_SIZE_TRUE_COLOR(WX_ICON, WX_ICON);
  void* p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p) p = lv_mem_alloc(bytes);
  *bufOut = static_cast<lv_color_t*>(p);
  if (p) lv_canvas_set_buffer(cv, p, WX_ICON, WX_ICON, LV_IMG_CF_TRUE_COLOR);
  lv_obj_clear_flag(cv, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_align(cv, LV_ALIGN_TOP_MID, 0, 0);
  return cv;
}

void buildSides(DialView& v) {
  // Левая колонка: влажность и улица
  v.sideL = util::box(v.root, 84, SIDE_L_H, 6, SIDE_Y);
  lv_obj_t* b1 = util::box(v.sideL, 84, HUM_H, 0, 0);
  blkIcon(b1, icons::Drop);
  v.humV = blkValue(b1, HUM_V_Y, FONT_L);
  v.humS = blkSmall(b1, theme::Green);

  // Значок погоды: цветной, без подписи «улица» — под значком цифра.
  // Тап по блоку открывает экран «Погода».
  lv_obj_t* b2 = util::box(v.sideL, 84, WX_H, 0, WX_Y);
  lv_obj_add_flag(b2, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(b2, onWeatherTap, LV_EVENT_CLICKED, nullptr);
  v.outIco = blkWeather(b2, &v.outIcoBuf);
  v.outV = blkValue(b2, 0, FONT_L);
  lv_obj_align(v.outV, LV_ALIGN_BOTTOM_MID, 0, -2);  // цифра внизу, без наложения на значок

  // Правая колонка: котёл и расписание
  v.sideR = util::box(v.root, 84, SIDE_H + (BOIL_H - BLK_H), W - 6 - 84, SIDE_Y);  // карточка котла выше блока
  lv_obj_t* b3 = util::box(v.sideR, 84, BLK_H, 0, 0);
  // «Котёл» — кнопка-карточка (.blk.tap: фон card, радиус 12, отступ 8 сверху):
  // иконка, «котёл» (dim), состояние (цвет по состоянию). Раньше обе подписи
  // выравнивались к низу блока и печатались друг поверх друга.
  lv_obj_set_style_bg_color(b3, lv_color_hex(theme::Card), 0);
  lv_obj_set_style_bg_opa(b3, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(b3, 12, 0);
  lv_obj_set_height(b3, BOIL_H);
  lv_obj_add_flag(b3, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(b3, onBoilerTap, LV_EVENT_CLICKED, nullptr);
  v.boilIco = blkIcon(b3, icons::Boiler);
  lv_obj_set_y(v.boilIco, 8);
  lv_obj_t* t3 = blkSmall(b3, theme::Dim);
  lv_label_set_text(t3, "котёл");
  lv_obj_align(t3, LV_ALIGN_TOP_MID, 0, 34);
  v.boilS = blkSmall(b3, theme::Orange);
  lv_obj_align(v.boilS, LV_ALIGN_TOP_MID, 0, 52);

  // Расписание, как в макете: иконка, «до 22:00» (dim), ниже значение
  lv_obj_t* b4 = util::box(v.sideR, 84, BLK_H, 0, BLK2_Y + (BOIL_H - BLK_H));
  blkIcon(b4, icons::Clock);
  v.schedT = blkSmall(b4, theme::Dim);
  lv_obj_align(v.schedT, LV_ALIGN_TOP_MID, 0, 26);
  v.schedV = blkValue(b4, 44);
}

void buildCenter(DialView& v) {
  // Центр: как в макете — 🔥 (без текста) при heat, крупная уставка + °C, текущая температура + тренд.
  v.flame = icons::create(v.root, icons::Flame, FONT_ICO);
  lv_obj_set_style_text_color(v.flame, lv_color_hex(theme::Orange), 0);
  lv_obj_set_pos(v.flame, (W - 24) / 2, DEMAND_Y);
  lv_obj_add_flag(v.flame, LV_OBJ_FLAG_HIDDEN);

  v.big = util::label(v.root, FONT_XL, theme::Ink, "0.0");
  v.deg = util::label(v.root, FONT_L, theme::Muted, "°C");

  // Текущая температура + тренд, группа отцентрована
  v.sub = util::box(v.root, W, 32, 0, SUB_Y);
  lv_obj_set_flex_flow(v.sub, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(v.sub, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(v.sub, 6, 0);
  lv_obj_t* ti = icons::create(v.sub, icons::Therm, FONT_ICO);
  lv_obj_set_style_text_color(ti, lv_color_hex(theme::Muted), 0);
  v.cur = util::label(v.sub, FONT_L, theme::Ink, "--.-°");
  v.trend = util::label(v.sub, FONT_L, theme::Orange, "");
  lv_obj_add_flag(v.trend, LV_OBJ_FLAG_HIDDEN);
}

void buildPm(DialView& v) {
  v.pmL = lv_btn_create(v.root);
  lv_obj_set_size(v.pmL, 56, 56);
  lv_obj_set_pos(v.pmL, 120, PM_Y);
  lv_obj_set_style_radius(v.pmL, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(v.pmL, lv_color_hex(theme::Card2), 0);
  lv_obj_t* lm = util::label(v.pmL, FONT_L, theme::Ink, "−");
  lv_obj_center(lm);
  lv_obj_add_event_cb(v.pmL, onStep, LV_EVENT_CLICKED,
                      reinterpret_cast<void*>(static_cast<intptr_t>(-50)));

  v.pmR = lv_btn_create(v.root);
  lv_obj_set_size(v.pmR, 56, 56);
  lv_obj_set_pos(v.pmR, 304, PM_Y);
  lv_obj_set_style_radius(v.pmR, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(v.pmR, lv_color_hex(theme::Card2), 0);
  lv_obj_t* lp = util::label(v.pmR, FONT_L, theme::Ink, "+");
  lv_obj_center(lp);
  lv_obj_add_event_cb(v.pmR, onStep, LV_EVENT_CLICKED,
                      reinterpret_cast<void*>(static_cast<intptr_t>(50)));
}

void buildModes(DialView& v) {
  v.modes = util::box(v.root, W, MODES_H, 0, MODES_Y);
  lv_obj_t* seg = util::box(v.modes, SEG_W, 56, SEG_X, (MODES_H - 56) / 2);
  lv_obj_set_style_bg_color(seg, lv_color_hex(theme::Card), 0);
  lv_obj_set_style_bg_opa(seg, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(seg, 14, 0);

  static const char* const kNames[3] = {"Ручной", "Авто", "Эко"};
  for (int i = 0; i < 3; i++) {
    lv_obj_t* b = lv_btn_create(seg);
    lv_obj_set_size(b, 104, 48);
    lv_obj_set_pos(b, 4 + i * (104 + 4), 4);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CHECKABLE);
    lv_obj_set_style_radius(b, 11, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(theme::Accent), LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_CHECKED);
    lv_obj_t* l = util::label(b, FONT_S, theme::Muted, kNames[i]);
    lv_obj_set_style_text_color(l, lv_color_hex(theme::Ink), LV_STATE_CHECKED);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, onMode, LV_EVENT_CLICKED,
                        reinterpret_cast<void*>(static_cast<intptr_t>(i)));
    v.seg[i] = b;
  }
}

DialView* build(lv_obj_t* parent, int tile) {
  // Адреса DialView уходят в user_data событий: вектор не должен перевыделяться.
  // Раньше резерв был на 4 дайяла при 6 возможных тайлах — 5-й «уводил» адреса.
  if (g_views.empty()) g_views.reserve(MaxDialTiles);
  if (g_views.size() >= (size_t)MaxDialTiles) return nullptr;
  g_views.push_back(DialView());
  DialView& v = g_views.back();
  v.tile = tile;

  v.root = util::box(parent, W, BODY_H, 0, 0);

  // Кольцо: canvas с готовой картинкой; клики только по дуге принимает pointToTarget()
  v.ringBuf = allocRingBuf();
  v.ring = lv_canvas_create(v.root);
  if (v.ringBuf) {
    lv_canvas_set_buffer(v.ring, v.ringBuf, RING_PX, RING_PX, LV_IMG_CF_TRUE_COLOR);
    lv_canvas_fill_bg(v.ring, lv_color_hex(theme::Bg), LV_OPA_COVER);
  }
  lv_obj_set_pos(v.ring, RING_X, 0);
  lv_obj_clear_flag(v.ring, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(v.ring, LV_OBJ_FLAG_ADV_HITTEST);  // у img он по умолчанию включён
  lv_obj_add_flag(v.ring, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(v.ring, onRing, LV_EVENT_PRESSED, &v);
  lv_obj_add_event_cb(v.ring, onRing, LV_EVENT_PRESSING, &v);
  lv_obj_add_event_cb(v.ring, onRing, LV_EVENT_RELEASED, &v);
  lv_obj_add_event_cb(v.ring, onRing, LV_EVENT_PRESS_LOST, &v);

  buildCenter(v);
  buildSides(v);
  buildPm(v);
  buildModes(v);
  return &v;
}

void syncOne(DialView& v) {
  if (!v.root) return;
  const DialM& dm = dialOf(v);
  char buf[40];

  const int zi = zoneIdx(dm.target);
  const lv_color_t zColor = gradColor(kZones[zi], 1.0f);

  // Выключен: вместо уставки «Выкл» (крупный шрифт — только цифры, поэтому FONT_L),
  // −/+ приглушены. Как Beok в «Выкл»: уставки нет, экран ничего не меняет.
  if (dm.off != v.lastOff) {
    v.lastOff = dm.off;
    const lv_opa_t pmOpa = dm.off ? LV_OPA_40 : LV_OPA_COVER;
    if (v.pmL) lv_obj_set_style_opa(v.pmL, pmOpa, 0);
    if (v.pmR) lv_obj_set_style_opa(v.pmR, pmOpa, 0);
    if (dm.off) {
      lv_obj_set_style_text_font(v.big, FONT_L, 0);
      lv_obj_set_style_text_color(v.big, lv_color_hex(theme::Muted), 0);
      util::setText(v.big, "Выкл");
      lv_obj_add_flag(v.deg, LV_OBJ_FLAG_HIDDEN);
      lv_obj_update_layout(v.big);
      lv_obj_set_pos(v.big, (W - lv_obj_get_width(v.big)) / 2, DEG_Y);
    } else {
      lv_obj_set_style_text_font(v.big, FONT_XL, 0);
      lv_obj_clear_flag(v.deg, LV_OBJ_FLAG_HIDDEN);
      v.lastTarget = -1000;  // уставку ниже нарисовать заново
    }
  }

  // Уставка: крупное число + °C, базовые линии совмещены; центр по ширине.
  // Ширина глифа — до отрисовки, поэтому сначала layout, потом измеряем.
  if (!dm.off && dm.target != v.lastTarget) {
    snprintf(buf, sizeof(buf), "%.1f", dm.target);
    util::setText(v.big, buf);
    lv_obj_update_layout(v.big);  // ширину глифов узнаём только после layout
    const lv_coord_t bw = lv_obj_get_width(v.big);
    const lv_coord_t dw = lv_obj_get_width(v.deg);
    const lv_coord_t bx = (W - bw - 2 - dw) / 2;
    lv_obj_set_pos(v.big, bx, BIG_Y);
    lv_obj_set_pos(v.deg, bx + bw + 2, DEG_Y);
    lv_obj_set_y(v.sub, SUB_Y);
    lv_obj_set_style_text_color(v.big, zColor, 0);
  }

  // 🔥 при запросе тепла (как свечение — только вместе с heat)
  if (dm.heat != v.lastHeat) {
    v.lastHeat = dm.heat;
    if (dm.heat) lv_obj_clear_flag(v.flame, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(v.flame, LV_OBJ_FLAG_HIDDEN);
  }

  // Текущая температура и тренд
  snprintf(buf, sizeof(buf), "%.1f°", (double)dm.current);
  util::setText(v.cur, buf);
  const int trend = static_cast<int>(dm.trend);
  if (trend != v.lastTrend) {
    v.lastTrend = trend;
    if (dm.trend == Trend::None) {
      lv_obj_add_flag(v.trend, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_clear_flag(v.trend, LV_OBJ_FLAG_HIDDEN);
      lv_label_set_text(v.trend, dm.trend == Trend::Up ? "↑" : "↓");
      lv_obj_set_style_text_color(
          v.trend, lv_color_hex(dm.trend == Trend::Up ? theme::Orange : theme::Blue), 0);
    }
  }

  // Левая колонка: влажность и улица
  if ((int)dm.outIcon != v.lastOutIcon) {
    v.lastOutIcon = (int)dm.outIcon;
    weather::draw(v.outIco, dm.outIcon, WX_ICON);
  }
  // Значение, состояние и цвет подписи влажности — по кэшу: иначе каждый sync
  // (до 3 раз/с) заново красит подпись, и она «мельтешит».
  const int humSt = !dm.humidityValid ? -1 : (dm.comfort ? 1 : 0);
  if (humSt != v.lastHumSt) {
    v.lastHumSt = humSt;
    if (humSt >= 0) {
      lv_obj_clear_flag(v.humS, LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_style_text_color(v.humS, lv_color_hex(dm.comfort ? theme::Green : theme::Orange),
                                  0);
    } else {
      lv_obj_add_flag(v.humS, LV_OBJ_FLAG_HIDDEN);
    }
  }
  if (dm.humidityValid) {
    snprintf(buf, sizeof(buf), "%.0f%%", (double)dm.humidity);
    util::setText(v.humV, buf);
    // Комфорт 40…60 %: ниже — сухо, выше — влажно
    util::setText(v.humS, dm.comfort ? "комфорт" : (dm.humidity < 40.0f ? "сухо" : "влажно"));
  } else {
    util::setText(v.humV, "—");  // замера нет (климат HA своего датчика влажности не отдаёт)
  }
  if (dm.outdoorValid) {
    if (dm.outdoor < 0)
      snprintf(buf, sizeof(buf), "−%.0f°", (double)fabsf(dm.outdoor));
    else
      snprintf(buf, sizeof(buf), "%.0f°", (double)dm.outdoor);
    util::setText(v.outV, buf);
  } else {
    util::setText(v.outV, "—");  // прочерк: данных с улицы нет
  }

  // Правая колонка: котёл и расписание
  const int bs = static_cast<int>(dm.boiler);
  if (bs != v.lastBoiler) {
    v.lastBoiler = bs;
    const bool heating = (dm.boiler == Boiler::On || dm.boiler == Boiler::Other);
    lv_obj_set_style_text_color(v.boilIco, lv_color_hex(heating ? theme::Orange : theme::Muted),
                                0);
    const char* txt = "выкл";
    uint32_t col = theme::Dim;
    switch (dm.boiler) {
      case Boiler::On:
      case Boiler::Other:
        txt = "греет";
        col = theme::Orange;
        break;
      case Boiler::Off:
        txt = "выкл";
        col = theme::Dim;
        break;
      case Boiler::Na:
        txt = "нет связи";
        col = theme::Dim;
        break;
    }
    lv_label_set_text(v.boilS, txt);
    lv_obj_set_style_text_color(v.boilS, lv_color_hex(col), 0);
  }
  if (dm.showSched != v.lastSched) {
    v.lastSched = dm.showSched;
    if (dm.showSched) {
      lv_obj_clear_flag(v.schedT, LV_OBJ_FLAG_HIDDEN);
      lv_obj_clear_flag(v.schedV, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(v.schedT, LV_OBJ_FLAG_HIDDEN);
      lv_obj_add_flag(v.schedV, LV_OBJ_FLAG_HIDDEN);
    }
  }
  if (dm.showSched) {
    util::setText(v.schedT, dm.schedTo);
    snprintf(buf, sizeof(buf), "%.1f°", (double)dm.schedTemp);
    util::setText(v.schedV, buf);
  }

  // Режим — единственный активный сегмент (режимы видны всегда, правка их не прячет)
  for (int i = 0; i < 3; i++) {
    if (!v.seg[i]) continue;
    const bool on = !dm.off && ((int)dm.mode == i);  // выключен — ни один не выделен
    if (on != lv_obj_has_state(v.seg[i], LV_STATE_CHECKED)) {
      if (on) lv_obj_add_state(v.seg[i], LV_STATE_CHECKED);
      else lv_obj_clear_state(v.seg[i], LV_STATE_CHECKED);
    }
  }

  // Кольцо перерисовывается только когда изменилось то, от чего зависит картинка.
  // Метка текущей температуры идёт с мёртвой зоной 0,2 °C: шум SHT41 (±0,1 °C)
  // иначе перерисовывал бы canvas 300×300 (180 КБ) каждые два замера.
  v.lastTarget = dm.target;
  if (v.ringCur < -999.0f || fabsf(dm.current - v.ringCur) >= 0.2f) v.ringCur = dm.current;
  const uint32_t key = ringKeyOf(dm, v.dragging, v.ringCur);
  if (key != v.ringKey && v.ringBuf) {
    v.ringKey = key;
    renderRing(v, dm);
  }
}

}  // namespace

void create(lv_obj_t* parent, int tile) { build(parent, tile); }

bool dragging() {
  for (const DialView& v : g_views)
    if (v.dragging) return true;
  return false;
}

void sync() {
  // Каждый дайял — со своими данными; кольцо перерисовывается, только если
  // изменилось то, что на нём нарисовано (ringKey), поэтому соседи почти бесплатны.
  for (DialView& v : g_views) syncOne(v);
}

}  // namespace dial
}  // namespace ui
}  // namespace panel
