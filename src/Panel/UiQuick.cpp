#include "UiQuick.h"

#include <cstring>
#include <vector>

#include "UiBinding.h"
#include "UiIcons.h"
#include "UiModel.h"
#include "UiTheme.h"
#include "UiUtil.h"

namespace panel {
namespace ui {
namespace quick {

namespace {

constexpr int W = 480;      ///< ширина экрана
constexpr int Y = 364;      ///< панель внизу тайла (дайял 364 + quick 60 = 424)
constexpr int H = 60;
constexpr int CELL_H = 46;  ///< высота ячейки (60 − pad 6 − 8)

struct QView {
  int tile = 0;                    ///< номер тайла, на котором стоит панель
  lv_obj_t* root = nullptr;
  lv_obj_t* cells[3] = {nullptr, nullptr, nullptr};
  lv_obj_t* cellIco[3] = {nullptr, nullptr, nullptr};
  lv_obj_t* cellSpin[3] = {nullptr, nullptr, nullptr};  ///< крутилка «ждём ответ HA» на месте значка
  lv_obj_t* cellTxt[3] = {nullptr, nullptr, nullptr};
  lv_obj_t* strip = nullptr;
  lv_obj_t* stripTxt = nullptr;
  lv_obj_t* wifiBtn = nullptr;
  // Кэш последнего показанного: без него каждый sync (до 3 раз/с) заново
  // красит ячейки и экран «мельтешит».
  bool autoKnown = false;          ///< режим плашки ещё не применялся
  bool lastAuto = false;           ///< прошлый режим (true — автономный)
  int lastSt[3] = {-99, -99, -99}; ///< прошлое состояние ячейки
  uint32_t lastIco[3] = {1, 1, 1};  ///< 1 — «ещё не применяли» (0 — ячейка скрыта)
  char lastTxt[3][24] = {};
  // Ожидание ответа HA после тапа: крутилка вместо значка, пока ячейка не сменит
  // вид (HA подтвердил) или не выйдет срок. 0 — не ждём.
  uint32_t pendMs[3] = {0, 0, 0};    ///< когда тапнули (millis, не 0)
  uint32_t pendTtl[3] = {0, 0, 0};   ///< сколько ждать подтверждения
  bool spinOn[3] = {false, false, false};
};

std::vector<QView> g_views;  // по одной панели на тайл
void (*g_wifiFn)() = nullptr;

/// Стиль ячейки по состоянию (макет: .qc.on/.qc.vac/.qc.na).
void applyState(lv_obj_t* btn, CellSt st) {
  switch (st) {
    case CellSt::On:
      lv_obj_set_style_bg_color(btn, lv_color_hex(theme::OnBg), 0);
      lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
      lv_obj_set_style_border_width(btn, 0, 0);
      lv_obj_set_style_text_color(btn, lv_color_hex(theme::Yellow), 0);
      break;
    case CellSt::Off:
      lv_obj_set_style_bg_color(btn, lv_color_hex(theme::Card), 0);
      lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
      lv_obj_set_style_border_width(btn, 0, 0);
      lv_obj_set_style_text_color(btn, lv_color_hex(theme::Dim), 0);
      break;
    case CellSt::Na:  // пунктир в макете — в LVGL8 сплошная рамка
      lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, 0);
      lv_obj_set_style_border_width(btn, 2, 0);
      lv_obj_set_style_border_color(btn, lv_color_hex(theme::NaBorder), 0);
      lv_obj_set_style_text_color(btn, lv_color_hex(theme::NaText), 0);
      break;
    case CellSt::Running:
      lv_obj_set_style_bg_color(btn, lv_color_hex(theme::VacBg), 0);
      lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
      lv_obj_set_style_border_width(btn, 0, 0);
      lv_obj_set_style_text_color(btn, lv_color_hex(theme::Green), 0);
      break;
    case CellSt::Paused:  // пылесос на паузе — жёлтая (.qc.pau в макете)
      lv_obj_set_style_bg_color(btn, lv_color_hex(theme::OnBg), 0);
      lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
      lv_obj_set_style_border_width(btn, 0, 0);
      lv_obj_set_style_text_color(btn, lv_color_hex(theme::Yellow), 0);
      break;
  }
}

void (*g_vacFn)() = nullptr;

// ── Индикатор «команда отправлена, ждём HA» ──
// Ответ HA приходит через 1–5 с (лампа, реле Zigbee, пылесос); раньше всё это время
// ячейка выглядела как до тапа — непонятно, нажалось или нет.
constexpr uint32_t PendStateMs = 10000;  ///< ячейка со состоянием: ждём смены вида до 10 с
constexpr uint32_t PendFireMs = 1000;    ///< сцена/скрипт/кнопка: подтверждения не будет — 1 с
lv_timer_t* g_pendTimer = nullptr;       ///< проверка сроков, пока кто-то ждёт

void syncOne(struct QView& v);

/// Раз в 250 мс, пока есть ожидающие ячейки: гасит крутилки по сроку
/// (sync() по модели при отсутствии изменений не зовётся).
void pendTimerCb(lv_timer_t*) {
  bool any = false;
  for (QView& v : g_views) {
    syncOne(v);
    for (int i = 0; i < 3; i++) any = any || v.pendMs[i];
  }
  if (!any && g_pendTimer) {
    lv_timer_del(g_pendTimer);
    g_pendTimer = nullptr;
  }
}

/// Показать/спрятать крутилку ячейки (вместо значка; подпись остаётся).
void showSpin(QView& v, int i, bool on) {
  if (v.spinOn[i] == on || !v.cellSpin[i]) return;
  v.spinOn[i] = on;
  if (on) {
    lv_obj_add_flag(v.cellIco[i], LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(v.cellSpin[i], LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(v.cellSpin[i], LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(v.cellIco[i], LV_OBJ_FLAG_HIDDEN);
  }
}

/// Тап принят: крутилка до подтверждения из HA. Недоступную ячейку не трогаем —
/// команда ей не уходит.
void markPending(int code) {
  const int tile = code / 4, i = code % 4;
  if (i < 0 || i >= 3) return;
  for (QView& v : g_views) {
    if (v.tile != tile || !v.cells[i]) continue;
    if (v.lastSt[i] == (int)CellSt::Na) return;
    v.pendMs[i] = lv_tick_get() | 1u;  // 0 — «не ждём»
    v.pendTtl[i] = binding::quickHasState(tile, i) ? PendStateMs : PendFireMs;
    showSpin(v, i, true);
    if (!g_pendTimer) g_pendTimer = lv_timer_create(pendTimerCb, 250, nullptr);
    return;
  }
}

// ── Жесты ячеек пылесоса и «Уборки»: тап — пауза/продолжить (на базе — пуск),
//    двойной тап — домой, удержание — экран пылесоса. Остальные ячейки — сразу по тапу.
constexpr uint32_t DoubleTapMs = 350;  ///< окно второго тапа
lv_timer_t* g_tapTimer = nullptr;      ///< ждём, будет ли второй тап
int g_tapCode = -1;                    ///< ячейка первого тапа (тайл × 4 + ячейка)
int g_longCode = -1;                   ///< ячейка, на которой было удержание (её CLICKED пропускаем)

void tapTimerCb(lv_timer_t*) {
  g_tapTimer = nullptr;  // одноразовый таймер LVGL удалит сам
  const int code = g_tapCode;
  g_tapCode = -1;
  if (code >= 0) binding::onQuick(code / 4, code % 4);
}

/// Тап по ячейке (user_data — тайл × 4 + номер ячейки).
void onCell(lv_event_t* e) {
  const int code = (int)(intptr_t)lv_event_get_user_data(e);
  if (code == g_longCode) { g_longCode = -1; return; }  // отпускание после удержания — не тап
  markPending(code);  // отклик сразу, ещё до ответа HA (и до окна двойного тапа у пылесоса)
  if (!binding::quickIsVacuum(code / 4, code % 4)) {
    binding::onQuick(code / 4, code % 4);
    return;
  }
  if (g_tapTimer && g_tapCode == code) {  // второй тап по той же ячейке — домой
    lv_timer_del(g_tapTimer);
    g_tapTimer = nullptr;
    g_tapCode = -1;
    binding::onQuickDouble(code / 4, code % 4);
    return;
  }
  if (g_tapTimer) {  // ждали второй тап по другой ячейке — первый выполняем сразу
    lv_timer_del(g_tapTimer);
    g_tapTimer = nullptr;
    if (g_tapCode >= 0) binding::onQuick(g_tapCode / 4, g_tapCode % 4);
  }
  g_tapCode = code;
  g_tapTimer = lv_timer_create(tapTimerCb, DoubleTapMs, nullptr);
  lv_timer_set_repeat_count(g_tapTimer, 1);
}

/// Удержание ячейки пылесоса / «Уборки» — открыть экран пылесоса.
void onCellLong(lv_event_t* e) {
  const int code = (int)(intptr_t)lv_event_get_user_data(e);
  if (!binding::quickIsVacuum(code / 4, code % 4)) return;
  g_longCode = code;
  if (g_vacFn) g_vacFn();
}

/// Кнопка «Wi-Fi» в плашке автономного режима.
void onWifi(lv_event_t* e) {
  (void)e;
  if (g_wifiFn) g_wifiFn();
}

void syncOne(QView& v) {
  const Model& m = g_model;

  // Показ/скрытие ячеек и плашки — только при смене режима (иначе флаги дёргают
  // инвалидацию каждый sync).
  // Ячейки своего тайла (из конфига) или общие ячейки демо-сцены
  const QuickCellM* cells =
      (m.quickPerTile && v.tile >= 0 && v.tile < 6) ? m.tileCells[v.tile] : m.quick.cells;

  if (!v.autoKnown || m.quick.autonomous != v.lastAuto) {
    v.autoKnown = true;
    v.lastAuto = m.quick.autonomous;
    for (int i = 0; i < 3; i++) {
      if (!v.cells[i]) continue;
      if (m.quick.autonomous) lv_obj_add_flag(v.cells[i], LV_OBJ_FLAG_HIDDEN);
      else if (cells[i].icon) lv_obj_clear_flag(v.cells[i], LV_OBJ_FLAG_HIDDEN);
    }
    if (v.strip) {
      if (m.quick.autonomous) lv_obj_clear_flag(v.strip, LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(v.strip, LV_OBJ_FLAG_HIDDEN);
    }
  }
  if (m.quick.autonomous) {
    if (v.strip) util::setText(v.stripTxt, m.quick.strip ? m.quick.strip : "");
    for (int i = 0; i < 3; i++) {  // связь пропала — ответа не будет
      v.pendMs[i] = 0;
      showSpin(v, i, false);
    }
    return;
  }

  for (int i = 0; i < 3; i++) {
    lv_obj_t* b = v.cells[i];
    if (!b) continue;
    const QuickCellM& c = cells[i];
    const int st = (int)c.st;
    if (v.lastIco[i] != c.icon) {
      // icon = 0 — ячейка в конфиге не задана: прячем
      if (!c.icon) lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
      else if (!v.lastIco[i]) lv_obj_clear_flag(b, LV_OBJ_FLAG_HIDDEN);
      v.lastIco[i] = c.icon;
      if (c.icon) icons::set(v.cellIco[i], c.icon);
    }
    if (!c.icon) continue;
    const char* txt = c.text ? c.text : "";
    // Ждём ответ HA: смена состояния или подписи — подтверждение, иначе — до срока
    if (v.pendMs[i] && (st != v.lastSt[i] || strcmp(v.lastTxt[i], txt) != 0 ||
                        lv_tick_elaps(v.pendMs[i]) > v.pendTtl[i])) {
      v.pendMs[i] = 0;
      showSpin(v, i, false);
    }
    if (st != v.lastSt[i]) {
      v.lastSt[i] = st;
      // Цвет значка зависит от состояния, поэтому меняется вместе с ним
      // (иконка пылесоса «крутится» только в состоянии Running: .qc.vac .i spin).
      const lv_color_t col =
          lv_color_hex(st == (int)CellSt::On || st == (int)CellSt::Paused ? theme::Yellow
                       : st == (int)CellSt::Na ? theme::NaText
                       : st == (int)CellSt::Running ? theme::Green
                                                   : theme::Dim);
      lv_obj_set_style_text_color(v.cellIco[i], col, 0);
      // Подписи цвет задаём напрямую: свой цвет util::label перекрывал цвет кнопки,
      // и «включено» не красило текст (в макете он жёлтый / зелёный)
      lv_obj_set_style_text_color(v.cellTxt[i], col, 0);
      lv_obj_set_style_text_color(b, lv_color_hex(theme::Dim), 0);
      lv_obj_set_style_bg_color(b, lv_color_hex(theme::Card), 0);
      lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
      lv_obj_set_style_border_width(b, 0, 0);
      applyState(b, c.st);
    }
    if (strcmp(v.lastTxt[i], txt) != 0) {
      strncpy(v.lastTxt[i], txt, sizeof(v.lastTxt[i]) - 1);
      v.lastTxt[i][sizeof(v.lastTxt[i]) - 1] = '\0';
      util::setText(v.cellTxt[i], txt);
    }
  }
}

}  // namespace

void setWifiHandler(void (*fn)()) { g_wifiFn = fn; }
void setVacuumHandler(void (*fn)()) { g_vacFn = fn; }

void create(lv_obj_t* parent) {
  if (g_views.empty()) g_views.reserve(6);  // до MaxTiles тайлов
  g_views.push_back(QView());
  QView& v = g_views.back();
  v.tile = (int)g_views.size() - 1;  // create() вызывается по тайлам слева направо

  v.root = util::box(parent, W, H, 0, Y);

  // Ширины ячеек: (480 − 24 − 2×8) / 3 ≈ 146.67 → 147/146/147
  static const int kW[3] = {147, 146, 147};
  int x = 12;
  for (int i = 0; i < 3; i++) {
    lv_obj_t* b = lv_btn_create(v.root);
    lv_obj_set_size(b, kW[i], CELL_H);
    lv_obj_set_pos(b, x, 6);
    x += kW[i] + 8;
    lv_obj_set_style_radius(b, 14, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(theme::Card), 0);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(b, 8, 0);
    lv_obj_add_event_cb(b, onCell, LV_EVENT_CLICKED,
                        reinterpret_cast<void*>(static_cast<intptr_t>(v.tile * 4 + i)));
    lv_obj_add_event_cb(b, onCellLong, LV_EVENT_LONG_PRESSED,
                        reinterpret_cast<void*>(static_cast<intptr_t>(v.tile * 4 + i)));
    // Крутилка ожидания: первая в ряду (на месте значка), пока скрыта
    lv_obj_t* sp = lv_spinner_create(b, 900, 70);
    lv_obj_set_size(sp, 22, 22);
    lv_obj_clear_flag(sp, LV_OBJ_FLAG_CLICKABLE);  // тап проходит к ячейке
    lv_obj_set_style_arc_width(sp, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_width(sp, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(sp, lv_color_hex(theme::Track), LV_PART_MAIN);
    lv_obj_set_style_arc_color(sp, lv_color_hex(theme::Ink), LV_PART_INDICATOR);
    lv_obj_add_flag(sp, LV_OBJ_FLAG_HIDDEN);
    v.cellSpin[i] = sp;
    v.cellIco[i] = icons::create(b, icons::Bulb, FONT_ICO);
    v.cellTxt[i] = util::label(b, FONT_S, theme::Dim, "");
    v.cells[i] = b;
  }

  // Плашка автономного режима: иконка + текст + кнопка «Wi-Fi»
  v.strip = util::box(v.root, 456, CELL_H, 12, 6);
  lv_obj_set_style_bg_color(v.strip, lv_color_hex(theme::StripBg), 0);
  lv_obj_set_style_bg_opa(v.strip, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(v.strip, 14, 0);
  lv_obj_add_flag(v.strip, LV_OBJ_FLAG_HIDDEN);

  lv_obj_t* si = icons::create(v.strip, icons::WifiOff, FONT_ICO);
  lv_obj_set_style_text_color(si, lv_color_hex(theme::Orange), 0);
  lv_obj_align(si, LV_ALIGN_LEFT_MID, 14, 0);

  v.stripTxt = util::label(v.strip, FONT_S, theme::StripText, "");
  lv_obj_set_width(v.stripTxt, 300);
  lv_obj_align(v.stripTxt, LV_ALIGN_LEFT_MID, 48, 0);

  v.wifiBtn = lv_btn_create(v.strip);
  lv_obj_set_size(v.wifiBtn, 76, 42);
  lv_obj_set_pos(v.wifiBtn, 456 - 8 - 76, 2);
  lv_obj_set_style_radius(v.wifiBtn, 11, 0);
  lv_obj_set_style_bg_color(v.wifiBtn, lv_color_hex(theme::Card2), 0);
  lv_obj_t* wl = util::label(v.wifiBtn, FONT_S, theme::Ink, "Wi-Fi");
  lv_obj_center(wl);
  lv_obj_add_event_cb(v.wifiBtn, onWifi, LV_EVENT_CLICKED, nullptr);
}

void sync() {
  for (QView& v : g_views) syncOne(v);
}

}  // namespace quick
}  // namespace ui
}  // namespace panel
