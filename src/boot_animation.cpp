#include "boot_animation.h"

#include <stdio.h>
#include <string.h>

#include <initializer_list>

#include "lvgl.h"

static uint32_t BACK = 0x121016, TEXT = 0xF4F0F7, MUTED = 0xA99FB6, ACCENT = 0xD591D5, FOCUS = 0x83247B, TRACK = 0x2F2938;
static char line[32] = "by kinkyGameIndustry";

void bootAnimationText(const char *text) { snprintf(line, sizeof(line), "%s", text); }

void bootAnimationTheme(const uint32_t *c) {
  BACK = c[0], TRACK = c[2], TEXT = c[3], MUTED = c[4], ACCENT = c[5], FOCUS = c[6];
}

// When each part begins and how long it takes, in ms
static const uint32_t LETTER[] = {0, 220, 380, 540}, LETTER_MS = 480;
static const uint32_t NEXT = 850, NEXT_MS = 450;
static const uint32_t RAIL = 200, STROKE_MS = 640;
static const uint32_t MADE = 1300, KEY_MS = 36;
static const uint32_t FADE = 2750, FADE_MS = 250;

// The letters are drawn as with a pen: O and S from arcs, M from a line
static const int32_t TOP = 40, HEIGHT = 68, PEN = 9;
static const int32_t RAIL_X = 50, RAIL_W = 220, RAIL_Y = 163, ROD_W = 44;
static const lv_point_precise_t M[] = {{5, 63}, {5, 5}, {31, 40}, {57, 5}, {57, 63}};
static const int M_POINTS = sizeof(M) / sizeof(M[0]);

static lv_obj_t *root = nullptr, *arcs[5], *mLine, *next, *rail, *trail, *rod, *made, *versionLabel;
static lv_point_precise_t drawn[M_POINTS];
static lv_timer_t *timer = nullptr;
static uint32_t startedAt = 0;
static bool firstTick = true;

// 0-1000 of a part, slowing down towards its end
static int32_t part(uint32_t ms, uint32_t start, uint32_t length) {
  if (ms <= start) return 0;
  if (ms >= start + length) return 1000;
  int32_t left = 1000 - (int32_t)((ms - start) * 1000 / length);
  return 1000 - left * left / 1000;
}

static lv_obj_t *plain(lv_obj_t *obj) {
  lv_obj_remove_style_all(obj);
  lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
  return obj;
}

static lv_obj_t *bar(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
  lv_obj_t *obj = plain(lv_obj_create(root));
  lv_obj_set_pos(obj, x, y);
  lv_obj_set_size(obj, w, h);
  lv_obj_set_style_radius(obj, h / 2, 0);
  lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
  lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
  return obj;
}

static lv_obj_t *arc(int32_t x, int32_t y, int32_t size) {
  lv_obj_t *obj = plain(lv_arc_create(root));
  lv_obj_set_pos(obj, x, y);
  lv_obj_set_size(obj, size, size);
  lv_obj_set_style_arc_width(obj, PEN, LV_PART_MAIN);
  lv_obj_set_style_arc_color(obj, lv_color_hex(TEXT), LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(obj, true, LV_PART_MAIN);
  lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
  return obj;
}

static lv_obj_t *words(const lv_font_t *font, uint32_t color, const char *value) {
  lv_obj_t *obj = lv_label_create(root);
  lv_obj_set_style_text_font(obj, font, 0);
  lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
  lv_label_set_text(obj, value);
  return obj;
}

static void drawArc(lv_obj_t *obj, int32_t start, int32_t end) {
  if (end <= start) return;
  lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
  // All the way round is 0-360 for LVGL
  if (end - start >= 360) lv_arc_set_bg_angles(obj, 0, 360);
  else lv_arc_set_bg_angles(obj, (start + 720) % 360, (end + 720) % 360);
}

// S: over the top to the middle, then on to the bottom
static void drawS(lv_obj_t *upper, lv_obj_t *lower, int32_t done) {
  int32_t up = done > 500 ? 500 : done, down = done - 500;
  drawArc(upper, 330 - 240 * up / 500, 330);
  if (down > 0) drawArc(lower, 270, 270 + 240 * down / 500);
}

static void drawM(int32_t done) {
  if (done == 0) return;
  // Each of the four strokes takes a quarter
  int count = 1;
  drawn[0] = M[0];
  for (int i = 1; i < M_POINTS && done > (i - 1) * 250; i++) {
    int32_t of = done - (i - 1) * 250;
    if (of > 250) of = 250;
    drawn[i].x = M[i - 1].x + (M[i].x - M[i - 1].x) * of / 250;
    drawn[i].y = M[i - 1].y + (M[i].y - M[i - 1].y) * of / 250;
    count = i + 1;
  }
  lv_line_set_points(mLine, drawn, count);
  lv_obj_invalidate(mLine);
}

bool bootAnimationShow(uint32_t ms) {
  if (!root) return false;
  if (ms >= FADE + FADE_MS) {
    bootAnimationEnd();
    return false;
  }
  drawArc(arcs[0], 270, 270 + 360 * part(ms, LETTER[0], LETTER_MS) / 1000);
  drawS(arcs[1], arcs[2], part(ms, LETTER[1], LETTER_MS));
  drawS(arcs[3], arcs[4], part(ms, LETTER[2], LETTER_MS));
  drawM(part(ms, LETTER[3], LETTER_MS));

  int32_t shown = part(ms, NEXT, NEXT_MS);
  lv_obj_set_style_text_opa(next, 255 * shown / 1000, 0);
  lv_obj_set_style_text_letter_space(next, 1 + 6 * shown / 1000, 0);

  // The rod goes in and out, and stays out at the end
  if (ms > RAIL) {
    uint32_t at = ms - RAIL;
    int stroke = at / STROKE_MS;
    int32_t way = stroke >= 3 ? 1000 : lv_bezier3(at % STROKE_MS * 1024 / STROKE_MS, 0, 100, 924, 1024) * 1000 / 1024;
    int32_t x = (RAIL_W - ROD_W) * (stroke % 2 && stroke < 3 ? 1000 - way : way) / 1000;
    lv_obj_set_x(rod, RAIL_X + x);
    lv_obj_set_width(trail, x + ROD_W / 2);
  }

  // The name is typed
  size_t letters = ms <= MADE ? 0 : (ms - MADE) / KEY_MS + 1;
  if (letters > strlen(line)) letters = strlen(line);
  char typed[sizeof(line)];
  snprintf(typed, sizeof(typed), "%.*s", (int)letters, line);
  if (strcmp(lv_label_get_text(made), typed) != 0) lv_label_set_text(made, typed);

  // Each part by itself: fading them as one needs a lot of memory
  if (ms > FADE) {
    lv_opa_t opa = 255 - 255 * (ms - FADE) / FADE_MS;
    lv_obj_set_style_bg_opa(root, opa, 0);
    for (lv_obj_t *one : arcs) lv_obj_set_style_arc_opa(one, opa, LV_PART_MAIN);
    for (lv_obj_t *one : {rail, trail, rod}) lv_obj_set_style_bg_opa(one, opa, 0);
    for (lv_obj_t *one : {next, made, versionLabel}) lv_obj_set_style_text_opa(one, opa, 0);
    lv_obj_set_style_line_opa(mLine, opa, 0);
  }
  return true;
}

static void tick(lv_timer_t *) {
  // From the first time it is on the screen, not from when it was made
  const uint32_t now = lv_tick_get();
  if (firstTick) {
    startedAt = now;
    firstTick = false;
  }
  bootAnimationShow(now - startedAt);
}

void bootAnimationStart(const char *version, bool byItself) {
  if (root) return;
  root = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(root);
  lv_obj_set_size(root, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(root, lv_color_hex(BACK), 0);
  lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
  lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
  // A tap ends it, and does not reach the screen below
  lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(root, [](lv_event_t *) { bootAnimationEnd(); }, LV_EVENT_CLICKED, nullptr);

  const int32_t SMALL = (HEIGHT + PEN) / 2;
  arcs[0] = arc(32, TOP, HEIGHT);
  for (int i = 0; i < 2; i++) {
    int32_t x = 118 + i * 54;
    arcs[1 + 2 * i] = arc(x, TOP, SMALL);
    arcs[2 + 2 * i] = arc(x, TOP + HEIGHT - SMALL, SMALL);
  }
  mLine = plain(lv_line_create(root));
  lv_obj_set_pos(mLine, 227, TOP);
  lv_obj_set_style_line_width(mLine, PEN, 0);
  lv_obj_set_style_line_color(mLine, lv_color_hex(TEXT), 0);
  lv_obj_set_style_line_rounded(mLine, true, 0);

  next = words(&lv_font_montserrat_24, ACCENT, "NEXT GEN");
  lv_obj_align(next, LV_ALIGN_TOP_MID, 0, 119);
  lv_obj_set_style_text_opa(next, 0, 0);
  rail = bar(RAIL_X, RAIL_Y, RAIL_W, 6, TRACK);
  trail = bar(RAIL_X, RAIL_Y, ROD_W / 2, 6, FOCUS);
  rod = bar(RAIL_X, RAIL_Y - 5, ROD_W, 16, ACCENT);
  made = words(&lv_font_montserrat_18, TEXT, "");
  lv_obj_align(made, LV_ALIGN_TOP_MID, 0, 187);
  versionLabel = words(&lv_font_montserrat_12, MUTED, version);
  lv_obj_align(versionLabel, LV_ALIGN_BOTTOM_MID, 0, -7);

  firstTick = true;
  if (byItself) timer = lv_timer_create(tick, 25, nullptr);
}

bool bootAnimationRuns() { return root != nullptr; }

void bootAnimationEnd() {
  if (!root) return;
  if (timer) lv_timer_delete(timer);
  timer = nullptr;
  // Not in the middle of its own event
  lv_obj_add_flag(root, LV_OBJ_FLAG_HIDDEN);
  lv_obj_delete_async(root);
  root = nullptr;
}
