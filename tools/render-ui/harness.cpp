// Renders the real OSSM-M5-Remote LVGL screens (src/ui/ui.c) on a computer,
// 320x240 RGB565, for the README. Run render.sh instead of building this directly.
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include "lvgl.h"
#include "ui/ui.h"
#include "language.h"
#include "overlay.h"

extern "C" {
float maxdepthinmm = 180;
float speedlimit = 600;
bool dark_mode = true;   // the remote's default
void screenmachine(lv_event_t *e) {}
void connectbutton(lv_event_t *e) {}
void ejectcreampie(lv_event_t *e) {}
void homebuttonmevent(lv_event_t *e) {}
void setupDepthInter(lv_event_t *e) {}
void setupdepthF(lv_event_t *e) {}
void savepattern(lv_event_t *e) {}
void savesettings(lv_event_t *e) {}
}

// Same as showWifiOption() in main.cpp
static void showWifiOption(bool configured) {
  if (configured) {
    lv_obj_clear_flag(ui_homewifi, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ui_wifistatus, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_x(ui_wifisetup, 250);
    lv_obj_set_width(ui_wifisetup, 62);
    lv_label_set_text(lv_obj_get_child(ui_wifisetup, 0), T_WIFISETUP);
  } else {
    lv_obj_add_flag(ui_homewifi, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ui_wifistatus, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_x(ui_wifisetup, 10);
    lv_obj_set_width(ui_wifisetup, 150);
    lv_label_set_text(lv_obj_get_child(ui_wifisetup, 0), T_WIFISETUP_FIRST);
  }
}

static uint16_t fb[320 * 240];
static uint32_t now_ms = 0;
static const char *out_dir = ".";
static uint32_t tick(void) { return now_ms; }

static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
  const uint16_t *src = (const uint16_t *)px;
  for (int y = a->y1; y <= a->y2; y++)
    for (int x = a->x1; x <= a->x2; x++) fb[y * 320 + x] = *src++;
  lv_display_flush_ready(d);
}

static void shot(lv_display_t *d, lv_obj_t *scr, const char *name) {
  lv_screen_load(scr);
  for (int i = 0; i < 50; i++) { now_ms += 20; lv_timer_handler(); }
  lv_obj_invalidate(scr);
  lv_obj_invalidate(lv_layer_top());
  lv_refr_now(d);
  char path[512]; snprintf(path, sizeof path, "%s/%s.rgb565", out_dir, name);
  FILE *f = fopen(path, "wb"); fwrite(fb, 2, 320 * 240, f); fclose(f);
  printf("%s\n", path);
}

enum wifi_option { HIDDEN, GREYED, ENABLED };

static void settings(lv_display_t *d, wifi_option wifi, bool home, const char *status, const char *name) {
  // as setup() in main.cpp restores the saved settings
  lv_obj_add_state(ui_darkmode, LV_STATE_CHECKED);
  lv_obj_add_state(ui_vibrate, LV_STATE_CHECKED);
  // as updateWifiStatus() in main.cpp shows the WiFi option
  overlayHide();
  showWifiOption(wifi != HIDDEN);
  if (wifi == GREYED) lv_obj_add_state(ui_homewifi, LV_STATE_DISABLED);
  else lv_obj_remove_state(ui_homewifi, LV_STATE_DISABLED);
  if (home) lv_obj_add_state(ui_homewifi, LV_STATE_CHECKED);
  else lv_obj_remove_state(ui_homewifi, LV_STATE_CHECKED);
  lv_label_set_text(ui_wifistatus, status);
  shot(d, ui_Settings, name);
}

int main(int argc, char **argv) {
  if (argc > 1) out_dir = argv[1];
  lv_init();
  lv_tick_set_cb(tick);
  lv_display_t *d = lv_display_create(320, 240);
  static uint16_t buf[320 * 240];
  lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(d, flush);
  ui_init();

  // as applyPatterns() in main.cpp with the list read from an ossm-rs OSSM
  static const char *engine_patterns = "Simple Stroke\nDeeper\nHalf'n'Half\nHammerjack\nHumanize\nInsist\n"
    "Jackhammer\nKnot\nPull\nPush\nRobo Stroke\nStop'n'Go\nStutter\nTeasing Pounding\nTorque\nNone";
  lv_roller_set_options(ui_PatternS, engine_patterns, LV_ROLLER_MODE_NORMAL);
  lv_roller_set_selected(ui_PatternS, 7, LV_ANIM_OFF);
  lv_label_set_text(ui_HomePatternLabel, "Knot");

  // as updateHomeStatus() in main.cpp
  lv_label_set_text(ui_connect, LV_SYMBOL_WIFI " OSSM");
  lv_obj_set_style_text_color(ui_connect, lv_color_hex(0x5fd38d), 0);
  shot(d, ui_Start, "00-start");
  shot(d, ui_Menue, "00b-menu");
  shot(d, ui_Torqe, "00c-torque");
  shot(d, ui_EJECTSettings, "00d-eject");
  shot(d, ui_Home, "01-home");
  lv_label_set_text(ui_connect, "No OSSM");
  lv_obj_set_style_text_color(ui_connect, lv_color_hex(0x9a9a9a), 0);
  shot(d, ui_Home, "01b-home-no-ossm");
  lv_label_set_text(ui_connect, LV_SYMBOL_WIFI " OSSM");
  lv_obj_set_style_text_color(ui_connect, lv_color_hex(0x5fd38d), 0);
  shot(d, ui_Pattern, "01c-patterns");

  settings(d, HIDDEN, false, "", "02-not-configured");
  settings(d, ENABLED, false, "Tick to use WiFi", "03-direct");
  settings(d, GREYED, true, "Checking WiFi...", "04-checking");
  settings(d, GREYED, true, "WiFi not found: direct", "05-not-found");
  settings(d, ENABLED, true, "Searching OSSM...", "06-searching");
  settings(d, ENABLED, true, "OSSM: joining WiFi", "07-joining");
  settings(d, ENABLED, true, "OSSM:\n192.168.1.42", "08-connected");
  settings(d, ENABLED, true, "Restart OSSM, then Save", "09-restart");
  settings(d, ENABLED, false, "OSSM: direct", "10-back-direct");

  // as the overlay is opened in main.cpp
  overlayShowViewer("http://192.168.1.42/#key=kq3V8xZ0pL2mN7rT4wY9bC1dF6gH5jK8sA2eQ0uI3oP&code=042137");
  shot(d, ui_Home, "11-viewer-qr");
  overlayShowWifiSetup("WIFI:T:WPA;S:OSSM-Remote;P:58203917;;", "OSSM-Remote", "58203917");
  shot(d, ui_Settings, "12-wifi-setup");
  overlayShowMessage("WiFi saved", "The remote now uses MyNetwork. Tick WiFi and press Save to use it.");
  shot(d, ui_Settings, "13-wifi-saved");
  overlayHide();
  return 0;
}
