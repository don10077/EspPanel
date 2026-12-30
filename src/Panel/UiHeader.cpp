#include "UiHeader.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "UiIcons.h"
#include "UiModel.h"
#include "UiTheme.h"

namespace panel {
namespace ui {
namespace header {

namespace {

constexpr int W = 480;   ///< ширина экрана
constexpr int H = 56;    ///< высота шапки (.hd макета)
constexpr uint32_t AlarmBtnBg = 0xA12E2E;  ///< «Скрыть»: чёрное 28% поверх красного

/// Полное представление шапки (расширяет возвращаемый View).
struct HView : View {
  bool security = false;           ///< шапка окна (Безопасность / Отопление)
  int kind = 0;                    ///< header::Kind
  lv_obj_t* clockBox = nullptr;    ///< часы+дата (в окне — только при тревоге)
  lv_obj_t* st = nullptr;          ///< левая группа: Wi-Fi + щит
  lv_obj_t* wifi = nullptr;
  lv_obj_t* shieldIco = nullptr;
  lv_obj_t* sw = nullptr;          ///< переключатель комнат
  lv_obj_t* prev = nullptr;
  lv_obj_t* pill = nullptr;
  lv_obj_t* pillTxt = nullptr;
  lv_obj_t* next = nullptr;
  lv_obj_t* title = nullptr;
  lv_obj_t* pillBox = nullptr;     ///< плашка «В норме»/«Протечка»
  lv_obj_t* pillIco = nullptr;
  lv_obj_t* pillLbl = nullptr;
  lv_obj_t* date = nullptr;
  lv_obj_t* alarmBox = nullptr;
  lv_obj_t* alarmIco = nullptr;
  lv_obj_t* alarmTxt = nullptr;

  int lastMinute = -1;             ///< кэш, чтобы не перезаписывать без изменений
  const char* lastAlarm = nullptr;
  bool alarmKnown = false;
  const char* lastPrev = nullptr;
  const char* lastRoom = nullptr;
  const char* lastNext = nullptr;
  bool prevKnown = false, roomKnown = false, nextKnown = false;
  int lastWifi = -1;
  int lastHa = -1;
  int lastPill = -1;
  const char* lastIco = nullptr;
};

HView g_main;
HView g_sec;
HView g_heat;

/// Русские названия дней и месяцев для строки «Ср 14 окт».
const char* const kDays[] = {"Вс", "Пн", "Вт", "Ср", "Чт", "Пт", "Сб"};
const char* const kMonths[] = {"янв", "фев", "мар", "апр", "мая", "июн",
                               "июл", "авг", "сен", "окт", "ноя", "дек"};

lv_obj_t* mkContainer(lv_obj_t* parent, int w, int h, int x, int y) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, w, h);
  lv_obj_set_pos(o, x, y);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

lv_obj_t* mkLabel(lv_obj_t* parent, const lv_font_t* font, uint32_t color, const char* text) {
  lv_obj_t* l = lv_label_create(parent);
  lv_label_set_text(l, text);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
  return l;
}

/// Ставит текст только если он отличается (не дёргает инвалидацию LVGL).
void setTextIf(lv_obj_t* label, const char* text) {
  if (!label) return;
  if (strcmp(lv_label_get_text(label), text) == 0) return;
  lv_label_set_text(label, text);
}

/// Блок «время + дата» справа (84 px, .tm макета).
void buildClock(HView& v) {
  lv_obj_t* box = mkContainer(v.root, 84, H, W - 14 - 84, 0);
  v.clockBox = box;
  v.time = mkLabel(box, FONT_L, theme::Ink, "--:--");
  lv_obj_align(v.time, LV_ALIGN_TOP_RIGHT, 0, 2);
  v.date = mkLabel(box, FONT_S, theme::Dim, "");
  lv_obj_align(v.date, LV_ALIGN_BOTTOM_RIGHT, 0, -4);
}

/// Красная полоса тревоги: иконка + текст + «Скрыть» (.hd.alarm макета).
void buildAlarm(HView& v) {
  v.alarmBox = mkContainer(v.root, 362, H, 14, 0);
  lv_obj_add_flag(v.alarmBox, LV_OBJ_FLAG_HIDDEN);

  v.alarmIco = icons::create(v.alarmBox, icons::Alert, FONT_ICO);
  lv_obj_set_style_text_color(v.alarmIco, lv_color_hex(theme::Ink), 0);
  lv_obj_align(v.alarmIco, LV_ALIGN_LEFT_MID, 0, 0);

  v.alarmTxt = mkLabel(v.alarmBox, FONT_M, theme::Ink, "");
  lv_label_set_long_mode(v.alarmTxt, LV_LABEL_LONG_DOT);
  lv_obj_set_size(v.alarmTxt, 240, 30);
  lv_obj_align(v.alarmTxt, LV_ALIGN_LEFT_MID, 32, 0);

  lv_obj_t* btn = lv_btn_create(v.alarmBox);
  lv_obj_set_size(btn, 80, 40);
  lv_obj_set_pos(btn, 282, 8);
  lv_obj_set_style_bg_color(btn, lv_color_hex(AlarmBtnBg), 0);
  lv_obj_set_style_radius(btn, 12, 0);
  lv_obj_t* bl = mkLabel(btn, FONT_S, theme::Ink, "Скрыть");
  lv_obj_center(bl);
  v.alarmHide = btn;
}

/// Левая группа главной шапки: Wi-Fi + щит-кнопка.
void buildStatusPart(HView& v) {
  v.st = mkContainer(v.root, 68, H, 14, 0);
  v.wifi = icons::create(v.st, icons::Wifi, FONT_ICO);
  lv_obj_set_style_text_color(v.wifi, lv_color_hex(theme::Green), 0);
  lv_obj_align(v.wifi, LV_ALIGN_LEFT_MID, 0, 0);

  v.shield = lv_btn_create(v.st);
  lv_obj_set_size(v.shield, 36, 36);
  lv_obj_set_pos(v.shield, 30, 10);
  lv_obj_set_style_bg_color(v.shield, lv_color_hex(theme::Card), 0);
  lv_obj_set_style_radius(v.shield, 11, 0);
  v.shieldIco = icons::create(v.shield, icons::Shield, FONT_ICO);
  lv_obj_set_style_text_color(v.shieldIco, lv_color_hex(theme::Green), 0);
  lv_obj_center(v.shieldIco);
}

/// Переключатель комнат: ‹ сосед | плашка текущей | сосед ›.
void buildRoomSwitch(HView& v) {
  v.sw = mkContainer(v.root, 290, H, 84, 0);
  lv_obj_set_flex_flow(v.sw, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(v.sw, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(v.sw, 6, 0);

  v.prev = mkLabel(v.sw, FONT_S, theme::Dim, "");
  lv_label_set_long_mode(v.prev, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(v.prev, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_width(v.prev, 10);
  lv_obj_set_flex_grow(v.prev, 1);

  lv_obj_t* pill = lv_obj_create(v.sw);
  lv_obj_remove_style_all(pill);
  lv_obj_set_size(pill, LV_SIZE_CONTENT, 36);
  lv_obj_set_style_bg_color(pill, lv_color_hex(theme::Card), 0);
  lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(pill, 12, 0);
  lv_obj_set_style_pad_hor(pill, 18, 0);
  lv_obj_clear_flag(pill, LV_OBJ_FLAG_SCROLLABLE);
  v.pill = pill;
  v.pillTxt = mkLabel(pill, FONT_M, theme::Ink, "");
  lv_obj_center(v.pillTxt);

  v.next = mkLabel(v.sw, FONT_S, theme::Dim, "");
  lv_label_set_long_mode(v.next, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(v.next, LV_TEXT_ALIGN_LEFT, 0);
  lv_obj_set_width(v.next, 10);
  lv_obj_set_flex_grow(v.next, 1);
}

/// Вариант «Безопасность»: ‹ + заголовок + плашка.
void buildSecurityPart(HView& v) {
  v.back = lv_btn_create(v.root);
  lv_obj_set_size(v.back, 44, 44);
  lv_obj_set_pos(v.back, 14, 6);
  lv_obj_set_style_bg_color(v.back, lv_color_hex(theme::Card), 0);
  lv_obj_set_style_radius(v.back, 12, 0);
  lv_obj_t* bi = icons::create(v.back, icons::ChevronLeft, FONT_ICO);
  lv_obj_set_style_text_color(bi, lv_color_hex(theme::Ink), 0);
  lv_obj_center(bi);

  v.title = mkLabel(v.root, FONT_M, theme::Ink, v.kind == Heating ? "Отопление" : "Безопасность");
  lv_obj_set_width(v.title, 210);
  lv_obj_align(v.title, LV_ALIGN_LEFT_MID, 70, 0);

  v.pillBox = mkContainer(v.root, 120, 30, 0, 0);
  lv_obj_set_size(v.pillBox, LV_SIZE_CONTENT, 30);
  lv_obj_set_style_pad_hor(v.pillBox, 12, 0);
  lv_obj_set_style_radius(v.pillBox, 15, 0);
  lv_obj_set_style_bg_opa(v.pillBox, LV_OPA_COVER, 0);  // подложка плашки (цвет — в syncContent)
  lv_obj_set_flex_flow(v.pillBox, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(v.pillBox, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(v.pillBox, 6, 0);
  lv_obj_clear_flag(v.pillBox, LV_OBJ_FLAG_SCROLLABLE);
  v.pillIco = icons::create(v.pillBox, icons::Check, FONT_ICO_S);
  v.pillLbl = mkLabel(v.pillBox, FONT_S, theme::Green, "В норме");
  lv_obj_align(v.pillBox, LV_ALIGN_RIGHT_MID, -14, 0);
}

/// Тревога или обычный режим шапки.
void syncMode(HView& v) {
  const Model& m = g_model;
  const char* alarm = m.header.alarm;
  if (v.alarmKnown && alarm == v.lastAlarm) return;
  v.alarmKnown = true;
  v.lastAlarm = alarm;
  const bool on = (alarm != nullptr);

  lv_obj_t* normal[4] = {v.st, v.sw, v.back, v.title};
  for (lv_obj_t* o : normal) {
    if (!o) continue;
    if (on) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
  }
  if (v.pillBox) {
    if (on) lv_obj_add_flag(v.pillBox, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(v.pillBox, LV_OBJ_FLAG_HIDDEN);
  }
  // В шапке окна часы только в режиме тревоги, иначе они наезжали на плашку
  if (v.security && v.clockBox) {
    if (on) lv_obj_clear_flag(v.clockBox, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(v.clockBox, LV_OBJ_FLAG_HIDDEN);
  }

  if (on) {
    lv_obj_clear_flag(v.alarmBox, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(v.root, lv_color_hex(theme::AlarmBg), 0);
    lv_obj_set_style_bg_opa(v.root, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(v.time, lv_color_hex(theme::Ink), 0);
    lv_obj_set_style_text_color(v.date, lv_color_hex(0xF2D7D7), 0);
    icons::set(v.alarmIco, m.header.alarmIcon ? m.header.alarmIcon : icons::Alert);
    setTextIf(v.alarmTxt, alarm);
  } else {
    lv_obj_add_flag(v.alarmBox, LV_OBJ_FLAG_HIDDEN);
    // Шапка «Безопасность» всегда непрозрачная (перекрывает главную)
    if (v.security) {
      lv_obj_set_style_bg_color(v.root, lv_color_hex(theme::Bg), 0);
      lv_obj_set_style_bg_opa(v.root, LV_OPA_COVER, 0);
    } else {
      lv_obj_set_style_bg_opa(v.root, LV_OPA_TRANSP, 0);
    }
    lv_obj_set_style_text_color(v.time, lv_color_hex(theme::Ink), 0);
    lv_obj_set_style_text_color(v.date, lv_color_hex(theme::Dim), 0);
  }
}

/// Содержимое обычной шапки: связь, комнаты, плашка «Безопасность».
void syncContent(HView& v) {
  const Model& m = g_model;
  if (m.header.alarm) return;  // в режиме тревоги контент скрыт

  if (v.wifi && (int)m.header.wifiOk != v.lastWifi) {
    v.lastWifi = m.header.wifiOk;
    icons::set(v.wifi, m.header.wifiOk ? icons::Wifi : icons::WifiOff);
    lv_obj_set_style_text_color(
        v.wifi, lv_color_hex(m.header.wifiOk ? theme::Green : theme::Orange), 0);
  }
  // Щит: нет HA — серый; протечка — красный; защита где-то выключена — оранжевый
  const int shieldSt = !m.header.haOk ? 0 : m.sec.pillLeak ? 3 : m.sec.protectOff ? 2 : 1;
  if (v.shieldIco && shieldSt != v.lastHa) {
    v.lastHa = shieldSt;
    static const uint32_t kCol[4] = {theme::Dim, theme::Green, theme::Orange, theme::Red};
    lv_obj_set_style_text_color(v.shieldIco, lv_color_hex(kCol[shieldSt]), 0);
  }

  // «‹ Сосед» / «Сосед ›» — глифы 0x2039/0x203A есть в font_ru_*
  static char s_prev[32], s_next[32];
  if (!v.prevKnown || m.header.prev != v.lastPrev) {
    v.prevKnown = true;
    v.lastPrev = m.header.prev;
    if (m.header.prev) snprintf(s_prev, sizeof(s_prev), "\xE2\x80\xB9 %s", m.header.prev);
    else s_prev[0] = '\0';
    setTextIf(v.prev, s_prev);
  }
  if (!v.nextKnown || m.header.next != v.lastNext) {
    v.nextKnown = true;
    v.lastNext = m.header.next;
    if (m.header.next) snprintf(s_next, sizeof(s_next), "%s \xE2\x80\xBA", m.header.next);
    else s_next[0] = '\0';
    setTextIf(v.next, s_next);
  }
  if (!v.roomKnown || m.header.room != v.lastRoom) {
    v.roomKnown = true;
    v.lastRoom = m.header.room;
    setTextIf(v.pillTxt, m.header.room ? m.header.room : "");
  }

  // Плашка окна. «Безопасность»: В норме / Защита отключена / Протечка (макет 9–11);
  // «Отопление»: Греет / Покой
  if (v.pillBox) {
    int st;
    if (v.kind == Heating) st = m.heat.anyHeat ? 3 : 4;
    else st = m.sec.pillLeak ? 2 : m.sec.protectOff ? 1 : 0;
    if (st != v.lastPill) {
      v.lastPill = st;
      struct P { uint32_t bg, fg, ico; const char* txt; };
      static const P kPill[5] = {
          {0x1C2B25, theme::Green, icons::Check, "В норме"},
          {0x2D2416, theme::Orange, icons::Shield, "Защита отключена"},
          {0x3A1B1F, theme::Red, icons::Warn, "Протечка"},
          {0x2D2416, theme::Orange, icons::Flame, "Греет"},
          {0x232A38, theme::Dim, icons::Flame, "Покой"},
      };
      const P& p = kPill[st];
      lv_obj_set_style_bg_color(v.pillBox, lv_color_hex(p.bg), 0);
      icons::set(v.pillIco, p.ico);
      lv_obj_set_style_text_color(v.pillIco, lv_color_hex(p.fg), 0);
      setTextIf(v.pillLbl, p.txt);
      lv_obj_set_style_text_color(v.pillLbl, lv_color_hex(p.fg), 0);
    }
  }
}

/// Часы и дата: обновляются только при смене минуты.
void syncClock(HView& v) {
  time_t now = time(nullptr);
  struct tm t;
  localtime_r(&now, &t);
  if (t.tm_year + 1900 < 2024) return;
  if (t.tm_min == v.lastMinute) return;
  v.lastMinute = t.tm_min;
  char b[8];
  snprintf(b, sizeof(b), "%02d:%02d", t.tm_hour, t.tm_min);
  setTextIf(v.time, b);
  // Кириллица — 2 байта на букву: «Ср 14 окт» = 14 байт, в b[8] месяц обрезался
  char d[24];
  snprintf(d, sizeof(d), "%s %d %s", kDays[t.tm_wday], t.tm_mday, kMonths[t.tm_mon]);
  setTextIf(v.date, d);
}

void syncOne(HView& v) {
  if (!v.root) return;
  syncMode(v);
  syncContent(v);
  syncClock(v);
}

}  // namespace

View create(lv_obj_t* parent, int kind) {
  HView v;
  v.kind = kind;
  v.security = (kind != Main);
  v.root = mkContainer(parent, W, H, 0, 0);
  v.gesture = v.root;

  buildClock(v);
  buildAlarm(v);
  if (v.security) {
    buildSecurityPart(v);
    lv_obj_add_flag(v.clockBox, LV_OBJ_FLAG_HIDDEN);  // в окне часы — только при тревоге
  } else {
    buildStatusPart(v);
    buildRoomSwitch(v);
  }

  (kind == Heating ? g_heat : kind == Security ? g_sec : g_main) = v;
  return v;
}

void sync() {
  if (g_main.root) {
    syncMode(g_main);
    syncContent(g_main);
    syncClock(g_main);
  }
  if (g_sec.root) {
    syncMode(g_sec);
    syncContent(g_sec);
    syncClock(g_sec);
  }
  if (g_heat.root) {
    syncMode(g_heat);
    syncContent(g_heat);
    syncClock(g_heat);
  }
}

void tickClock() {
  HView* const views[3] = {&g_main, &g_sec, &g_heat};
  for (HView* v : views)
    if (v->root) syncClock(*v);
}

}  // namespace header
}  // namespace ui
}  // namespace panel
