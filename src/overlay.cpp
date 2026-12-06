#include "overlay.h"

#include <lvgl.h>
#include <stdio.h>
#include <string.h>

static const int32_t QR_SIZE = 150;

static lv_obj_t *panel = nullptr;
static void (*onClose)() = nullptr;

static void closed(lv_event_t *e) {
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
  addQr(p, url);
  const int32_t x = QR_SIZE + 22, width = 300 - x;
  addText(p, "Live viewer", &lv_font_montserrat_20, x, 10, width);
  addText(p, "Scan with your phone. The link lets it control the OSSM too.", &lv_font_montserrat_14, x, 42, width);
  addText(p, "Or open\nossm.local", &lv_font_montserrat_14, x, 130, width);
  addText(p, "Tap to close", &lv_font_montserrat_12, x, 190, width);
}

void overlayShowWifiSetup(const char *joinQr, const char *ssid, const char *password) {
  lv_obj_t *p = createPanel();
  addQr(p, joinQr);
  const int32_t x = QR_SIZE + 22, width = 300 - x;
  char text[96];
  addText(p, "WiFi setup", &lv_font_montserrat_20, x, 4, width);
  snprintf(text, sizeof(text), "1. Scan to join\n%s\npassword %s", ssid, password);
  addText(p, text, &lv_font_montserrat_14, x, 34, width);
  addText(p, "2. Pick your network on the page that opens", &lv_font_montserrat_14, x, 110, width);
  addText(p, "Tap to cancel", &lv_font_montserrat_12, x, 196, width);
}

void overlayShowMessage(const char *title, const char *text) {
  lv_obj_t *p = createPanel();
  addText(p, title, &lv_font_montserrat_24, 10, 40, 280);
  addText(p, text, &lv_font_montserrat_16, 10, 90, 280);
  addText(p, "Tap to close", &lv_font_montserrat_12, 10, 196, 280);
}

void overlayHide() {
  if (panel) {
    // Deferred: this may run from the panel's own click event
    lv_obj_delete_async(panel);
    panel = nullptr;
  }
}

bool overlayVisible() { return panel != nullptr; }
