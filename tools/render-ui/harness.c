// Renders the real OSSM-M5-Remote LVGL screens (src/ui/ui.c) on a computer,
// 320x240 RGB565, for the README. Run render.sh instead of building this directly.
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include "lvgl.h"
#include "ui/ui.h"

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
  lv_refr_now(d);
  char path[512]; snprintf(path, sizeof path, "%s/%s.rgb565", out_dir, name);
  FILE *f = fopen(path, "wb"); fwrite(fb, 2, 320 * 240, f); fclose(f);
  printf("%s\n", path);
}

enum wifi { HIDDEN, GREYED, ENABLED };

static void settings(lv_display_t *d, enum wifi wifi, bool home, const char *status, const char *name) {
  // as setup() in main.cpp restores the saved settings
  lv_obj_add_state(ui_darkmode, LV_STATE_CHECKED);
  lv_obj_add_state(ui_vibrate, LV_STATE_CHECKED);
  // as updateWifiStatus() in main.cpp shows the WiFi option
  if (wifi == HIDDEN) {
    lv_obj_add_flag(ui_homewifi, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ui_wifistatus, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_clear_flag(ui_homewifi, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ui_wifistatus, LV_OBJ_FLAG_HIDDEN);
  }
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

  shot(d, ui_Home, "01-home");
  settings(d, HIDDEN, false, "", "02-not-configured");
  settings(d, GREYED, false, "Checking WiFi...", "03-checking");
  settings(d, GREYED, false, "WiFi not found: direct", "04-not-found");
  settings(d, ENABLED, false, "WiFi available", "05-available");
  settings(d, ENABLED, true, "Searching OSSM...", "06-searching");
  settings(d, ENABLED, true, "OSSM: joining WiFi", "07-joining");
  settings(d, ENABLED, true, "OSSM: 192.168.1.42", "08-connected");
  settings(d, ENABLED, true, "Restart OSSM, then Save", "09-restart");
  settings(d, ENABLED, false, "OSSM: direct", "10-back-direct");
  return 0;
}
