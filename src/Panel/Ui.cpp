#include "Ui.h"

#include <Arduino.h>
#include <atomic>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <lvgl.h>

#include "Display.h"
#include "GpioScreen.h"
#include "HaCache.h"
#include "HaClient.h"
#include "HaForecast.h"
#include "UiBinding.h"
#include "UiDial.h"
#include "UiHeader.h"
#include "UiHeating.h"
#include "UiMock.h"
#include "UiModel.h"
#include "UiQuick.h"
#include "UiSecurity.h"
#include "UiShade.h"
#include "UiTheme.h"
#include "UiVacuum.h"
#include "UiWeatherScreen.h"
#include "WifiScreen.h"

namespace panel {
namespace ui {

namespace {

static const char* TAG = "ui";

constexpr int W = 480;
constexpr int TOP_H = 56;    ///< шапка
constexpr int BODY_H = 424;  ///< тело: тайл дайяла 364 + quick 60
constexpr uint32_t REFRESH_MS = 100;

lv_obj_t* g_tileview = nullptr;
header::View g_hdrMain{};
header::View g_hdrSec{};
header::View g_hdrHeat{};
uint32_t g_lastRefresh = 0;
int g_lastOverlay = -1;
std::atomic<uint32_t> g_lastTickMs{0};

// ── События шапки и тайлов ──

void onShield(lv_event_t*) {
  g_model.overlay = Overlay::Security;
  touch();
}

void onBack(lv_event_t*) {
  g_model.overlay = Overlay::None;
  touch();
}

void onAlarmHide(lv_event_t*) { binding::onAlarmHide(); }

/// Свайп вниз по шапке — открыть шторку настроек.
void onSwipeDown(lv_event_t* e) {
  if (lv_indev_get_gesture_dir(lv_indev_get_act()) != LV_DIR_BOTTOM) return;
  (void)e;
  if (!g_model.shade.open) {
    model::setShadeOpen(true);
    binding::refresh();  // сразу реальные сеть/IP, не ждать очередного тика привязки
  }
  touch();
}

/// Долгий тап по часам — сервисный экран GPIO.
void onClockLong(lv_event_t*) { gpioscreen::open(); }

/// Минимальный за всё время запас стека задачи, байт (-1 — задачи нет).
/// Близко к нулю — стек пора увеличить, пока он не переполнился.
int stackFree(const char* name) {
  TaskHandle_t h = xTaskGetHandle(name);
  return h ? (int)uxTaskGetStackHighWaterMark(h) : -1;
}

/// Рекурсивно включает пузырькование жестов: свайп от любой точки шапки (в т.ч. от кнопок)
/// поднимается к корню, где подписан onSwipeDown.
void bubbleGestures(lv_obj_t* obj) {
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(obj); i++) {
    lv_obj_t* c = lv_obj_get_child(obj, i);
    lv_obj_add_flag(c, LV_OBJ_FLAG_GESTURE_BUBBLE);
    bubbleGestures(c);
  }
}

// ── Режим листания (шторка: «Плавно» / «Быстро») ──
//
// Плавно: страница едет за пальцем (прокрутка tileview). На этом железе это ≈12–15 кадров:
// замер показал, что кадр упирается в PSRAM (экран постоянно читает из неё кадр, а при
// прокрутке каждый кадр — ещё ≈1 МБ чтения/записи), готовые снимки страниц не помогли.
// Быстро: прокрутки нет, свайп влево/вправо сразу ставит соседнюю страницу — одна
// перерисовка (≈50 мс) вместо десятка кадров.

int g_appliedSmooth = -1;  ///< какой режим уже применён к tileview (-1 — ещё никакой)

/// Номер текущей страницы по положению прокрутки.
int currentTile() { return (int)((lv_obj_get_scroll_x(g_tileview) + W / 2) / W); }

/// Свайп в быстром режиме. Жест приходит сюда, потому что у tileview снят
/// GESTURE_BUBBLE (иначе LVGL отдал бы его экрану, как было со шторкой).
void onTileGesture(lv_event_t*) {
  if (dial::dragging()) return;  // палец на ручке дуги — не листаем
  const lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_get_act());
  int tile = currentTile();
  const int last = binding::tileCount() - 1;
  if (last < 1) return;
  // Листание по кругу: с первого экрана свайп вправо — на последний (Коридор), с
  // последнего влево — на первый. В «Плавно» внутри ряда страницы листает сам
  // tileview, сюда доходят только свайпы у краёв — их и переносим через край.
  const bool smooth = g_model.shade.smoothPages;
  if (dir == LV_DIR_LEFT) {
    if (tile < last) { if (smooth) return; tile++; }
    else tile = 0;
  } else if (dir == LV_DIR_RIGHT) {
    if (tile > 0) { if (smooth) return; tile--; }
    else tile = last;
  } else {
    return;
  }
  lv_obj_set_tile_id(g_tileview, tile, 0, LV_ANIM_OFF);
  lv_indev_wait_release(lv_indev_get_act());  // остаток свайпа не нажимает кнопку под пальцем
  binding::setTile(tile);
}

/// Переход на экран пылесоса (удержание ячейки пылесоса / «Уборки»).
void goVacuumTile() {
  const int idx = binding::vacuumTile();
  if (idx < 0) return;
  g_model.overlay = Overlay::None;
  lv_obj_set_tile_id(g_tileview, idx, 0, LV_ANIM_OFF);
  binding::setTile(idx);
}

/**
 * Вход в дежурный режим. С включённым «Возврат на стартовый экран» закрываем окна
 * (Безопасность / Отопление / Погода) и переходим на стартовый экран — после
 * пробуждения панель уже на нём. Выключено — остаёмся на текущей странице.
 */
void onDim() {
  if (!g_model.shade.returnStart) return;
  g_model.overlay = Overlay::None;
  const int idx = binding::startTile();
  if (idx >= 0 && idx < binding::tileCount() && idx != currentTile()) {
    lv_obj_set_tile_id(g_tileview, idx, 0, LV_ANIM_OFF);
    binding::setTile(idx);
  }
  touch();
}

/// Применить режим из модели (вызывается из tick, срабатывает только при смене).
void applyPageMode() {
  const int want = g_model.shade.smoothPages ? 1 : 0;
  if (want == g_appliedSmooth) return;
  g_appliedSmooth = want;
  if (want) lv_obj_add_flag(g_tileview, LV_OBJ_FLAG_SCROLLABLE);
  else lv_obj_clear_flag(g_tileview, LV_OBJ_FLAG_SCROLLABLE);
}

void onTileScrollEnd(lv_event_t*) {
  binding::setTile(currentTile());
}

/// Оверлеи «Безопасность» и «Отопление»: шапка окна видна только в своём окне.
void syncOverlayHeader() {
  const bool sec = (g_model.overlay == Overlay::Security);
  if (sec) lv_obj_clear_flag(g_hdrSec.root, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(g_hdrSec.root, LV_OBJ_FLAG_HIDDEN);
  const bool heat = (g_model.overlay == Overlay::Heating);
  if (heat) lv_obj_clear_flag(g_hdrHeat.root, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(g_hdrHeat.root, LV_OBJ_FLAG_HIDDEN);
}

}  // namespace

void begin(const PanelCfg& cfg) {
  binding::setConfig(cfg);  // структура и живые значения тайлов — из /panel.json и HA

  lv_disp_t* disp = lv_disp_get_default();
  // Переходы цвета у кнопок темы выключены флагом -DLV_THEME_DEFAULT_TRANSITION_TIME=0
  // (platformio.ini): без них нажатие не тянет за собой несколько лишних кадров
  lv_disp_set_theme(disp, lv_theme_default_init(disp, lv_palette_main(LV_PALETTE_BLUE),
                                                lv_palette_main(LV_PALETTE_GREY), true,
                                                FONT_M));

  // Касание по погасшему экрану только будит его и не нажимает кнопку под пальцем
  display::setWakeGuard(shade::isDimmed);

  lv_obj_t* scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, lv_color_hex(theme::Bg), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  // Стартовая демо-сцена (по умолчанию — экран 1)
  mock::setScene(0);

  // Шапка главного экрана
  ESP_LOGI(TAG, "header");
  g_hdrMain = header::create(scr, header::Main);
  bubbleGestures(g_hdrMain.gesture);
  // Сам корень шапки жест дальше НЕ пускает: у любого объекта с родителем LVGL 8
  // по умолчанию ставит GESTURE_BUBBLE, и свайп уходил на экран мимо onSwipeDown.
  lv_obj_clear_flag(g_hdrMain.gesture, LV_OBJ_FLAG_GESTURE_BUBBLE);
  lv_obj_add_event_cb(g_hdrMain.gesture, onSwipeDown, LV_EVENT_GESTURE, nullptr);
  lv_obj_add_event_cb(g_hdrMain.shield, onShield, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_event_cb(g_hdrMain.alarmHide, onAlarmHide, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_flag(g_hdrMain.time, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(g_hdrMain.time, onClockLong, LV_EVENT_LONG_PRESSED, nullptr);

  // Тело: тайлы из конфига (тип/порядок/число). Пустой конфиг — прежние 3 мок-тайла.
  ESP_LOGI(TAG, "tiles");
  g_tileview = lv_tileview_create(scr);
  lv_obj_set_pos(g_tileview, 0, TOP_H);
  lv_obj_set_size(g_tileview, W, BODY_H);
  lv_obj_set_style_bg_opa(g_tileview, LV_OPA_TRANSP, 0);
  lv_obj_set_scrollbar_mode(g_tileview, LV_SCROLLBAR_MODE_OFF);
  lv_obj_add_event_cb(g_tileview, onTileScrollEnd, LV_EVENT_SCROLL_END, nullptr);
  lv_obj_clear_flag(g_tileview, LV_OBJ_FLAG_GESTURE_BUBBLE);  // жест — сюда, а не экрану
  lv_obj_add_event_cb(g_tileview, onTileGesture, LV_EVENT_GESTURE, nullptr);

  const int tileN = binding::tileCount();
  for (int i = 0; i < tileN; i++) {
    int dir = LV_DIR_NONE;
    if (i > 0) dir |= LV_DIR_LEFT;
    if (i < tileN - 1) dir |= LV_DIR_RIGHT;
    lv_obj_t* tile = lv_tileview_add_tile(g_tileview, i, 0, (lv_dir_t)dir);
    ESP_LOGI(TAG, "tile %d", i);
    if (binding::tileIsVacuum(i)) {
      lv_obj_t* body = lv_obj_create(tile);
      lv_obj_remove_style_all(body);
      lv_obj_set_size(body, W, 364);
      lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
      vacuum::create(body);
    } else {
      dial::create(tile, i);
    }
    quick::create(tile);
  }
  const int startTile = binding::startTile();
  lv_obj_set_tile_id(g_tileview, startTile, 0, LV_ANIM_OFF);
  binding::setTile(startTile);  // имена в шапке «‹ сосед | комната | сосед ›»

  // Оверлеи на layer_top: безопасность (тело + шапка), затем шторка
  ESP_LOGI(TAG, "overlays");
  lv_obj_t* top = lv_layer_top();
  security::create(top);
  g_hdrSec = header::create(top, header::Security);
  lv_obj_add_flag(g_hdrSec.root, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_event_cb(g_hdrSec.back, onBack, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_event_cb(g_hdrSec.alarmHide, onAlarmHide, LV_EVENT_CLICKED, nullptr);
  heating::create(top);  // окно «Отопление» (тап по «котёл» на дайяле)
  g_hdrHeat = header::create(top, header::Heating);
  lv_obj_add_flag(g_hdrHeat.root, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_event_cb(g_hdrHeat.back, onBack, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_event_cb(g_hdrHeat.alarmHide, onAlarmHide, LV_EVENT_CLICKED, nullptr);
  wxscreen::create(top);  // окно «Погода» (тап по блоку погоды)
  shade::create(top);
  shade::setDimHandler(onDim);

  // Экраны поверх оверлеев
  ESP_LOGI(TAG, "aux screens");
  wifiscreen::build();
  gpioscreen::build();

  // Кнопки «Сменить» в шторке и плашке автономного режима
  shade::setWifiHandler(wifiscreen::open);
  quick::setWifiHandler(wifiscreen::open);
  quick::setVacuumHandler(goVacuumTile);

  // Первая синхронизация
  ESP_LOGI(TAG, "sync");
  header::sync();
  dial::sync();
  quick::sync();
  vacuum::sync();
  security::sync();
  heating::sync();
  wxscreen::sync();
  shade::sync();
  g_dirty = 0;
  g_lastOverlay = (int)g_model.overlay;
  syncOverlayHeader();
  ESP_LOGI(TAG, "begin done");
}

void tick() {
  static uint32_t lastBeat = 0;
  const uint32_t now = millis();
  g_lastTickMs.store(now, std::memory_order_relaxed);
  if (now - lastBeat > 5000) {
    lastBeat = now;
    // Пульс UI + свободная память (виден при CORE_DEBUG_LEVEL>=3)
    ESP_LOGI(TAG, "tick %lu heap int=%u (max block %u) psram=%u (max block %u)", (unsigned long)now,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    ESP_LOGI(TAG, "stack free: ui=%u ha=%d thermo=%d",
             (unsigned)uxTaskGetStackHighWaterMark(nullptr), stackFree("ha"), stackFree("thermo"));
  }
  if (now - g_lastRefresh >= REFRESH_MS) {
    g_lastRefresh = now;
    wifiscreen::tick();
  }

  // Часы и дата: раз в секунду (перерисовка — только при смене минуты)
  static uint32_t lastClock = 0;
  if (now - lastClock >= 1000) {
    lastClock = now;
    header::tickClock();
  }

  // Живые значения из кэша HA: сразу, как только HA что-то прислал (общий счётчик
  // кэша) или сменилось состояние связи, но не чаще раза в 50 мс — первая подписка
  // приходит пачкой событий. Без событий — раз в секунду: собственный термостат
  // (SHT41), таймеры пылесоса. Раньше — строго раз в 300 мс, то есть до 0,3 с
  // лишней задержки на каждый ответ HA после тапа.
  static uint32_t lastBind = 0;
  static uint32_t seenGen = 0;
  static int seenLink = -1;
  const uint32_t gen = haCache().gen();
  const int link = (int)ha::link();
  const uint32_t sinceBind = now - lastBind;
  if (sinceBind >= 1000 || ((gen != seenGen || link != seenLink) && sinceBind >= 50)) {
    lastBind = now;
    seenGen = gen;
    seenLink = link;
    binding::refresh();
    // Прогноз погоды обновился (пришёл ответ HA) — перерисовать экран «Погода»
    static uint32_t lastFcRev = 0;
    const uint32_t fcRev = ha::forecast().rev();
    if (fcRev != lastFcRev) {
      lastFcRev = fcRev;
      touch(dirty::Weather);
    }
  }

  // Перерисовка только изменённых разделов (раньше любое изменение модели
  // пересинхронизировало все экраны, включая открытые окна целиком)
  const uint32_t d = g_dirty;
  if (d) {
    g_dirty = 0;
    if (d & dirty::Header) header::sync();
    if (d & dirty::Dial) dial::sync();
    if (d & dirty::Quick) quick::sync();
    if (d & dirty::Vac) vacuum::sync();
    if (d & dirty::Sec) security::sync();
    if (d & dirty::Heat) heating::sync();
    if (d & dirty::Weather) wxscreen::sync();
    if (d & dirty::Shade) shade::sync();
  }
  if ((int)g_model.overlay != g_lastOverlay) {
    g_lastOverlay = (int)g_model.overlay;
    syncOverlayHeader();
  }

  applyPageMode();  // «Плавно» / «Быстро» из шторки

  // Пригушение подсветки по таймеру бездействия
  shade::tick();
}

uint32_t lastTickMs() { return g_lastTickMs.load(std::memory_order_relaxed); }

}  // namespace ui
}  // namespace panel
