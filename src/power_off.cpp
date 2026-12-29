#include "power_off.h"

#include <initializer_list>

#include "lvgl.h"
#include <stdio.h>
#include <string.h>

LV_FONT_DECLARE(countdown_digits);

static uint32_t BACK = 0x121016, TEXT = 0xF4F0F7, MUTED = 0xA99FB6, ACCENT = 0xD591D5, TRACK = 0x2F2938;
static const int32_t SIZE = 132, PEN = 10, RING_Y = 47, OFFSET = 73;
static const uint32_t FADE_MS = 220;  // of every new number

static lv_obj_t *root = nullptr, *ring, *number, *noteLabel;

void powerOffTheme(const uint32_t *c) { BACK = c[0], TRACK = c[2], TEXT = c[3], MUTED = c[4], ACCENT = c[5]; }

static lv_obj_t *words(const lv_font_t *font, uint32_t color, const char *value, int32_t y) {
  lv_obj_t *obj = lv_label_create(root);
  lv_obj_set_style_text_font(obj, font, 0);
  lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
  lv_label_set_text(obj, value);
  lv_obj_align(obj, LV_ALIGN_TOP_MID, 0, y);
  return obj;
}

// Draw the foreground last to hide the lower end during each dip.
static lv_obj_t *scene;
static int32_t dip, hipLift;

static void drawActuator(lv_event_t *event) {
  lv_area_t bounds;
  lv_obj_get_coords(scene, &bounds);
  lv_draw_rect_dsc_t rect;
  lv_draw_rect_dsc_init(&rect);
  rect.bg_opa = LV_OPA_COVER;
  auto box = [&](int x, int y, int w, int h, int radius, uint32_t color) {
    lv_area_t area = {bounds.x1 + x, bounds.y1 + y, bounds.x1 + x + w - 1, bounds.y1 + y + h - 1};
    rect.radius = radius;
    rect.bg_color = lv_color_hex(color);
    lv_draw_rect(lv_event_get_layer(event), &rect, &area);
  };

  // The carriage moves upward from the fixed housing.
  const int top = 60 - dip * 34 / 42;
  // Keep the resting contour tucked between the hips.
  auto hipBox = [&](int x, int y, int w, int h, int r, uint32_t color) {
    box(x, y - hipLift, w, h, r, color);
  };
  const int contact = 43 - hipLift;
  const int spread = top >= contact ? 0 : top <= contact - 6 ? 6 : contact - top;
  hipBox(54, 29, 22, 43 - 29, 6, 0xC4775C);
  hipBox(64, 36, 2, 43 - 36, 1, 0x914638);
  const int base = top + 30;
  box(57, base, 16, 100 - base, 2, 0x667380);
  box(60, base, 10, 100 - base, 1, 0xDCE4E9);
  box(62, base, 6, 100 - base, 0, 0x39414E);
  for (int y = base + 8; y < 97; y += 6)
    box(63, y, 4, 2, 0, 0xA8B5C4);
  box(53, base + 1, 24, 6, 2, 0x909CA9);
  box(54, base, 22, 4, 2, ACCENT);
  box(58, top, 14, 34, 7, 0xEE75AB);
  box(57, top, 16, 11, 5, 0xFF99C7);
  box(60, top + 4, 3, 8, 1, 0xFFCCDF);

  hipBox(39, 4, 52, 36, 18, 0xD7886B);
  hipBox(52, 13, 26, 27, 12, 0xC4775C);
  // Curve the foreground around the tip, following its width at contact.
  hipBox(64, 34, 2, 6 - spread / 2, 1, 0x914638);
  if (spread) {
    for (int row = 0; row < 5; ++row) {
      const int gap = spread * (row + 2) / 6;
      hipBox(54, 39 + row, 11 - gap, 1, 0, 0xC4775C);
      hipBox(65 + gap, 39 + row, 11 - gap, 1, 0, 0xC4775C);
      hipBox(64 - gap, 39 + row, 1, 1, 0, 0xA45445);
      hipBox(65 + gap, 39 + row, 1, 1, 0, 0xA45445);
    }
  }
  // Rounded strokes taper from the hips to the knees.
  for (int side : {-1, 1}) {
    auto limb = [&](int x, int y, int endX, int endY, int width, uint32_t color) {
      lv_draw_line_dsc_t line;
      lv_draw_line_dsc_init(&line);
      line.p1.x = bounds.x1 + 65 + side * x;
      line.p1.y = bounds.y1 + y - (y < 84 ? hipLift : 0);
      line.p2.x = bounds.x1 + 65 + side * endX;
      line.p2.y = bounds.y1 + endY - (endY < 84 ? hipLift : 0);
      line.width = width;
      line.round_start = line.round_end = true;
      line.color = lv_color_hex(color);
      lv_draw_line(lv_event_get_layer(event), &line);
    };
    // Continuous inner and outer contours meet at the knee.
    auto leg = [&](int inset, uint32_t color) {
      limb(44 + inset / 2, 84, 61 + inset / 2, 140, 23 - inset, color);
      limb(27 + inset / 2, 36, 61 + inset / 2, 140, 23 - inset, color);
      limb(38 + inset / 2, 34, 44 + inset / 2, 84, 23 - inset, color);
    };
    leg(0, 0xBF7056);
    leg(4, 0xDA8C70);
    leg(10, 0xEBA482);
    limb(22, 24, 28, 31, 43, 0xBE6954);
    limb(21, 24, 30, 30, 41, 0xCE795E);
    limb(21, 23, 31, 30, 39, 0xDB8A6D);
    limb(20, 22, 33, 30, 36, 0xE29676);
    limb(19, 20, 35, 31, 32, 0xEBA482);
    limb(17, 17, 32, 24, 25, 0xF1AC89);
    limb(16, 13, 27, 17, 15, 0xF6B591);
  }

  auto cover = [&](int x, int y, int w, int h, int r, uint32_t color) {
    box(65 + (x - 65) * 4 / 5, 96 + y * 4 / 5, (w * 4 + 2) / 5, (h * 4 + 2) / 5, r * 4 / 5, color);
  };
  // Front cover, based on the KinkyMakers OSSM actuator body.
  cover(42, 2, 46, 49, 5, 0x929BA8);
  cover(40, 14, 50, 37, 7, 0x929BA8);
  cover(35, 23, 60, 30, 12, 0x929BA8);
  cover(44, 4, 42, 43, 4, 0x303644);
  cover(42, 16, 46, 33, 5, 0x303644);
  cover(37, 25, 56, 26, 10, 0x303644);
  cover(39, 27, 52, 22, 9, 0x1D222C);
  cover(45, 12, 40, 3, 1, ACCENT);
  for (int x : {47, 79}) {
    cover(x, 6, 4, 4, 2, 0xC6CDD3);
    cover(x, 44, 4, 4, 2, 0xC6CDD3);
  }
  for (int y : {32, 36, 40}) cover(52, y, 26, 2, 1, 0x566270);
  lv_draw_label_dsc_t label;
  lv_draw_label_dsc_init(&label);
  label.text = "OSSM";
  label.font = &lv_font_montserrat_10;
  label.color = lv_color_hex(0xFFFFFF);
  lv_area_t badge = {bounds.x1 + 49, bounds.y1 + 109, bounds.x1 + 84, bounds.y1 + 121};
  lv_draw_label(lv_event_get_layer(event), &label, &badge);
}

static void build() {
  root = lv_obj_create(lv_layer_sys());
  lv_obj_remove_style_all(root);
  lv_obj_set_size(root, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(root, lv_color_hex(BACK), 0);
  lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
  lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);  // no tap reaches the screen below

  words(&lv_font_montserrat_20, TEXT, "Switching off", 13);
  scene = lv_obj_create(root);
  lv_obj_remove_style_all(scene);
  lv_obj_remove_flag(scene, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(scene, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(scene, 134, 140);
  lv_obj_align(scene, LV_ALIGN_TOP_MID, -77, 42);
  lv_obj_add_event_cb(scene, drawActuator, LV_EVENT_DRAW_MAIN, nullptr);
  ring = lv_arc_create(root);
  lv_obj_remove_style_all(ring);
  lv_obj_remove_flag(ring, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(ring, SIZE, SIZE);
  lv_obj_align(ring, LV_ALIGN_TOP_MID, OFFSET, RING_Y);
  lv_arc_set_rotation(ring, 270);
  lv_arc_set_bg_angles(ring, 0, 360);
  for (lv_part_t part : {LV_PART_MAIN, LV_PART_INDICATOR}) {
    lv_obj_set_style_arc_width(ring, PEN, part);
    lv_obj_set_style_arc_rounded(ring, true, part);
    lv_obj_set_style_arc_color(ring, lv_color_hex(part == LV_PART_MAIN ? TRACK : ACCENT), part);
  }
  number = words(&countdown_digits, TEXT, "", 0);
  words(&lv_font_montserrat_18, TEXT, "Let go to stay on", 187);
  noteLabel = words(&lv_font_montserrat_14, MUTED, "", 213);
}

void powerOffShow(uint32_t left, uint32_t total, const char *note) {
  if (total == 0) return;
  if (!root) build();
  if (left > total) left = total;
  // Counts 6 to 1, a second each
  const uint32_t seconds = left == 0 ? 0 : (left - 1) / 1000 + 1;
  const uint32_t since = seconds * 1000 - left;
  // One smooth dip per second, reaching the bottom at zero.
  const int32_t phase = left % 1000;
  const int32_t nextDip = 21 + 21 * lv_trigo_sin(90 + phase * 360 / 1000) / LV_TRIGO_SIN_MAX;
  // Follow contact with a short delay, then settle while the rail retracts.
  const int32_t follow = lv_trigo_sin(90 + (phase + 60) * 360 / 1000);
  const int32_t nextLift = follow <= 0 ? 0 : (3 * follow + LV_TRIGO_SIN_MAX / 2) / LV_TRIGO_SIN_MAX;
  if (nextDip != dip || nextLift != hipLift) {
    hipLift = nextLift;
    dip = nextDip;
    lv_obj_invalidate(scene);
  }
  char digits[12];
  snprintf(digits, sizeof(digits), "%u", (unsigned)seconds);
  if (strcmp(lv_label_get_text(number), digits)) {
    lv_label_set_text(number, digits);
    lv_obj_align_to(number, ring, LV_ALIGN_CENTER, 0, 0);
  }
  lv_obj_set_style_text_opa(number, since >= FADE_MS ? 255 : 90 + 165 * since / FADE_MS, 0);
  const int32_t angle = left * 360 / total;
  lv_arc_set_angles(ring, 0, angle);
  lv_obj_set_style_arc_opa(ring, angle > 0 ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_INDICATOR);
  if (!note) note = "";
  if (strcmp(lv_label_get_text(noteLabel), note)) lv_label_set_text(noteLabel, note);
}

void powerOffHide() {
  if (!root) return;
  lv_obj_delete(root);
  root = nullptr;
}

bool powerOffVisible() { return root != nullptr; }
