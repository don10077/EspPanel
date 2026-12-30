#include "GpioScreen.h"

#include <Arduino.h>
#include <lvgl.h>

#include "Thermostat.h"

namespace panel {
namespace gpioscreen {

namespace {

constexpr int W = 480;
constexpr int H = 480;
constexpr int ROW_H = 84;

/// Описание проверяемой линии
struct PinRow {
  int gpio;              ///< номер GPIO
  const char* hint;      ///< подсказка под названием
  bool touched;          ///< пин переведён в выход (переключатель нажимали)
  lv_obj_t* sw;          ///< переключатель
  lv_obj_t* state;       ///< надпись «0 V» / «3.3 V» / «input»
};

// GPIO1/GPIO2 свободны в версии с одним реле, GPIO40 — реле (на 3-релейной версии ещё 1 и 2)
PinRow g_rows[] = {
    {1, "I2C SDA candidate", false, nullptr, nullptr},
    {2, "I2C SCL candidate", false, nullptr, nullptr},
    {40, "Relay 1 (careful: switches load!)", false, nullptr, nullptr},
};
constexpr int ROWS = sizeof(g_rows) / sizeof(g_rows[0]);

lv_obj_t* g_root = nullptr;
lv_timer_t* g_idleTimer = nullptr;  ///< автозакрытие, пока экран открыт

/// Столько без касаний экран GPIO держит термостат выключенным, потом закрывается сам:
/// забытый тест не должен оставить дом без отопления.
constexpr uint32_t IdleCloseMs = 10u * 60u * 1000u;

/// Обновить надпись состояния строки
void showState(PinRow& r) {
  if (!r.touched) {
    lv_label_set_text(r.state, "input (not driven)");
    lv_obj_set_style_text_color(r.state, lv_color_hex(0x9AA3B5), 0);
    return;
  }
  const bool high = lv_obj_has_state(r.sw, LV_STATE_CHECKED);
  lv_label_set_text(r.state, high ? "HIGH  3.3 V" : "LOW  0 V");
  lv_obj_set_style_text_color(r.state, lv_color_hex(high ? 0x2FBF60 : 0xE0B020), 0);
}

/// Переключатель изменён: при первом нажатии переводим пин в выход
void onSwitch(lv_event_t* e) {
  PinRow& r = g_rows[(int)(intptr_t)lv_event_get_user_data(e)];
  const bool high = lv_obj_has_state(r.sw, LV_STATE_CHECKED);
  if (!r.touched) {
    // Сначала уровень, потом режим: без короткого «неправильного» импульса на линии
    digitalWrite(r.gpio, high ? HIGH : LOW);
    pinMode(r.gpio, OUTPUT);
    r.touched = true;
  }
  digitalWrite(r.gpio, high ? HIGH : LOW);
  showState(r);
}

/// Закрытие: все тронутые пины возвращаем во вход (реле отпускается, линии свободны)
void onClose(lv_event_t*) {
  for (PinRow& r : g_rows) {
    if (r.touched) {
      digitalWrite(r.gpio, LOW);
      pinMode(r.gpio, INPUT);
      r.touched = false;
    }
    lv_obj_clear_state(r.sw, LV_STATE_CHECKED);
    showState(r);
  }
  lv_obj_add_flag(g_root, LV_OBJ_FLAG_HIDDEN);
  if (g_idleTimer) {
    lv_timer_del(g_idleTimer);
    g_idleTimer = nullptr;
  }
  // Пины снова принадлежат термостату: шина датчика и реле поднимаются заново
  thermostat::setServiceMode(false);
}

/// Раз в 5 с: давно не трогали экран — закрыть, как кнопкой «×».
void onIdleCheck(lv_timer_t*) {
  if (lv_disp_get_inactive_time(nullptr) >= IdleCloseMs) onClose(nullptr);
}

}  // namespace

void build() {
  // layer_top — выше всех экранов, как у экрана Wi-Fi
  g_root = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(g_root);
  lv_obj_set_size(g_root, W, H);
  lv_obj_set_style_bg_color(g_root, lv_color_hex(0x10131A), 0);
  lv_obj_set_style_bg_opa(g_root, LV_OPA_COVER, 0);
  lv_obj_clear_flag(g_root, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(g_root, LV_OBJ_FLAG_HIDDEN);

  // Заголовок и кнопка закрытия
  lv_obj_t* title = lv_label_create(g_root);
  lv_label_set_text(title, "GPIO test");
  lv_obj_set_style_text_font(title, &lv_font_montserrat_28, 0);
  lv_obj_align(title, LV_ALIGN_TOP_LEFT, 16, 14);

  lv_obj_t* close = lv_btn_create(g_root);
  lv_obj_set_size(close, 56, 44);
  lv_obj_align(close, LV_ALIGN_TOP_RIGHT, -16, 10);
  lv_obj_t* cl = lv_label_create(close);
  lv_label_set_text(cl, LV_SYMBOL_CLOSE);
  lv_obj_set_style_text_font(cl, &lv_font_montserrat_20, 0);  // символы — только во встроенном шрифте
  lv_obj_center(cl);
  lv_obj_add_event_cb(close, onClose, LV_EVENT_CLICKED, nullptr);

  // Строки: GPIOn + подсказка слева, состояние и переключатель справа
  for (int i = 0; i < ROWS; i++) {
    PinRow& r = g_rows[i];
    lv_obj_t* row = lv_obj_create(g_root);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, W - 32, ROW_H - 8);
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, 72 + i * ROW_H);
    lv_obj_set_style_bg_color(row, lv_color_hex(0x1E2430), 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(row, 16, 0);
    lv_obj_set_style_pad_all(row, 12, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    char name[16];
    snprintf(name, sizeof(name), "GPIO%d", r.gpio);
    lv_obj_t* l = lv_label_create(row);
    lv_label_set_text(l, name);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_28, 0);
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, 0, -4);

    lv_obj_t* hint = lv_label_create(row);
    lv_label_set_text(hint, r.hint);
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(0x9AA3B5), 0);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_LEFT, 0, 2);

    r.sw = lv_switch_create(row);
    lv_obj_set_size(r.sw, 72, 40);
    lv_obj_align(r.sw, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(r.sw, onSwitch, LV_EVENT_VALUE_CHANGED, (void*)(intptr_t)i);

    r.state = lv_label_create(row);
    lv_obj_set_style_text_font(r.state, &lv_font_montserrat_14, 0);
    lv_obj_align(r.state, LV_ALIGN_RIGHT_MID, -84, 0);
    showState(r);
  }

  // Подсказка внизу
  lv_obj_t* help = lv_label_create(g_root);
  lv_label_set_long_mode(help, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(help, W - 32);
  lv_label_set_text(help,
                    "Multimeter: DC volts, black probe on H1 GND.\n"
                    "Toggle a switch and find the H1 pin that follows it.\n"
                    "Thermostat is paused while this screen is open.");
  lv_obj_set_style_text_font(help, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(help, lv_color_hex(0x9AA3B5), 0);
  lv_obj_align(help, LV_ALIGN_BOTTOM_LEFT, 16, -16);
}

void open() {
  // GPIO1/2 — шина датчика, GPIO40 — реле: на время теста термостат их отпускает
  // (реле выключено, нагрев остановлен до закрытия экрана)
  thermostat::setServiceMode(true);
  lv_obj_clear_flag(g_root, LV_OBJ_FLAG_HIDDEN);
  if (!g_idleTimer) g_idleTimer = lv_timer_create(onIdleCheck, 5000, nullptr);
}

}  // namespace gpioscreen
}  // namespace panel
