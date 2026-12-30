#include "WifiScreen.h"

#include <lvgl.h>

#include "WifiSetup.h"

namespace panel {
namespace wifiscreen {

namespace {

constexpr int W = 480;
constexpr int H = 480;
constexpr int BAR_H = 64;
constexpr uint32_t AutoOpenAfterMs = 15000;   // не подключились за это время — открыть сами
constexpr uint32_t CloseAfterOkMs = 1500;     // сколько показывать «подключено» перед закрытием
constexpr uint32_t StatusRefreshMs = 400;

lv_obj_t* g_root = nullptr;
lv_obj_t* g_status = nullptr;     // строка состояния под заголовком
lv_obj_t* g_listPage = nullptr;
lv_obj_t* g_list = nullptr;
lv_obj_t* g_pwPage = nullptr;
lv_obj_t* g_pwNet = nullptr;      // «Сеть: …»
lv_obj_t* g_ta = nullptr;         // поле пароля
lv_obj_t* g_kb = nullptr;

wifisetup::Net g_nets[wifisetup::MaxNets];
int g_netCount = 0;
uint32_t g_scanRev = 0xFFFFFFFF;
char g_selSsid[33];
char g_lastStatus[80];
bool g_open = false;
bool g_autoDone = false;
bool g_userConnect = false;       // подключение начато с этого экрана
bool g_closeScheduled = false;
uint32_t g_lastRefresh = 0;

// Символы (Wi-Fi, закрыть, обновить) есть только во встроенных шрифтах LVGL,
// поэтому для них шрифт задаётся явно — даже если основной текст кириллический.
const lv_font_t* SYM = &lv_font_montserrat_20;

lv_obj_t* symbolButton(lv_obj_t* parent, const char* symbol, lv_event_cb_t cb) {
  lv_obj_t* b = lv_btn_create(parent);
  lv_obj_set_size(b, 56, 44);
  lv_obj_t* l = lv_label_create(b);
  lv_label_set_text(l, symbol);
  lv_obj_set_style_text_font(l, SYM, 0);
  lv_obj_center(l);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
  return b;
}

lv_obj_t* textButton(lv_obj_t* parent, const char* text, int w, lv_event_cb_t cb) {
  lv_obj_t* b = lv_btn_create(parent);
  lv_obj_set_size(b, w, 44);
  lv_obj_t* l = lv_label_create(b);
  lv_label_set_text(l, text);
  lv_obj_center(l);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
  return b;
}

void setStatus(const char* text) {
  if (strcmp(text, g_lastStatus) == 0) return;  // не перерисовываем без изменений
  strlcpy(g_lastStatus, text, sizeof(g_lastStatus));
  lv_label_set_text(g_status, text);
}

void showListPage() {
  lv_obj_add_flag(g_pwPage, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(g_listPage, LV_OBJ_FLAG_HIDDEN);
  lv_textarea_set_text(g_ta, "");  // пароль с экрана не оставляем
}

void showPasswordPage(const char* ssid) {
  strlcpy(g_selSsid, ssid, sizeof(g_selSsid));
  char buf[64];
  snprintf(buf, sizeof(buf), "Network: %s", ssid);
  lv_label_set_text(g_pwNet, buf);
  lv_textarea_set_text(g_ta, "");
  lv_textarea_set_password_mode(g_ta, true);
  lv_obj_add_flag(g_listPage, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(g_pwPage, LV_OBJ_FLAG_HIDDEN);
}

void doConnect(const char* ssid, const char* pass) {
  g_userConnect = true;
  g_closeScheduled = false;
  wifisetup::requestConnect(ssid, pass);
  showListPage();
  char buf[64];
  snprintf(buf, sizeof(buf), "Connecting to %s...", ssid);
  setStatus(buf);
}

void closeScreen() {
  g_open = false;
  g_userConnect = false;
  g_closeScheduled = false;
  lv_textarea_set_text(g_ta, "");
  lv_obj_add_flag(g_root, LV_OBJ_FLAG_HIDDEN);
}

// ── Обработчики ──

void onClose(lv_event_t*) { closeScreen(); }

void onRescan(lv_event_t*) {
  wifisetup::requestScan();
  setStatus("Scanning...");
}

void onNetClick(lv_event_t* e) {
  const int i = (int)(intptr_t)lv_event_get_user_data(e);
  if (i < 0 || i >= g_netCount) return;
  if (g_nets[i].secure) showPasswordPage(g_nets[i].ssid);
  else doConnect(g_nets[i].ssid, "");  // открытая сеть — пароль не нужен
}

void onBack(lv_event_t*) { showListPage(); }

void onConnect(lv_event_t*) { doConnect(g_selSsid, lv_textarea_get_text(g_ta)); }

// Галочка на клавиатуре = «Подключить», крестик = «Назад»
void onKeyboard(lv_event_t* e) {
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_READY) onConnect(e);
  else if (code == LV_EVENT_CANCEL) showListPage();
}

void onToggleEye(lv_event_t*) {
  lv_textarea_set_password_mode(g_ta, !lv_textarea_get_password_mode(g_ta));
}

// Закрытие через паузу: пользователь успевает увидеть «Connected»
void onCloseTimer(lv_timer_t*) {
  if (g_open) closeScreen();
}

// ── Список сетей ──

void rebuildList() {
  g_netCount = wifisetup::networks(g_nets, wifisetup::MaxNets);
  lv_obj_clean(g_list);
  if (g_netCount == 0) {
    lv_list_add_text(g_list, "No networks found. Tap refresh.");
    return;
  }
  for (int i = 0; i < g_netCount; i++) {
    char line[64];
    snprintf(line, sizeof(line), "%s  %d dBm%s", g_nets[i].ssid, g_nets[i].rssi,
             g_nets[i].secure ? "" : "  (open)");
    lv_obj_t* b = lv_list_add_btn(g_list, LV_SYMBOL_WIFI, line);
    lv_obj_add_event_cb(b, onNetClick, LV_EVENT_CLICKED, (void*)(intptr_t)i);
  }
}

}  // namespace

void build() {
  // layer_top лежит выше всех экранов и вкладок — экран Wi-Fi перекрывает всё
  g_root = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(g_root);
  lv_obj_set_size(g_root, W, H);
  lv_obj_set_style_bg_color(g_root, lv_color_hex(0x10131A), 0);
  lv_obj_set_style_bg_opa(g_root, LV_OPA_COVER, 0);
  lv_obj_clear_flag(g_root, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(g_root, LV_OBJ_FLAG_HIDDEN);

  // Верхняя полоса: заголовок, «обновить», «закрыть»
  lv_obj_t* title = lv_label_create(g_root);
  lv_label_set_text(title, "Wi-Fi");
  lv_obj_set_style_text_font(title, &lv_font_montserrat_28, 0);
  lv_obj_align(title, LV_ALIGN_TOP_LEFT, 16, 14);

  lv_obj_t* rescan = symbolButton(g_root, LV_SYMBOL_REFRESH, onRescan);
  lv_obj_align(rescan, LV_ALIGN_TOP_RIGHT, -80, 10);
  lv_obj_t* close = symbolButton(g_root, LV_SYMBOL_CLOSE, onClose);
  lv_obj_align(close, LV_ALIGN_TOP_RIGHT, -16, 10);

  g_status = lv_label_create(g_root);
  lv_label_set_long_mode(g_status, LV_LABEL_LONG_DOT);
  lv_obj_set_width(g_status, W - 32);
  lv_label_set_text(g_status, "");
  lv_obj_set_style_text_color(g_status, lv_color_hex(0x9AA3B5), 0);
  lv_obj_align(g_status, LV_ALIGN_TOP_LEFT, 16, BAR_H);

  // Страница со списком сетей
  g_listPage = lv_obj_create(g_root);
  lv_obj_remove_style_all(g_listPage);
  lv_obj_set_size(g_listPage, W, H - BAR_H - 32);
  lv_obj_align(g_listPage, LV_ALIGN_BOTTOM_MID, 0, 0);
  g_list = lv_list_create(g_listPage);
  lv_obj_set_size(g_list, W - 16, lv_pct(100));
  lv_obj_align(g_list, LV_ALIGN_TOP_MID, 0, 0);

  // Страница ввода пароля
  g_pwPage = lv_obj_create(g_root);
  lv_obj_remove_style_all(g_pwPage);
  lv_obj_set_size(g_pwPage, W, H - BAR_H - 32);
  lv_obj_align(g_pwPage, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_clear_flag(g_pwPage, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(g_pwPage, LV_OBJ_FLAG_HIDDEN);

  g_pwNet = lv_label_create(g_pwPage);
  lv_label_set_long_mode(g_pwNet, LV_LABEL_LONG_DOT);
  lv_obj_set_width(g_pwNet, W - 32);
  lv_label_set_text(g_pwNet, "");
  lv_obj_align(g_pwNet, LV_ALIGN_TOP_LEFT, 16, 0);

  g_ta = lv_textarea_create(g_pwPage);
  lv_textarea_set_one_line(g_ta, true);
  lv_textarea_set_password_mode(g_ta, true);
  lv_textarea_set_max_length(g_ta, 64);
  lv_textarea_set_placeholder_text(g_ta, "Password");
  lv_obj_set_size(g_ta, W - 16 - 16 - 64, 48);
  lv_obj_align(g_ta, LV_ALIGN_TOP_LEFT, 16, 32);

  lv_obj_t* eye = symbolButton(g_pwPage, LV_SYMBOL_EYE_OPEN, onToggleEye);
  lv_obj_align(eye, LV_ALIGN_TOP_RIGHT, -16, 34);

  lv_obj_t* back = textButton(g_pwPage, "Back", 150, onBack);
  lv_obj_align(back, LV_ALIGN_TOP_LEFT, 16, 90);
  lv_obj_t* conn = textButton(g_pwPage, "Connect", 150, onConnect);
  lv_obj_align(conn, LV_ALIGN_TOP_RIGHT, -16, 90);

  g_kb = lv_keyboard_create(g_pwPage);
  lv_obj_set_size(g_kb, W, 220);
  lv_obj_align(g_kb, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_keyboard_set_textarea(g_kb, g_ta);
  lv_obj_add_event_cb(g_kb, onKeyboard, LV_EVENT_READY, nullptr);
  lv_obj_add_event_cb(g_kb, onKeyboard, LV_EVENT_CANCEL, nullptr);
}

void open() {
  if (g_open) return;
  g_open = true;
  g_scanRev = 0xFFFFFFFF;  // принудительно перестроить список
  showListPage();
  lv_obj_clear_flag(g_root, LV_OBJ_FLAG_HIDDEN);
  wifisetup::requestScan();
  setStatus("Scanning...");
}

void tick() {
  if (!g_root) return;
  const uint32_t now = millis();

  // Новое устройство: сети нет — сразу показываем настройку
  if (!g_autoDone && now > AutoOpenAfterMs) {
    g_autoDone = true;
    if (!wifisetup::status().connected) open();
  }
  if (!g_open) return;
  if (now - g_lastRefresh < StatusRefreshMs) return;
  g_lastRefresh = now;

  const wifisetup::Status st = wifisetup::status();

  // Новый список сетей — перестраиваем (не во время ввода пароля)
  if (st.scanRev != g_scanRev) {
    g_scanRev = st.scanRev;
    rebuildList();
  }

  char buf[96];
  if (st.attempt == wifisetup::Attempt::Connecting) {
    snprintf(buf, sizeof(buf), "Connecting...");
  } else if (st.attempt == wifisetup::Attempt::Failed) {
    snprintf(buf, sizeof(buf), "Could not connect. Check the password.");
  } else if (st.connected) {
    snprintf(buf, sizeof(buf), "Connected: %s  %s", st.ssid, st.ip);
  } else if (st.scanning) {
    snprintf(buf, sizeof(buf), "Scanning...");
  } else {
    snprintf(buf, sizeof(buf), "Not connected. Choose a network.");
  }
  setStatus(buf);

  // Подключились после попытки с этого экрана — закрываемся через паузу
  if (g_userConnect && st.connected && st.attempt == wifisetup::Attempt::None && !g_closeScheduled) {
    g_closeScheduled = true;
    lv_timer_t* t = lv_timer_create(onCloseTimer, CloseAfterOkMs, nullptr);
    lv_timer_set_repeat_count(t, 1);
  }
}

}  // namespace wifiscreen
}  // namespace panel
