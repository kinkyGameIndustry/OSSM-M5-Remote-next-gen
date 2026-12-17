// Renders the real OSSM-M5-Remote LVGL screens (src/ui/ui.c) on a computer,
// 320x240 RGB565, for the README. Run render.sh instead of building this directly.
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include "lvgl.h"
#include "ui/ui.h"
#include "language.h"
#include "overlay.h"
#include "ui_ossm.h"

extern "C" {
float maxdepthinmm = 180;
float speedlimit = 300;  // until the OSSM sends its limits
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

static int failed = 0;
static void expect(bool ok, const char *what) {
  if (!ok) {
    fprintf(stderr, "UI check failed: %s\n", what);
    failed++;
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

// as the Home branch of loop() in main.cpp shows the values
static void home(lv_display_t *d, int speed, int depth, int stroke, int sensation, const char *pattern,
                 const char *name) {
  char text[8];
  lv_slider_set_value(ui_homespeedslider, speed, LV_ANIM_OFF);
  snprintf(text, sizeof text, "%6d", speed);
  lv_label_set_text(ui_homespeedvalue, text);
  lv_slider_set_value(ui_homedepthslider, depth, LV_ANIM_OFF);
  snprintf(text, sizeof text, "%6d", depth);
  lv_label_set_text(ui_homedepthvalue, text);
  lv_slider_set_value(ui_homestrokeslider, depth, LV_ANIM_OFF);
  lv_bar_set_start_value(ui_homestrokeslider, depth - stroke, LV_ANIM_OFF);
  snprintf(text, sizeof text, "%6d", stroke);
  lv_label_set_text(ui_homestrokevalue, text);
  lv_slider_set_value(ui_homesensationslider, sensation, LV_ANIM_OFF);
  lv_label_set_text(ui_HomePatternLabel, pattern);
  uiOssmShowSensation(pattern, sensation);
  shot(d, ui_Home, name);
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
  // An OSSM running ossm-rs (detected, see ossm_firmware.h)
  uiOssmApply(true);
  expect(!uiOssmShown(ui_STorqe) && !uiOssmShown(ui_SDepthI) && !uiOssmShown(ui_SDepthF), "ossm-rs: Stroke items hidden");
  expect(uiOssmShown(ui_SPattern) && lv_group_get_obj_count(ui_g_menue) == 2, "ossm-rs: menu group");

  // as applyPatterns() in main.cpp: the OSSM's list (the same as T_PATTERN_OPTIONS)
  lv_roller_set_options(ui_PatternS, T_PATTERN_OPTIONS, LV_ROLLER_MODE_NORMAL);
  lv_roller_set_selected(ui_PatternS, 7, LV_ANIM_OFF);
  lv_label_set_text(ui_HomePatternLabel, "Knot");

  // as updateHomeStatus() in main.cpp
  lv_label_set_text(ui_connect, LV_SYMBOL_WIFI " OSSM");
  lv_obj_set_style_text_color(ui_connect, lv_color_hex(0x5fd38d), 0);
  shot(d, ui_Start, "00-start");
  shot(d, ui_Menue, "00b-menu");
  shot(d, ui_EJECTSettings, "00d-eject");

  // as loop() in main.cpp, with the limits from the OSSM's heartbeat (applyLimits)
  lv_slider_set_range(ui_homespeedslider, 0, 600);
  home(d, 0, 0, 0, 0, "Knot", "01b-home-start");
  home(d, 240, 150, 90, 20, "Knot", "01-home");
  lv_label_set_text(ui_connect, "No OSSM");
  lv_obj_set_style_text_color(ui_connect, lv_color_hex(0x9a9a9a), 0);
  shot(d, ui_Home, "01b-home-no-ossm");
  lv_label_set_text(ui_connect, LV_SYMBOL_WIFI " OSSM");
  lv_obj_set_style_text_color(ui_connect, lv_color_hex(0x5fd38d), 0);
  shot(d, ui_Pattern, "01c-patterns");
  // The fourth value in other patterns, named as in the viewer
  home(d, 240, 150, 90, 40, "Torque", "01d-home-torque");
  home(d, 240, 150, 90, -20, "Stutter", "01e-home-stutter");
  home(d, 240, 150, 90, -60, "Stop'n'Go", "01f-home-stop-n-go");
  home(d, 240, 150, 90, 30, "Half'n'Half", "01g-home-half-n-half");
  home(d, 240, 150, 90, 0, "Robo Stroke", "01h-home-robo-stroke");
  home(d, 240, 150, 90, 0, "Simple Stroke", "01i-home-simple-stroke");
  home(d, 240, 150, 90, 0, "Humanize", "01j-home-humanize");
  home(d, 240, 150, 90, 0, "Knot", "01k-home-knot");

  settings(d, HIDDEN, false, "", "02-not-configured");
  settings(d, ENABLED, false, "Tick to use WiFi", "03-direct");
  settings(d, GREYED, true, "Checking WiFi...", "04-checking");
  settings(d, GREYED, true, "WiFi not found: direct", "05-not-found");
  settings(d, ENABLED, true, "Searching OSSM...", "06-searching");
  settings(d, ENABLED, true, "OSSM: joining WiFi", "07-joining");
  settings(d, ENABLED, true, "OSSM:\n192.168.1.42", "08-connected");
  settings(d, ENABLED, true, "OSSM (saved):\n192.168.1.42", "08b-saved");
  settings(d, ENABLED, true, "Restart OSSM, then Save", "09-restart");
  settings(d, ENABLED, false, "OSSM: direct", "10-back-direct");

  // as the overlay is opened in main.cpp
  overlayShowViewer("http://192.168.1.42/#key=kq3V8xZ0pL2mN7rT4wY9bC1dF6gH5jK8sA2eQ0uI3oP&code=042137");
  shot(d, ui_Home, "11-viewer-qr");
  // The address not known yet: the OSSM's mDNS name
  overlayShowViewer("http://ossm.local/#key=kq3V8xZ0pL2mN7rT4wY9bC1dF6gH5jK8sA2eQ0uI3oP&code=042137");
  shot(d, ui_Home, "11b-viewer-qr-ossm-local");
  overlayShowWifiSetup("WIFI:T:WPA;S:OSSM-Remote;P:58203917;;", "OSSM-Remote", "58203917");
  shot(d, ui_Settings, "12-wifi-setup");
  overlayShowMessage("WiFi saved", "The remote now uses MyNetwork. Tick WiFi and press Save to use it.");
  shot(d, ui_Settings, "13-wifi-saved");
  overlayHide();

  // An OSSM running OSSM-Stroke, or none detected yet: as remote 2.2.0
  uiOssmApply(false);
  expect(uiOssmShown(ui_STorqe) && uiOssmShown(ui_SDepthI) && uiOssmShown(ui_SDepthF), "Stroke: menu items shown");
  expect(lv_group_get_obj_count(ui_g_menue) == 5 && lv_group_get_focused(ui_g_menue) != NULL, "Stroke: menu group");
  expect(strcmp(lv_label_get_text(ui_SensationL), T_SENSATION) == 0, "Stroke: plain Sensation label");
  lv_roller_set_options(ui_PatternS, T_PATTERN_OPTIONS_STROKE, LV_ROLLER_MODE_NORMAL);
  lv_roller_set_selected(ui_PatternS, 2, LV_ANIM_OFF);
  lv_label_set_text(ui_HomePatternLabel, "RoboStroke");
  lv_slider_set_range(ui_homespeedslider, 0, 300);
  shot(d, ui_Menue, "s00b-stroke-menu");
  lv_slider_set_value(ui_homesensationslider, 20, LV_ANIM_OFF);
  shot(d, ui_Home, "s01-stroke-home");
  shot(d, ui_Pattern, "s01c-stroke-patterns");
  shot(d, ui_Torqe, "s00c-stroke-torque");
  // And back: switching works both ways
  uiOssmApply(true);
  expect(!uiOssmShown(ui_STorqe) && lv_group_get_obj_count(ui_g_menue) == 2, "back to ossm-rs");
  printf("%d UI checks failed\n", failed);
  return failed == 0 ? 0 : 1;
}
