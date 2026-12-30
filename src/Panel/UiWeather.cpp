#include "UiWeather.h"

#include <math.h>
#include <string.h>

#include "UiTheme.h"

namespace panel {
namespace ui {
namespace weather {
namespace {

constexpr float PI = 3.14159265358979f;

// ── Трансформация группы: перевод (translate) и масштаб (scale) из SVG макета.
//    Юнит-пространство макета — 0…100 по обеим осям. ──

struct Tf {
  float ox, oy, sc;

  /// translate(ox, oy) + scale(sc); по умолчанию — без сдвига и масштаба.
  constexpr Tf(float x = 0, float y = 0, float s = 1) : ox(x), oy(y), sc(s) {}
};

/// Полотно: канва и коэффициент «юнит -> пиксель».
struct Pen {
  lv_obj_t* cv;
  float k;

  /// Юнит (положение или длина) -> пиксель канвы.
  lv_coord_t p(float u) const { return (lv_coord_t)lroundf(u * k); }
};

/// Положение по X в юнит-пространстве группы.
inline lv_coord_t gx(const Pen& p, const Tf& t, float u) { return p.p(t.ox + u * t.sc); }
/// Положение по Y.
inline lv_coord_t gy(const Pen& p, const Tf& t, float v) { return p.p(t.oy + v * t.sc); }

/// Прямоугольник (radius < 0 — скругление в круг).
void rect(const Pen& p, const Tf& t, float x, float y, float w, float h, float radius,
          lv_color_t c) {
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = c;
  d.bg_opa = LV_OPA_COVER;
  d.radius = (radius < 0) ? LV_RADIUS_CIRCLE : p.p(radius * t.sc);
  lv_coord_t pw = p.p(w * t.sc);
  lv_coord_t ph = p.p(h * t.sc);
  if (pw < 1) pw = 1;
  if (ph < 1) ph = 1;
  lv_canvas_draw_rect(p.cv, gx(p, t, x), gy(p, t, y), pw, ph, &d);
}

/// Круг заданного центра и радиуса.
void disc(const Pen& p, const Tf& t, float cx, float cy, float r, lv_color_t c) {
  rect(p, t, cx - r, cy - r, 2 * r, 2 * r, -1, c);
}

/// Отрезок с округлыми торцами.
void seg(const Pen& p, const Tf& t, float x1, float y1, float x2, float y2, float w,
         lv_color_t c) {
  const lv_point_t pts[2] = {{gx(p, t, x1), gy(p, t, y1)}, {gx(p, t, x2), gy(p, t, y2)}};
  lv_draw_line_dsc_t d;
  lv_draw_line_dsc_init(&d);
  d.color = c;
  d.width = p.p(w * t.sc);
  if (d.width < 1) d.width = 1;
  d.round_start = true;
  d.round_end = true;
  lv_canvas_draw_line(p.cv, pts, 2, &d);
}

/// Ломаная (для «завитков» ветра): xy — пары координат, n — число точек (≤ 10).
void polyline(const Pen& p, const Tf& t, const float* xy, int n, float w, lv_color_t c) {
  lv_point_t pts[10];
  for (int i = 0; i < n; i++) {
    pts[i].x = gx(p, t, xy[2 * i]);
    pts[i].y = gy(p, t, xy[2 * i + 1]);
  }
  lv_draw_line_dsc_t d;
  lv_draw_line_dsc_init(&d);
  d.color = c;
  d.width = p.p(w * t.sc);
  if (d.width < 1) d.width = 1;
  d.round_start = true;
  d.round_end = true;
  lv_canvas_draw_line(p.cv, pts, (uint32_t)n, &d);
}

/// Залитый многоугольник (треугольник капли).
void poly(const Pen& p, const Tf& t, const float* xy, int n, lv_color_t c) {
  lv_point_t pts[10];
  for (int i = 0; i < n; i++) {
    pts[i].x = gx(p, t, xy[2 * i]);
    pts[i].y = gy(p, t, xy[2 * i + 1]);
  }
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = c;
  d.bg_opa = LV_OPA_COVER;
  d.radius = 0;
  lv_canvas_draw_polygon(p.cv, pts, (uint32_t)n, &d);
}

// ── Элементы (один в один из docs/weather-icons.html) ──

/// Облако из трёх кругов и основания: сперва тень (+4 юнита вниз), затем свет.
/// Цвета задаются, чтобы тем же облаком рисовать «нет данных» (приглушённо).
void cloud(const Pen& p, const Tf& t, uint32_t shadeHex = theme::CloudShade,
           uint32_t mainHex = theme::CloudMain) {
  Tf sh = t;
  sh.oy += 4 * t.sc;
  const lv_color_t shade = lv_color_hex(shadeHex);
  const lv_color_t main = lv_color_hex(mainHex);
  disc(p, sh, 50, 55, 18, shade);
  disc(p, sh, 31, 63, 13, shade);
  disc(p, sh, 69, 63, 13, shade);
  rect(p, sh, 26, 59, 48, 17, 8.5f, shade);
  disc(p, t, 50, 51, 18, main);
  disc(p, t, 31, 59, 13, main);
  disc(p, t, 69, 59, 13, main);
  rect(p, t, 26, 55, 48, 17, 8.5f, main);
}

/// Солнце: диск + 8 лучей (от r=24 до r=32).
void sun(const Pen& p, const Tf& t) {
  const lv_color_t c = lv_color_hex(theme::Sun);
  for (int i = 0; i < 8; i++) {
    const float a = (float)i * 45.0f * PI / 180.0f;
    seg(p, t, 50 + 24 * cosf(a), 50 + 24 * sinf(a), 50 + 32 * cosf(a), 50 + 32 * sinf(a), 4.5f,
        c);
  }
  disc(p, t, 50, 50, 17, c);
}

/// Капля дождя: круг снизу + треугольник вверх.
void drop(const Pen& p, const Tf& t, lv_color_t c) {
  const float tri[6] = {50, 28, 37, 58, 63, 58};
  poly(p, t, tri, 3, c);
  disc(p, t, 50, 57, 14, c);
}

/// Снежинка: три луча через центр.
void flake(const Pen& p, const Tf& t, lv_color_t c) {
  seg(p, t, 50, 30, 50, 70, 4, c);
  seg(p, t, 33, 40, 67, 60, 4, c);
  seg(p, t, 67, 40, 33, 60, 4, c);
}

/// Туман: три горизонтальные полосы разной длины.
void fogLines(const Pen& p, const Tf& t, lv_color_t c) {
  seg(p, t, 20, 34, 80, 34, 6, c);
  seg(p, t, 30, 50, 88, 50, 6, c);
  seg(p, t, 18, 66, 74, 66, 6, c);
}

/// Ветер: три потока с завитком на конце.
void windLines(const Pen& p, const Tf& t, lv_color_t c) {
  const float w1[12] = {18, 38, 50, 38, 58, 36, 60, 31, 55, 29, 50, 32};
  const float w2[12] = {22, 58, 58, 58, 66, 60, 68, 55, 63, 52, 58, 54};
  const float w3[4] = {28, 76, 46, 76};
  polyline(p, t, w1, 6, 5, c);
  polyline(p, t, w2, 6, 5, c);
  polyline(p, t, w3, 2, 5, c);
}

}  // namespace

WxState fromHa(const char* state) {
  if (!state || !*state) return WxState::PartlyCloudy;
  if (!strcmp(state, "sunny")) return WxState::Sunny;
  if (!strcmp(state, "clear-night")) return WxState::Sunny;
  if (!strcmp(state, "partlycloudy")) return WxState::PartlyCloudy;
  if (!strcmp(state, "cloudy")) return WxState::Cloudy;
  if (!strcmp(state, "fog")) return WxState::Fog;
  if (!strcmp(state, "rainy") || !strcmp(state, "pouring")) return WxState::Rainy;
  if (!strcmp(state, "lightning") || !strcmp(state, "lightning-rainy")) return WxState::Rainy;
  if (!strcmp(state, "snowy") || !strcmp(state, "hail")) return WxState::Snowy;
  if (!strcmp(state, "snowy-rainy")) return WxState::SnowyRainy;
  if (!strcmp(state, "windy") || !strcmp(state, "windy-variant")) return WxState::Windy;
  return WxState::PartlyCloudy;
}

const char* name(WxState st) {
  switch (st) {
    case WxState::Sunny: return "Ясно";
    case WxState::PartlyCloudy: return "Переменно";
    case WxState::Cloudy: return "Облачно";
    case WxState::Rainy: return "Дождь";
    case WxState::Snowy: return "Снег";
    case WxState::SnowyRainy: return "Дождь со снегом";
    case WxState::Fog: return "Туман";
    case WxState::Windy: return "Ветер";
    case WxState::NoData: return "Нет данных";
  }
  return "Переменно";
}

void draw(lv_obj_t* canvas, WxState st, int size) {
  lv_canvas_fill_bg(canvas, lv_color_hex(theme::Bg), LV_OPA_COVER);
  if (size < 1) size = 40;
  const Pen p{canvas, (float)size / 100.0f};
  const Tf one;
  const lv_color_t rain = lv_color_hex(theme::Rain);
  const lv_color_t snow = lv_color_hex(theme::Snow);
  const lv_color_t mist = lv_color_hex(theme::Mist);

  switch (st) {
    case WxState::Sunny:
      sun(p, one);
      break;
    case WxState::PartlyCloudy:
      sun(p, Tf{2, -2, 0.64f});
      cloud(p, Tf{10, 3, 0.8f});
      break;
    case WxState::Cloudy:
      cloud(p, one);
      break;
    case WxState::Rainy:
      cloud(p, Tf{6, -14, 0.86f});
      drop(p, Tf{4, 46, 0.42f}, rain);
      drop(p, Tf{24, 50, 0.42f}, rain);
      drop(p, Tf{44, 46, 0.42f}, rain);
      break;
    case WxState::Snowy:
      cloud(p, Tf{6, -14, 0.86f});
      flake(p, Tf{6, 46, 0.36f}, snow);
      flake(p, Tf{28, 50, 0.36f}, snow);
      flake(p, Tf{50, 46, 0.36f}, snow);
      break;
    case WxState::SnowyRainy:
      cloud(p, Tf{6, -14, 0.86f});
      drop(p, Tf{10, 48, 0.36f}, rain);
      flake(p, Tf{34, 48, 0.36f}, snow);
      flake(p, Tf{56, 46, 0.32f}, snow);
      break;
    case WxState::Fog:
      fogLines(p, one, mist);
      break;
    case WxState::Windy:
      windLines(p, one, mist);
      break;
    case WxState::NoData:
      // Улица — не weather.* (просто датчик): нейтральное облако, без состояния
      cloud(p, one, theme::CloudMuteShade, theme::CloudMuteMain);
      break;
  }
}

}  // namespace weather
}  // namespace ui
}  // namespace panel
