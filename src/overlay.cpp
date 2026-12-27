#include "overlay.h"

#include <lvgl.h>
#include <stdio.h>
#include <string.h>

static const int32_t QR_SIZE = 150;

static lv_obj_t *panel = nullptr;
static void (*onClose)() = nullptr;
static bool locked = false;
static bool viewerPanel = false;

// Parts of the update panel, only valid while it is shown
static lv_obj_t *updateText = nullptr;
static lv_obj_t *updateButton = nullptr;
static lv_obj_t *updateButtonText = nullptr;
static lv_obj_t *updateBar = nullptr;
static lv_obj_t *updateHint = nullptr;
static void (*updatePressed)() = nullptr;
// The pairing panel's result
static lv_obj_t *pairingText = nullptr;

static void closed(lv_event_t *e) {
  if (locked) return;
  overlayHide();
  if (onClose) onClose();
}

void overlayOnClose(void (*callback)()) { onClose = callback; }

static lv_obj_t *createPanel() {
  overlayHide();
  panel = lv_obj_create(lv_layer_top());
  lv_obj_set_size(panel, lv_pct(100), lv_pct(100));
  lv_obj_set_style_radius(panel, 0, 0);
  lv_obj_set_style_border_width(panel, 0, 0);
  lv_obj_set_style_pad_all(panel, 10, 0);
  lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
  lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(panel, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(panel, closed, LV_EVENT_CLICKED, nullptr);
  return panel;
}

static void addQr(lv_obj_t *parent, const char *data) {
  lv_obj_t *qr = lv_qrcode_create(parent);
  lv_qrcode_set_size(qr, QR_SIZE);
  lv_qrcode_set_dark_color(qr, lv_color_black());
  lv_qrcode_set_light_color(qr, lv_color_white());
  lv_qrcode_update(qr, data, strlen(data));
  // A white border keeps it scannable on the dark theme
  lv_obj_set_style_border_color(qr, lv_color_white(), 0);
  lv_obj_set_style_border_width(qr, 6, 0);
  lv_obj_align(qr, LV_ALIGN_LEFT_MID, 0, 0);
}

static lv_obj_t *addText(lv_obj_t *parent, const char *text, const lv_font_t *font, int32_t x, int32_t y, int32_t width) {
  lv_obj_t *label = lv_label_create(parent);
  lv_label_set_text(label, text);
  lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(label, width);
  lv_obj_set_style_text_font(label, font, 0);
  lv_obj_align(label, LV_ALIGN_TOP_LEFT, x, y);
  return label;
}

void overlayShowViewer(const char *url) {
  lv_obj_t *p = createPanel();
  viewerPanel = true;
  addQr(p, url);
  const int32_t x = QR_SIZE + 22, width = 300 - x;
  addText(p, "Live viewer", &lv_font_montserrat_20, x, 10, width);
  addText(p, "Scan with your phone. The link holds the key for the encrypted connection and control.", &lv_font_montserrat_14, x, 42, width);
  addText(p, "Tap, or press a button, to close", &lv_font_montserrat_12, x, 190, width);
}

void overlayShowWifiSetup(const char *joinQr, const char *ssid, const char *password, const char *address) {
  lv_obj_t *p = createPanel();
  addQr(p, joinQr);
  const int32_t x = QR_SIZE + 22, width = 300 - x;
  char text[96];
  addText(p, "WiFi setup", &lv_font_montserrat_20, x, 4, width);
  snprintf(text, sizeof(text), "1. Scan with your phone and join\n%s\npassword %s", ssid, password);
  addText(p, text, &lv_font_montserrat_12, x, 28, width);
  addText(p, "2. Choose your WiFi on the page that opens", &lv_font_montserrat_12, x, 91, width);
  snprintf(text, sizeof(text), "No page? Open\n%s", address);
  addText(p, text, &lv_font_montserrat_12, x, 140, width);
  addText(p, "Then look here.\nTap or press: cancel", &lv_font_montserrat_12, x, 186, width);
}

void overlayShowMessage(const char *title, const char *text) {
  lv_obj_t *p = createPanel();
  addText(p, title, &lv_font_montserrat_24, 10, 40, 280);
  addText(p, text, &lv_font_montserrat_16, 10, 90, 280);
  addText(p, "Tap, or press a button, to close", &lv_font_montserrat_12, 10, 196, 280);
}

static void updateClicked(lv_event_t *e) {
  if (updatePressed) updatePressed();
}

void overlayShowUpdate(const char *version, const char *address, const char *code, void (*onButton)()) {
  lv_obj_t *p = createPanel();
  char text[96];
  updatePressed = onButton;
  snprintf(text, sizeof(text), "Firmware %s", version);
  addText(p, text, &lv_font_montserrat_20, 4, 0, 292);
  updateText = addText(p, "", &lv_font_montserrat_16, 4, 30, 292);

  updateButton = lv_button_create(p);
  lv_obj_set_size(updateButton, 200, 38);
  lv_obj_align(updateButton, LV_ALIGN_TOP_LEFT, 4, 58);
  lv_obj_set_style_bg_color(updateButton, lv_color_hex(0x83247B), 0);
  lv_obj_add_event_cb(updateButton, updateClicked, LV_EVENT_CLICKED, nullptr);
  updateButtonText = lv_label_create(updateButton);
  lv_obj_set_style_text_font(updateButtonText, &lv_font_montserrat_16, 0);
  lv_obj_center(updateButtonText);

  updateBar = lv_bar_create(p);
  lv_obj_set_size(updateBar, 288, 14);
  lv_obj_align(updateBar, LV_ALIGN_TOP_LEFT, 4, 70);
  lv_obj_set_style_bg_color(updateBar, lv_color_hex(0x83247B), LV_PART_INDICATOR);

  if (address) {
    snprintf(text, sizeof(text), "Or send a file from a browser:\n%s\nCode: %s", address, code);
    addText(p, text, &lv_font_montserrat_16, 4, 116, 292);
  }
  updateHint = addText(p, "Tap, or press a button, to close", &lv_font_montserrat_12, 4, 200, 292);
}

static void setShown(lv_obj_t *obj, bool shown) {
  if (shown) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static void setText(lv_obj_t *label, const char *text) {
  // Only when it changed: setting a label's text redraws it
  if (strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
}

void overlaySetUpdate(const char *text, const char *button, int progress, bool busy) {
  if (updateText == nullptr) return;
  locked = busy;
  setText(updateText, text);
  setShown(updateButton, button != nullptr);
  if (button) setText(updateButtonText, button);
  setShown(updateBar, progress >= 0);
  if (progress >= 0) lv_bar_set_value(updateBar, progress, LV_ANIM_OFF);
  setText(updateHint, busy ? "Do not switch the remote off" : "Tap, or press a button, to close");
}

void overlayShowPairing(const char *address, const char *code) {
  lv_obj_t *p = createPanel();
  char text[96];
  addText(p, "Connect OST or OSSM", &lv_font_montserrat_20, 4, 0, 292);
  addText(p, "1. On your computer or phone, open", &lv_font_montserrat_14, 4, 32, 292);
  addText(p, address, &lv_font_montserrat_20, 20, 50, 276);
  snprintf(text, sizeof(text), "2. Enter this code:  %s", code);
  addText(p, text, &lv_font_montserrat_16, 4, 84, 292);
  addText(p, "3. Paste the link of OST (Settings, Phone or tablet) or of the OSSM's viewer", &lv_font_montserrat_14, 4, 110, 292);
  pairingText = addText(p, "", &lv_font_montserrat_16, 4, 152, 292);
  addText(p, "Tap, or press a button, to close", &lv_font_montserrat_12, 4, 202, 292);
}

void overlayShowWeb(const char *address, const char *code, const char *link) {
  lv_obj_t *p = createPanel();
  addQr(p, link);
  const int32_t x = QR_SIZE + 22, width = 300 - x;
  addText(p, "Web setup", &lv_font_montserrat_20, x, 0, width);
  addText(p, "Open in a browser", &lv_font_montserrat_12, x, 32, width);
  addText(p, address, &lv_font_montserrat_16, x, 48, width);
  addText(p, "and enter this code", &lv_font_montserrat_12, x, 90, width);
  addText(p, code, &lv_font_montserrat_24, x, 106, width);
  pairingText = addText(p, "On a phone: scan", &lv_font_montserrat_14, x, 144, width);
  addText(p, "Tap or press to close. The page stays on.", &lv_font_montserrat_12, x, 190, width);
}

void overlaySetWeb(bool used) {
  if (pairingText && used) setText(pairingText, LV_SYMBOL_OK " Connected");
}

void overlaySetPairing(const char *result) {
  if (pairingText) setText(pairingText, result);
}

void overlayHideViewer() {
  if (viewerPanel) overlayHide();
}

void overlayHide() {
  viewerPanel = false;
  locked = false;
  pairingText = nullptr;
  updateText = updateButton = updateButtonText = updateBar = updateHint = nullptr;
  if (panel) {
    // Deferred: this may run from the panel's own click event
    lv_obj_delete_async(panel);
    panel = nullptr;
  }
}

bool overlayVisible() { return panel != nullptr; }
