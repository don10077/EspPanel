#include "Display.h"

#include <Arduino_GFX_Library.h>
#include <atomic>
#include <Wire.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <lvgl.h>

static const char* TAG = "display";

namespace panel {
namespace display {

namespace {

// ── Распиновка Guition ESP32-4848S040C (взята из demo/Guition-ESP32/hardware.yaml) ──
constexpr int PIN_BACKLIGHT = 38;
constexpr uint8_t BL_CHANNEL = 0;       ///< LEDC-канал подсветки
/// ШИМ подсветки 100 Гц, как в ESPHome-конфиге платы (demo/Guition-ESP32/hardware.yaml).
/// На 5 кГц драйвер подсветки не успевает запуститься: при любой яркости < 100 %
/// экран просто чёрный (горит только при постоянной «1», т.е. яркости 255).
constexpr uint32_t BL_FREQ_HZ = 100;
/// 12 бит: на 100 Гц при 8 битах делитель LEDC не помещается в регистр
/// («ledc setup failed», div_param=400000), а 12 бит дают делитель ~195.
constexpr uint8_t BL_RES_BITS = 12;
constexpr uint32_t BL_MAX_DUTY = (1u << BL_RES_BITS) - 1;  ///< 4095 = постоянно «1»
constexpr int PIN_TOUCH_SDA = 19;
constexpr int PIN_TOUCH_SCL = 45;
constexpr uint8_t GT911_ADDR_A = 0x5D;
constexpr uint8_t GT911_ADDR_B = 0x14;

constexpr int SCREEN_W = 480;
constexpr int SCREEN_H = 480;
/// Высота частичного буфера LVGL в строках: баланс памяти и числа вызовов flush
/// Один буфер на 80 строк (75 КБ) вместо двух по 40: flushCb копирует в кадровый буфер
/// синхронно, второй буфер всё равно простаивал. Те же байты, но полос на кадр вдвое
/// меньше (6 вместо 12) — LVGL реже обходит дерево объектов и маски скруглений.
constexpr int BUF_LINES = 80;

// ── Дисплей: ST7701 настраивается по SPI (программный), картинка идёт по RGB ──
// ВАЖНО: сигнатуры конструкторов Arduino_GFX меняются между версиями. Код
// рассчитан на 1.4.x (core 2.0.17). Вся привязка к библиотеке — только в этом файле.
Arduino_DataBus* bus =
    new Arduino_SWSPI(GFX_NOT_DEFINED /* DC */, 39 /* CS */, 48 /* SCK */, 47 /* MOSI */,
                      GFX_NOT_DEFINED /* MISO */);

Arduino_ESP32RGBPanel* rgb = new Arduino_ESP32RGBPanel(
    18 /* DE */, 17 /* VSYNC */, 16 /* HSYNC */, 21 /* PCLK */,
    11 /* R0 */, 12 /* R1 */, 13 /* R2 */, 14 /* R3 */, 0 /* R4 */,
    8 /* G0 */, 20 /* G1 */, 3 /* G2 */, 46 /* G3 */, 9 /* G4 */, 10 /* G5 */,
    4 /* B0 */, 5 /* B1 */, 6 /* B2 */, 7 /* B3 */, 15 /* B4 */,
    1 /* hsync_polarity */, 10 /* hsync_front_porch */, 8 /* hsync_pulse_width */,
    50 /* hsync_back_porch */,
    1 /* vsync_polarity */, 10 /* vsync_front_porch */, 8 /* vsync_pulse_width */,
    20 /* vsync_back_porch */,
    0 /* pclk_active_neg */, 12000000L /* pclk, как в demo (ESPHome): 12 МГц */);

Arduino_RGB_Display* gfx = new Arduino_RGB_Display(
    SCREEN_W, SCREEN_H, rgb, 0 /* rotation */, true /* auto_flush */, bus,
    GFX_NOT_DEFINED /* RST */, st7701_type9_init_operations,
    sizeof(st7701_type9_init_operations));

// ── Тач GT911: минимальный драйвер поверх Wire (без внешних библиотек) ──
uint8_t g_touchAddr = GT911_ADDR_A;

bool gtRead(uint16_t reg, uint8_t* buf, size_t n) {
  Wire.beginTransmission(g_touchAddr);
  Wire.write(reg >> 8);
  Wire.write(reg & 0xFF);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)g_touchAddr, (int)n) != (int)n) return false;
  for (size_t i = 0; i < n; i++) buf[i] = Wire.read();
  return true;
}

void gtClearStatus() {
  Wire.beginTransmission(g_touchAddr);
  Wire.write(0x81);
  Wire.write(0x4E);
  Wire.write(0x00);
  Wire.endTransmission();
}

bool touchBegin() {
  Wire.begin(PIN_TOUCH_SDA, PIN_TOUCH_SCL, 400000);
  for (uint8_t addr : {GT911_ADDR_A, GT911_ADDR_B}) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      g_touchAddr = addr;
      return true;
    }
  }
  return false;
}

// ── Замер производительности (только с -DPANEL_PERF_LOG) ──
uint32_t g_perfFlushUs = 0;   ///< копирование полос в кадровый буфер
uint32_t g_perfStrips = 0;
uint32_t g_perfFrames = 0;
uint32_t g_perfHandlerUs = 0; ///< всё время lv_timer_handler (отрисовка + flush + тач)
uint32_t g_perfHandlerMax = 0;

// ── Тач: пробуждение и защита от «залипания» ──
bool (*g_wakeGuard)() = nullptr;  ///< «экран спит» (UiShade::isDimmed)
bool g_swallow = false;           ///< касание будит экран: до отпускания LVGL видит «не нажато»
bool g_pressed = false;           ///< последнее, что сообщили LVGL: палец на экране
uint32_t g_lastFreshMs = 0;       ///< когда GT911 последний раз отдал свежие данные
std::atomic<uint32_t> g_touchPollCount{0};
/// Пока палец на экране, GT911 отдаёт свежую точку каждые ~10–20 мс. Нет данных
/// дольше — потеряли «отпускание» (сбой I2C): отпускаем сами, иначе LVGL считает
/// палец прижатым и срабатывает ложное долгое нажатие.
constexpr uint32_t TOUCH_STALE_MS = 200;

// ── Буферы и драйверы LVGL ──
lv_disp_draw_buf_t g_drawBuf;
lv_disp_drv_t g_dispDrv;
lv_indev_drv_t g_indevDrv;

void flushCb(lv_disp_drv_t* drv, const lv_area_t* a, lv_color_t* px) {
  const uint32_t w = a->x2 - a->x1 + 1;
  const uint32_t h = a->y2 - a->y1 + 1;
#ifdef PANEL_PERF_LOG
  const int64_t t0 = esp_timer_get_time();
#endif
  // Рисуем в кадровый буфер в PSRAM; с auto_flush кэш сбрасывается сам
  gfx->draw16bitRGBBitmap(a->x1, a->y1, reinterpret_cast<uint16_t*>(&px->full), w, h);
#ifdef PANEL_PERF_LOG
  g_perfFlushUs += (uint32_t)(esp_timer_get_time() - t0);
  g_perfStrips++;
  if (lv_disp_flush_is_last(drv)) g_perfFrames++;
#endif
  lv_disp_flush_ready(drv);
}

void touchCb(lv_indev_drv_t*, lv_indev_data_t* data) {
  g_touchPollCount.fetch_add(1, std::memory_order_relaxed);
  const uint32_t now = millis();
  uint8_t st = 0;
  if (gtRead(0x814E, &st, 1) && (st & 0x80)) {  // бит 7 — есть свежие данные
    g_lastFreshMs = now;
    const uint8_t n = st & 0x0F;
    uint8_t p[4];
    if (n > 0 && gtRead(0x8150, p, 4)) {  // первая точка: x(2) y(2), little-endian
      data->point.x = p[0] | (p[1] << 8);
      data->point.y = p[2] | (p[3] << 8);
      // Новое касание по спящему экрану: только разбудить
      if (!g_pressed && !g_swallow && g_wakeGuard && g_wakeGuard()) {
        g_swallow = true;
        lv_disp_trig_activity(nullptr);  // таймер бездействия — в ноль, UiShade поднимет яркость
      }
      g_pressed = true;
    } else {
      g_pressed = false;
      g_swallow = false;  // палец убран — следующее касание обычное
    }
    gtClearStatus();
  } else if (g_pressed && now - g_lastFreshMs > TOUCH_STALE_MS) {
    g_pressed = false;  // «отпускание» потерялось
    g_swallow = false;
  }
  // Нет свежих данных от тача: состояние прежнее (палец удерживается)
  data->state = (g_pressed && !g_swallow) ? LV_INDEV_STATE_PR : LV_INDEV_STATE_REL;
  if (g_swallow) lv_disp_trig_activity(nullptr);  // пока палец лежит — экран не гаснет
}

}  // namespace

void perfAccount(uint32_t handlerUs) {
#ifdef PANEL_PERF_LOG
  static uint32_t lastMs = 0;
  g_perfHandlerUs += handlerUs;
  if (handlerUs > g_perfHandlerMax) g_perfHandlerMax = handlerUs;
  const uint32_t now = millis();
  if (now - lastMs < 2000) return;
  const uint32_t span = now - lastMs;
  lastMs = now;
  if (g_perfFrames > 0) {
    // printf идёт в UART0 (COM-порт) при любом CORE_DEBUG_LEVEL
    printf("perf: %lu fps | LVGL %lu ms/кадр (из них копирование %lu ms, %lu полос) | max %lu ms | занято %lu%%\n",
           (unsigned long)(g_perfFrames * 1000 / span),
           (unsigned long)(g_perfHandlerUs / 1000 / g_perfFrames),
           (unsigned long)(g_perfFlushUs / 1000 / g_perfFrames),
           (unsigned long)(g_perfStrips / g_perfFrames),
           (unsigned long)(g_perfHandlerMax / 1000),
           (unsigned long)(g_perfHandlerUs / 10 / span));
  }
  g_perfFlushUs = g_perfStrips = g_perfFrames = g_perfHandlerUs = g_perfHandlerMax = 0;
#else
  (void)handlerUs;
#endif
}

const uint16_t* framebuffer() { return gfx ? gfx->getFramebuffer() : nullptr; }

void setWakeGuard(bool (*fn)()) { g_wakeGuard = fn; }

uint32_t touchPollCount() { return g_touchPollCount.load(std::memory_order_relaxed); }

void debugProbe() {
#ifdef PANEL_DISPLAY_SELFTEST
  uint16_t* fb = gfx->getFramebuffer();
  if (!fb) {
    ESP_LOGE(TAG, "probe: no framebuffer");
    return;
  }
  // Сетка 6×6: что реально лежит в кадровом буфере после отрисовки LVGL.
  // Все значения 0x1083 (фон) — LVGL нарисовал пустой экран; разные — картинка есть.
  for (int gy = 0; gy < 6; gy++) {
    char line[64];
    int n = 0;
    for (int gx = 0; gx < 6; gx++) {
      const int x = 40 + gx * 80;
      const int y = 40 + gy * 80;
      n += snprintf(line + n, sizeof(line) - n, " %04X", (unsigned)fb[y * SCREEN_W + x]);
    }
    ESP_LOGI(TAG, "probe y=%3d:%s", 40 + gy * 80, line);
  }
  // Маркер в обход LVGL: виден красный квадрат — путь «буфер -> экран» исправен
  gfx->fillRect(0, 0, 80, 80, 0xF800);
  ESP_LOGI(TAG, "probe: red square 80x80 at (0,0)");
#endif
}

void setBacklight(uint8_t level) {
  // PWM по LEDC (core 2.x: ledcSetup + ledcAttachPin). Яркость 0..255.
  // 0..255 -> 0..4095; 255 даёт максимум (ядро превращает его в постоянную «1»)
  ledcWrite(BL_CHANNEL, (uint32_t)level * BL_MAX_DUTY / 255u);
#ifdef PANEL_DISPLAY_SELFTEST
  // Диагностика: кто и когда меняет подсветку
  ESP_LOGI(TAG, "backlight -> %u (ledc duty %u)", (unsigned)level, (unsigned)ledcRead(BL_CHANNEL));
#endif
}

bool begin() {
  ESP_LOGI(TAG, "begin: backlight pin");
  pinMode(PIN_BACKLIGHT, OUTPUT);
  if (ledcSetup(BL_CHANNEL, BL_FREQ_HZ, BL_RES_BITS) == 0)
    ESP_LOGE(TAG, "backlight PWM setup failed (%u Hz, %u bit)", (unsigned)BL_FREQ_HZ,
             (unsigned)BL_RES_BITS);
  ledcAttachPin(PIN_BACKLIGHT, BL_CHANNEL);
  setBacklight(0);  // пока кадра нет — подсветка выключена, без «снега» при старте

  ESP_LOGI(TAG, "begin: gfx");
  if (!gfx->begin()) {
    ESP_LOGE(TAG, "gfx begin failed");
    return false;
  }
  gfx->fillScreen(0x0000);
  ESP_LOGI(TAG, "begin: gfx ok");
#ifdef PANEL_DISPLAY_SELFTEST
  // Диагностика железа без LVGL: подсветка на максимум, красный/зелёный/синий по 700 мс.
  // Если цвета видны — панель и подсветка исправны, ищем проблему в UI.
  setBacklight(255);
  const uint16_t testColors[] = {0xF800, 0x07E0, 0x001F, 0xFFFF};
  for (uint16_t c : testColors) {
    gfx->fillScreen(c);
    delay(700);
  }
  gfx->fillScreen(0x0000);
  setBacklight(0);
#endif

  if (!touchBegin()) ESP_LOGW(TAG, "GT911 not found, touch disabled");

  lv_init();

  // Частичный буфер — во внутренней RAM (рисовать в PSRAM заметно медленнее)
  const size_t bufPx = SCREEN_W * BUF_LINES;
  lv_color_t* b1 = static_cast<lv_color_t*>(
      heap_caps_malloc(bufPx * sizeof(lv_color_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  if (!b1) return false;
  lv_disp_draw_buf_init(&g_drawBuf, b1, nullptr, bufPx);

  lv_disp_drv_init(&g_dispDrv);
  g_dispDrv.hor_res = SCREEN_W;
  g_dispDrv.ver_res = SCREEN_H;
  g_dispDrv.flush_cb = flushCb;
  g_dispDrv.draw_buf = &g_drawBuf;
  lv_disp_drv_register(&g_dispDrv);

  lv_indev_drv_init(&g_indevDrv);
  g_indevDrv.type = LV_INDEV_TYPE_POINTER;
  g_indevDrv.read_cb = touchCb;
  lv_indev_drv_register(&g_indevDrv);

  // Тик LVGL не нужен: время берётся из esp_timer_get_time()
  // (LV_TICK_CUSTOM в include/lv_psram.h)

  return true;
}

}  // namespace display
}  // namespace panel
