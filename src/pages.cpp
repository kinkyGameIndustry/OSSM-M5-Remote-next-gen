#include "pages.h"

#include <initializer_list>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "language.h"
#include "pattern_examples.h"
#include "sensation.h"
#include "ui/ui.h"

LV_FONT_DECLARE(tile_icons);

extern "C" {
extern float speedlimit;
extern float maxdepthinmm;
}

// ---- Look ----

struct Palette {
  uint32_t back, card, track, text, muted, accent, focus;
};
static const Palette DARK = {0x121016, 0x25202E, 0x453C52, 0xF4F0F7, 0xA99FB6, 0xD591D5, 0x83247B};
static const Palette LIGHT = {0xF3EEF6, 0xFFFFFF, 0xD9CFE0, 0x1C1622, 0x6A5F76, 0x83247B, 0x83247B};
static Palette look = DARK;
static const uint32_t GREEN = 0x23934F, RED = 0xD12F36, WHITE = 0xFFFFFF, GREY = 0x6B6475;

static const int32_t BAR = 26;                      // status bar
static const int32_t KEYS_Y = 200, KEYS_H = 36;     // the three keys
static const int32_t NOTE_H = 22;

static PagesActions act;
static PagesState state;
static bool used = false;
static Page page = Page::Control;
static Page backTo = Page::Menu;  // where Back goes: elsewhere after the right knob or a swipe

static lv_color_t color(uint32_t hex) { return lv_color_hex(hex); }

// Readable on this colour
static uint32_t ink(uint32_t back) {
  uint32_t light = (back >> 16) * 299 + (back >> 8 & 0xFF) * 587 + (back & 0xFF) * 114;
  return light > 160000 ? 0x1C1622 : WHITE;
}

static int forceShown();

// Without the OSSM, or with an error, the lists keep their Home
static bool keyStops() {
  return state.stopNotConfirmed || state.running || (state.stops && (page == Page::Control || state.reconnecting));
}

static void setText(lv_obj_t *label, const char *text) {
  // Only when it changed: setting a label's text redraws it
  if (strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
}

static void setShown(lv_obj_t *obj, bool shown) {
  if (shown == !lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return;
  if (shown) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *box(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t background, int32_t radius) {
  lv_obj_t *obj = lv_obj_create(parent);
  lv_obj_remove_style_all(obj);
  lv_obj_set_pos(obj, x, y);
  lv_obj_set_size(obj, w, h);
  lv_obj_set_style_bg_color(obj, color(background), 0);
  lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(obj, radius, 0);
  lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
  return obj;
}

static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, uint32_t textColor, const char *value = "") {
  lv_obj_t *label = lv_label_create(parent);
  lv_obj_set_style_text_font(label, font, 0);
  lv_obj_set_style_text_color(label, color(textColor), 0);
  lv_label_set_text(label, value);
  return label;
}

// ---- Status bar and keys, the same on both screens ----

struct Frame {
  lv_obj_t *screen, *title, *battery, *batteryFill, *batteryText;
  lv_obj_t *links, *signal, *signalArc[3], *signalDot, *direct, *ossm, *ost, *eye;
  lv_obj_t *key[3], *keyText[3];
  lv_obj_t *hold;  // in the middle key
  lv_obj_t *knob[4];  // what turning does, while the touch screen is off
  int touch;
};
static Frame control, list;

static void keyLeft(lv_event_t *) { pagesLeft(); }
static void keyLeftHold(lv_event_t *) { pagesLeftHold(); }
static void keyMiddleDown(lv_event_t *) { pagesMiddleDown(); }
static void keyMiddleUp(lv_event_t *) { pagesMiddleUp(); }
static void keyMiddleLost(lv_event_t *);
static void keyRight(lv_event_t *) { pagesRight(); }
static void loaded(lv_event_t *e) { screenmachine(e); }

static void openViewer(lv_event_t *) { if (state.viewer) act.viewer(); }

// A row that closes up when one of them is hidden: at the left on Control,
// before the battery on the lists, after their title
static void buildLinks(Frame &f, bool left) {
  const lv_font_t *font = left ? &lv_font_montserrat_14 : &lv_font_montserrat_12;
  f.links = lv_obj_create(f.screen);
  lv_obj_remove_style_all(f.links);
  lv_obj_remove_flag(f.links, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(f.links, LV_SIZE_CONTENT, BAR);
  lv_obj_align(f.links, left ? LV_ALIGN_TOP_LEFT : LV_ALIGN_TOP_RIGHT, left ? 8 : -64, 1);
  lv_obj_set_flex_flow(f.links, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(f.links, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(f.links, left ? 8 : 5, 0);
  if (left) lv_obj_add_event_cb(f.links, openViewer, LV_EVENT_CLICKED, nullptr);
  else lv_obj_remove_flag(f.links, LV_OBJ_FLAG_CLICKABLE);

  f.signal = box(f.links, 0, 0, 20, 16, look.back, 0);
  lv_obj_set_style_bg_opa(f.signal, LV_OPA_TRANSP, 0);
  lv_obj_remove_flag(f.signal, LV_OBJ_FLAG_CLICKABLE);
  for (int i = 0; i < 3; i++) {
    const int32_t radius = 6 + i * 4;
    lv_obj_t *arc = f.signalArc[i] = lv_arc_create(f.signal);
    lv_obj_remove_style_all(arc);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(arc, radius * 2, radius * 2);
    lv_obj_set_pos(arc, 10 - radius, 14 - radius);
    lv_arc_set_bg_angles(arc, 225, 315);
    lv_obj_set_style_arc_width(arc, 2, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_INDICATOR);
  }
  f.signalDot = box(f.signal, 8, 12, 4, 4, look.track, 2);
  lv_obj_remove_flag(f.signalDot, LV_OBJ_FLAG_CLICKABLE);

  f.direct = text(f.links, &lv_font_montserrat_16, look.muted, LV_SYMBOL_BLUETOOTH);
  f.ossm = text(f.links, font, look.muted, "OSSM");
  f.ost = text(f.links, font, look.muted, "OST");
  f.eye = text(f.links, font, 0xD98A1F, LV_SYMBOL_EYE_OPEN);
}

static void buildFrame(Frame &f, bool left) {
  f.screen = lv_obj_create(nullptr);
  lv_obj_remove_flag(f.screen, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(f.screen, color(look.back), 0);
  lv_obj_add_event_cb(f.screen, loaded, LV_EVENT_SCREEN_LOADED, nullptr);

  f.title = text(f.screen, &lv_font_montserrat_16, look.text);
  lv_obj_set_pos(f.title, 10, 5);

  buildLinks(f, left);

  f.battery = box(f.screen, 262, 6, 46, 16, look.track, 4);
  lv_obj_set_style_clip_corner(f.battery, true, 0);
  f.batteryFill = box(f.battery, 0, 0, 0, 16, GREEN, 0);
  f.batteryText = text(f.battery, &lv_font_montserrat_12, WHITE);
  lv_obj_center(f.batteryText);
  box(f.screen, 309, 11, 3, 6, look.track, 1);

  static const lv_event_cb_t pressed[] = {keyLeft, nullptr, keyRight};
  for (int i = 0; i < 3; i++) {
    f.key[i] = box(f.screen, 6 + i * 104, KEYS_Y, 100, KEYS_H, look.focus, 10);
    lv_obj_add_flag(f.key[i], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(f.key[i], LV_OPA_70, LV_STATE_PRESSED);
    if (pressed[i]) lv_obj_add_event_cb(f.key[i], pressed[i], LV_EVENT_SHORT_CLICKED, nullptr);
    if (i == 1) {
      // Fills up while it is held
      f.hold = box(f.key[i], 0, 0, 0, KEYS_H, RED, 10);
      lv_obj_remove_flag(f.hold, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_add_flag(f.hold, LV_OBJ_FLAG_HIDDEN);
    }
    f.keyText[i] = text(f.key[i], &lv_font_montserrat_16, WHITE);
    lv_obj_center(f.keyText[i]);
  }
  for (int i = 0; i < 4; i++) {
    f.knob[i] = text(f.screen, &lv_font_montserrat_12, look.muted);
    lv_label_set_long_mode(f.knob[i], LV_LABEL_LONG_DOT);
    lv_obj_set_size(f.knob[i], 75, 15);
    lv_obj_set_pos(f.knob[i], 6 + i * 78, KEYS_Y - 1);
    lv_obj_set_style_text_align(f.knob[i], LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_flag(f.knob[i], LV_OBJ_FLAG_HIDDEN);
  }
  f.touch = 1;
  lv_obj_add_event_cb(f.key[0], keyLeftHold, LV_EVENT_LONG_PRESSED, nullptr);
  lv_obj_add_event_cb(f.key[1], keyMiddleDown, LV_EVENT_PRESSED, nullptr);
  lv_obj_add_event_cb(f.key[1], keyMiddleUp, LV_EVENT_RELEASED, nullptr);
  lv_obj_add_event_cb(f.key[1], keyMiddleLost, LV_EVENT_PRESS_LOST, nullptr);
}

// Without touch the keys are only names: smaller, each at its own knob or key,
// with what turning the four knobs does above them
static void arrangeKeys(Frame &f) {
  if (f.touch == (int)state.touch) return;
  f.touch = state.touch;
  static const int32_t X[] = {6, 84, 240}, W[] = {75, 153, 75};
  for (int i = 0; i < 3; i++) {
    lv_obj_set_pos(f.key[i], state.touch ? 6 + i * 104 : X[i], state.touch ? KEYS_Y : KEYS_Y + 16);
    lv_obj_set_size(f.key[i], state.touch ? 100 : W[i], state.touch ? KEYS_H : 21);
    lv_obj_set_style_radius(f.key[i], state.touch ? 10 : 6, 0);
    lv_obj_set_style_text_font(f.keyText[i], state.touch ? &lv_font_montserrat_16 : i == 1 ? &lv_font_montserrat_14 : &lv_font_montserrat_12, 0);
  }
  for (int i = 0; i < 4; i++) setShown(f.knob[i], !state.touch);
}

static void setKnobs(Frame &f, const char *one, const char *two, const char *three, const char *four) {
  const char *const names[] = {one, two, three, four};
  for (int i = 0; i < 4; i++) setText(f.knob[i], names[i]);
}

static void setKey(Frame &f, int i, const char *name, uint32_t background) {
  setText(f.keyText[i], name);
  uint32_t name_ = ink(background);
  if (!lv_color_eq(lv_obj_get_style_text_color(f.keyText[i], LV_PART_MAIN), color(name_))) lv_obj_set_style_text_color(f.keyText[i], color(name_), 0);
  setShown(f.key[i], name[0] != '\0');
  lv_color_t wanted = color(background);
  if (!lv_color_eq(lv_obj_get_style_bg_color(f.key[i], LV_PART_MAIN), wanted)) lv_obj_set_style_bg_color(f.key[i], wanted, 0);
}

// Beside the links on Control: what is special now, and the force of Torque
static lv_obj_t *linkNote, *forceText;

static void setTint(lv_obj_t *label, uint32_t tint) {
  if (!lv_color_eq(lv_obj_get_style_text_color(label, LV_PART_MAIN), color(tint))) lv_obj_set_style_text_color(label, color(tint), 0);
}

static const uint32_t LINK_ON = 0x2FA85F, LINK_BUSY = 0xDDB200, LINK_OFF = RED, ORANGE = 0xD98A1F;

// The WiFi symbol of a phone: a dot and three arcs, as many as `bars`
static void updateSignal(Frame &f, int bars, uint32_t tint) {
  lv_color_t dot = color(tint);
  if (!lv_color_eq(lv_obj_get_style_bg_color(f.signalDot, LV_PART_MAIN), dot)) lv_obj_set_style_bg_color(f.signalDot, dot, 0);
  for (int i = 0; i < 3; i++) {
    // Not joined: all of it in that colour, so it stands out
    lv_color_t arc = color(bars == 0 || bars > i + 1 ? tint : look.track);
    if (!lv_color_eq(lv_obj_get_style_arc_color(f.signalArc[i], LV_PART_MAIN), arc)) lv_obj_set_style_arc_color(f.signalArc[i], arc, LV_PART_MAIN);
  }
}

// Settings and what opens from it: only the battery in the top bar
static bool settingsPage() {
  switch (page) {
    case Page::Settings: case Page::Charge: case Page::Sound: case Page::Shortcut: case Page::Quick: case Page::QuickChoice:
    case Page::Swipe: case Page::OssmUpdate: case Page::Updates:
    case Page::Progress: case Page::Connection: case Page::Ossms: case Page::MoreWifi: case Page::Rename: case Page::Setup: return true;  // their titles need the room
    default: return false;
  }
}

// From left to right: the network, the OSSM and OST, each in the colour of its
// own connection, and an eye while OST, another app or remote is in control.
// STOP here always works; for the rest this remote takes over, see main.cpp.
static void updateLink() {
  Frame &f = page == Page::Control ? control : list;
  const bool updating = page == Page::Control && state.ossmUpdate.phase == OssmUpdateView::Phase::Installing;
  setShown(f.links, !updating && !settingsPage());
  char value[48] = "";
  if (updating) snprintf(value, sizeof(value), LV_SYMBOL_DOWNLOAD " Updating the OSSM: %d%%", state.ossmUpdate.progress);
  if (page == Page::Control) {
    setText(control.title, value);
    setTint(control.title, ORANGE);
  }
  if (updating) {
    setText(forceText, "");
    return;
  }

  const uint32_t ossm = state.connected ? LINK_ON : state.reconnecting ? LINK_BUSY : LINK_OFF;
  // Without the home WiFi the two talk directly: the Bluetooth symbol stands
  // for that, although it is ESP-NOW
  const bool wifi = state.wifiInUse || state.wifiJoining || (state.homeWifi && !state.connected);
  setShown(f.signal, wifi);
  setShown(f.direct, !wifi);
  updateSignal(f, state.wifiBars, state.wifiBars > 0 ? LINK_ON : state.wifiJoining ? LINK_BUSY : LINK_OFF);
  setTint(f.direct, ossm);
  // With the device link its place says what it does, until it is gone
  const bool says = (state.connected || state.reconnecting) && state.machine[0];
  setText(f.ossm, says ? state.machine : "OSSM");
  setTint(f.ossm, ossm);

  // Not there when streaming is off, or was never set up
  setShown(f.ost, state.streaming && state.ostPhase != OstPhase::NotPaired);
  const bool ostOn = state.ostPhase == OstPhase::Connected && state.ost.valid;
  // Grey: not looked for until Streaming is opened
  setTint(f.ost, ostOn ? LINK_ON : state.ostPhase == OstPhase::Off ? look.muted : state.ostPhase == OstPhase::Connecting || state.ostPhase == OstPhase::Connected ? LINK_BUSY : LINK_OFF);
  // An error needs its place on Control
  const bool faulty = state.machine[0] ? state.fault[0] : state.torque.fault[0];
  setShown(f.eye, state.connected && !(page == Page::Control && faulty) && (state.operatedBy[0] || (ostOn && state.ost.inControl) || state.torque.phase == TorquePhase::Busy));
  if (page != Page::Control) return;

  const char *special = !state.connected ? "" : faulty ? (state.machine[0] ? state.fault : "Error: restart OSSM")
                        : state.torque.pulling ? "Pulling out" : state.torque.motorOff ? "Motor off" : state.operatedBy;
  setText(linkNote, special);
  setShown(linkNote, special[0] != '\0');
  setTint(linkNote, faulty ? RED : ORANGE);
  // Only while it does something; the note needs its place
  if (state.connected && !special[0] && state.torque.known && state.torque.on) snprintf(value, sizeof(value), "Torque %d%%", forceShown());
  setText(forceText, value);
}

static void updateBattery(Frame &f) {
  setShown(f.battery, state.battery >= 0 || state.noBattery);
  // Missing: empty, with a red outline and cross
  if (lv_obj_get_style_border_width(f.battery, LV_PART_MAIN) != (state.noBattery ? 2 : 0)) {
    lv_obj_set_style_border_color(f.battery, color(RED), 0);
    lv_obj_set_style_border_width(f.battery, state.noBattery ? 2 : 0, 0);
  }
  setTint(f.batteryText, state.noBattery ? RED : WHITE);
  setShown(f.batteryFill, !state.noBattery);
  if (state.noBattery) setText(f.batteryText, LV_SYMBOL_CLOSE);
  if (state.battery < 0 || state.noBattery) return;
  int percent = state.battery > 100 ? 100 : state.battery;
  char value[16];
  if (state.full) snprintf(value, sizeof(value), LV_SYMBOL_OK " Full");
  else snprintf(value, sizeof(value), state.charging ? LV_SYMBOL_CHARGE " %d" : "%d%%", percent);
  setText(f.batteryText, value);
  // Charging: it fills up from the real level, over and over
  int step = state.charging && !state.full ? lv_tick_get() / 500 % 4 : 0;
  int32_t width = 46 * (percent + (100 - percent) * step / 3) / 100;
  if (lv_obj_get_style_width(f.batteryFill, LV_PART_MAIN) != width) lv_obj_set_width(f.batteryFill, width);
  lv_color_t fill = color(state.charging || state.full || percent >= 30 ? GREEN : percent < 15 ? RED : 0xC96F12);
  if (!lv_color_eq(lv_obj_get_style_bg_color(f.batteryFill, LV_PART_MAIN), fill)) lv_obj_set_style_bg_color(f.batteryFill, fill, 0);
}

// ---- Resistance, while Torque is on ----

struct Meter {
  lv_obj_t *frame, *fill, *label;
  int32_t width;
};
static Meter controlMeter, torqueMeter;

static void buildMeter(Meter &m, lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h) {
  m.width = w;
  m.frame = box(parent, x, y, w, h, look.track, 7);
  lv_obj_set_style_clip_corner(m.frame, true, 0);
  m.fill = box(m.frame, 0, 0, 0, h, GREEN, 0);
  m.label = text(m.frame, &lv_font_montserrat_14, look.text);
  lv_obj_center(m.label);
  lv_obj_add_flag(m.frame, LV_OBJ_FLAG_HIDDEN);
}

static bool feels() { return state.torque.known && state.torque.on && state.torque.resistance >= 0; }

// The bar is how far the rod is held back; the words what the OSSM does about it
static void updateMeter(Meter &m, bool shown) {
  setShown(m.frame, shown);
  if (!shown) return;
  const TorqueView &t = state.torque;
  int percent = t.resistance > 100 ? 100 : t.resistance;
  uint32_t tint = percent < 50 ? GREEN : percent < 80 ? 0xC96F12 : RED;
  char value[32];
  switch (t.step) {
    case TorqueStep::Give: snprintf(value, sizeof(value), "Giving way"); break;
    case TorqueStep::Hold: snprintf(value, sizeof(value), "Holding back"); break;
    case TorqueStep::Retry: snprintf(value, sizeof(value), t.attempts < 6 ? "Retry %d of %d" : "Retry %d", t.attempt, t.attempts); break;
    default: snprintf(value, sizeof(value), t.shorter ? "Shorter stroke %d%%" : "Resistance %d%%", percent); break;
  }
  if (t.step != TorqueStep::Push) {
    // Resistance was found: a full bar, whatever the rod does meanwhile
    percent = 100;
    tint = t.step == TorqueStep::Retry ? 0xC96F12 : RED;
  }
  setText(m.label, value);
  int32_t width = m.width * percent / 100;
  if (lv_obj_get_style_width(m.fill, LV_PART_MAIN) != width) lv_obj_set_width(m.fill, width);
  if (!lv_color_eq(lv_obj_get_style_bg_color(m.fill, LV_PART_MAIN), color(tint))) lv_obj_set_style_bg_color(m.fill, color(tint), 0);
}

// ---- Control ----

static lv_obj_t *patternLabel, *noticeText, *speedSlider, *speedValue, *depthValue, *strokeValue, *rangeSlider;
static lv_obj_t *sensationTitle, *sensationText, *sensationSlider, *linkedLabel, *boostBadge, *boostText, *depthHidden;

static lv_obj_t *slider(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t min, int32_t max, lv_slider_mode_t mode) {
  lv_obj_t *obj = lv_slider_create(parent);
  lv_obj_set_pos(obj, x, y);
  lv_obj_set_size(obj, w, 8);
  lv_slider_set_range(obj, min, max);
  lv_slider_set_mode(obj, mode);
  lv_obj_set_ext_click_area(obj, 12);
  lv_obj_set_style_bg_color(obj, color(look.track), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(obj, color(look.focus), LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(obj, color(look.accent), LV_PART_KNOB);
  lv_obj_set_style_pad_all(obj, 5, LV_PART_KNOB);
  return obj;
}

static void openPatterns(lv_event_t *) { pagesOpen(Page::Patterns); }

static void buildControl() {
  buildFrame(control, true);
  lv_obj_t *s = control.screen;
  lv_obj_set_style_text_font(control.title, &lv_font_montserrat_14, 0);
  linkNote = text(control.links, &lv_font_montserrat_12, look.muted);
  forceText = text(s, &lv_font_montserrat_12, look.accent);
  lv_obj_align(forceText, LV_ALIGN_TOP_RIGHT, -66, 7);

  patternLabel = text(s, &lv_font_montserrat_20, look.text);
  lv_obj_set_width(patternLabel, 300);
  lv_label_set_long_mode(patternLabel, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(patternLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(patternLabel, LV_ALIGN_TOP_MID, 0, BAR + 2);
  lv_obj_add_flag(patternLabel, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(patternLabel, openPatterns, LV_EVENT_CLICKED, nullptr);

  buildMeter(controlMeter, s, 162, BAR + 3, 152, 22);

  // For a moment over the pattern's name
  noticeText = text(s, &lv_font_montserrat_14, WHITE);
  lv_obj_set_size(noticeText, 308, 26);
  lv_obj_set_pos(noticeText, 6, BAR + 1);
  lv_obj_set_style_pad_top(noticeText, 5, 0);
  lv_obj_set_style_radius(noticeText, 8, 0);
  lv_obj_set_style_text_align(noticeText, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_bg_color(noticeText, color(0xB8650F), 0);
  lv_obj_set_style_bg_opa(noticeText, LV_OPA_COVER, 0);
  lv_obj_add_flag(noticeText, LV_OBJ_FLAG_HIDDEN);

  // Left and right: the outer knobs
  lv_obj_t *left = box(s, 6, 56, 152, 72, look.card, 10);
  lv_obj_set_pos(text(left, &lv_font_montserrat_14, look.muted, "Speed"), 10, 6);
  speedValue = text(left, &lv_font_montserrat_30, look.text, "0");
  lv_obj_align(speedValue, LV_ALIGN_TOP_LEFT, 10, 20);
  lv_obj_t *unit = text(left, &lv_font_montserrat_12, look.muted, "mm/s");
  lv_obj_align(unit, LV_ALIGN_TOP_RIGHT, -10, 36);
  // While the right knob is held: how much faster the speed changes
  boostBadge = box(left, 100, 6, 42, 26, 0xB8650F, 8);
  boostText = text(boostBadge, &lv_font_montserrat_18, WHITE);
  lv_obj_center(boostText);
  lv_obj_add_flag(boostBadge, LV_OBJ_FLAG_HIDDEN);
  speedSlider = slider(left, 14, 57, 124, 0, (int32_t)speedlimit, LV_SLIDER_MODE_NORMAL);

  lv_obj_t *right = box(s, 162, 56, 152, 72, look.card, 10);
  sensationTitle = text(right, &lv_font_montserrat_14, look.muted, "Sensation");
  lv_obj_set_size(sensationTitle, 134, 18);
  lv_label_set_long_mode(sensationTitle, LV_LABEL_LONG_DOT);
  lv_obj_set_pos(sensationTitle, 10, 6);
  sensationText = text(right, &lv_font_montserrat_20, look.text, "0");
  lv_obj_set_size(sensationText, 134, 24);
  lv_label_set_long_mode(sensationText, LV_LABEL_LONG_DOT);
  lv_obj_set_pos(sensationText, 10, 25);
  sensationSlider = slider(right, 14, 57, 124, -100, 100, LV_SLIDER_MODE_NORMAL);

  // Below: the two middle knobs, depth and stroke in one picture of the rail
  lv_obj_t *rail = box(s, 6, 132, 308, 62, look.card, 10);
  lv_obj_set_pos(text(rail, &lv_font_montserrat_14, look.muted, "Stroke"), 10, 11);
  strokeValue = text(rail, &lv_font_montserrat_24, look.text, "0");
  lv_obj_set_pos(strokeValue, 66, 4);
  linkedLabel = text(rail, &lv_font_montserrat_14, look.accent, LV_SYMBOL_LOOP);
  lv_obj_align(linkedLabel, LV_ALIGN_TOP_MID, 0, 10);
  depthValue = text(rail, &lv_font_montserrat_24, look.text, "0");
  lv_obj_align(depthValue, LV_ALIGN_TOP_RIGHT, -10, 4);
  lv_obj_set_pos(text(rail, &lv_font_montserrat_14, look.muted, "Depth"), 180, 11);
  rangeSlider = slider(rail, 14, 44, 280, 0, (int32_t)maxdepthinmm, LV_SLIDER_MODE_RANGE);

  // The control loop also keeps a slider for the depth alone
  depthHidden = slider(s, 0, 0, 10, 0, (int32_t)maxdepthinmm, LV_SLIDER_MODE_NORMAL);
  lv_obj_add_flag(depthHidden, LV_OBJ_FLAG_HIDDEN);
}

// Keep both lines above the slider knob, including "-100%, out faster".
static void fitEffect(lv_obj_t *label, const char *value, int centerY) {
  if (!strcmp(lv_label_get_text(label), value)) return;
  static const lv_font_t *fonts[] = {&lv_font_montserrat_20, &lv_font_montserrat_16,
                                     &lv_font_montserrat_14, &lv_font_montserrat_12};
  for (const auto *font : fonts) {
    if (label == sensationTitle && lv_font_get_line_height(font) > 18) continue;
    lv_point_t size;
    lv_text_get_size(&size, value, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (size.x > 134 && font != &lv_font_montserrat_12) continue;
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_height(label, size.y);
    lv_obj_set_y(label, centerY - size.y / 2);
    break;
  }
  setText(label, value);
}

void pagesShowSensation(const char *pattern, int value, bool known) {
  fitEffect(sensationTitle, sensationInert(pattern) ? "Sensation" : sensationName(pattern), 14);
  char shown[24] = "Not used";
  if (!sensationInert(pattern)) {
    if (known) sensationValue(pattern, value, shown, sizeof(shown));
    else strcpy(shown, "--");
  }
  fitEffect(sensationText, shown, 37);
}

// ---- Lists ----

static const int MAX_ROWS = 40;

struct Row {
  uint8_t id;
  const char *icon;
  char label[40];
  char value[40];
  bool enabled;
};

enum RowId : uint8_t {
  ROW_NONE, ROW_RETRACT, ROW_PATTERNS, ROW_TORQUE, ROW_STREAMING, ROW_WIFI, ROW_VIEWER, ROW_SETTINGS,
  ROW_PAIR, ROW_WEB, ROW_ON, ROW_FORCE, ROW_PROFILE,
  ROW_PLAY, ROW_SKIP, ROW_SCENE, ROW_LIMITS, ROW_LIMIT, ROW_VOTE = ROW_LIMIT + OST_LIMITS, ROW_WHEEL, ROW_CLEAR,
  ROW_MORE, ROW_HOMEWIFI, ROW_RETRY, ROW_NETWORK, ROW_IMPROV,
  ROW_RECONNECT, ROW_STATUS, ROW_PROGRESS, ROW_OSSMS, ROW_SEARCH, ROW_FORGET, ROW_ERASE,
  ROW_CANCEL, ROW_READY, ROW_AGAIN, ROW_DIRECT,
  ROW_USE_OST, ROW_SHORTCUT, ROW_VIBRATE, ROW_SOUND, ROW_VOLUME, ROW_TUNE, ROW_FULL, ROW_MUTE, ROW_BRIGHTNESS, ROW_SWIPE, ROW_BOOST, ROW_TOUCH, ROW_DARK, ROW_CHARGE, ROW_ADDONS, ROW_EJECT, ROW_UPDATES, ROW_UPDATE, ROW_OSSM_UPDATE, ROW_VERSION, ROW_INSTALL, ROW_BUSY,
  ROW_RENAME, ROW_SETUP, ROW_NEXT, ROW_USE, ROW_WIFI_ON, ROW_WITHOUT,
  ROW_APPS, ROW_ADD_APP, ROW_LINK, ROW_REQUEST, ROW_NEWKEY, ROW_CLOSE, ROW_APP, ROW_LASTAPP = ROW_APP + APPS_MAX - 1,
  ROW_INFO,    // only to read
  ROW_CHOICE,  // one of a list of names: its place is the row's
};

static Row rows[MAX_ROWS];
static int rowCount = 0;
static int focused = 0;
static int shownFocus = -1;    // scrolled to
static uint8_t remembered = ROW_NONE;  // menu items can appear or disappear
static Page builtPage = Page::Control;
static int builtCount = -1;
static uint8_t builtIds[MAX_ROWS];
static lv_obj_t *note, *area, *progressBar, *progressText, *progressSpinner;
static lv_obj_t *rowBox[MAX_ROWS], *rowIcon[MAX_ROWS], *rowLabel[MAX_ROWS], *rowValue[MAX_ROWS];
static char noteText[96];

static Row &addRow(uint8_t id, const char *label, const char *value = "", bool enabled = true, const char *icon = nullptr) {
  Row &row = rows[rowCount < MAX_ROWS ? rowCount++ : MAX_ROWS - 1];
  row.id = id;
  row.icon = icon;
  row.enabled = enabled;
  snprintf(row.label, sizeof(row.label), "%s", label);
  snprintf(row.value, sizeof(row.value), "%s", value);
  return row;
}

static const char *onOff(bool on) { return on ? "On" : "Off"; }

// The name at `index` of names separated by '\n'
static bool nameAt(const char *names, int index, char *out, size_t size) {
  const char *line = names;
  for (; index > 0; index--) {
    line = strchr(line, '\n');
    if (!line) return false;
    line++;
  }
  const char *end = strchr(line, '\n');
  size_t len = end ? (size_t)(end - line) : strlen(line);
  if (len == 0) return false;
  if (len >= size) len = size - 1;
  memcpy(out, line, len);
  out[len] = '\0';
  return true;
}

static void addChoices(const char *names, int selected) {
  char name[64];
  for (int i = 0; i < MAX_ROWS && nameAt(names, i, name, sizeof(name)); i++) {
    char shown[64];
    ostPlainText(name, shown, sizeof(shown));
    addRow(ROW_CHOICE, shown, i == selected ? LV_SYMBOL_OK : "");
  }
}


static const char *torqueNote() {
  if (state.torque.message[0]) return state.torque.message;
  switch (state.torque.phase) {
    case TorquePhase::NotPaired: return "Needs the OSSM's key once.";
    case TorquePhase::NoWifi: return "Torque needs the home WiFi.";
    case TorquePhase::Connecting: return "Connecting to the OSSM...";
    case TorquePhase::Busy: return "Someone else controls the OSSM.";
    case TorquePhase::Unsupported: return "This OSSM has no Torque.";
    case TorquePhase::Failed: return "The OSSM does not answer.";
    case TorquePhase::Ready: return "Holds back when it meets resistance.";
  }
  return "";
}

static const char *streamingNote() {
  if (state.ostMessage[0]) return state.ostMessage;
  switch (state.ostPhase) {
    case OstPhase::NotPaired: return "Control OST from this remote.";
    case OstPhase::NoWifi: return "OST needs the home WiFi.";
    case OstPhase::Denied: return "OST took the access away.";
    case OstPhase::Off:
    case OstPhase::Connecting: return "Connecting to OST...";
    case OstPhase::Connected: break;
  }
  if (!state.ost.valid) return "Connecting to OST...";
  static char shown[96];
  ostSummary(state.ost, shown, sizeof(shown));
  return shown;
}

static const Page SHORTCUTS[] = {Page::Patterns, Page::Torque, Page::Wifi, Page::Settings, Page::Streaming};
static const int SHORTCUT_COUNT = 5;

static const Page SWIPES[] = {Page::Control, Page::Quick, Page::Patterns, Page::Torque, Page::Wifi, Page::Settings, Page::Streaming};
static const int SWIPE_COUNT = 7;

static int swipe() {
  int i = state.swipe;
  return i < 0 || i >= SWIPE_COUNT || (SWIPES[i] == Page::Streaming && !state.streaming) ? 1 : i;
}

static const int32_t PROGRESS_H = 84;  // the text above the tiles
// The question of the first start is a list, its other steps say something
static bool asksUse() { return page == Page::Setup && state.setup == SetupStep::Use; }
static bool hasText() { return page == Page::Progress || page == Page::AddApp || (page == Page::Setup && !asksUse()); }
static bool hasTiles() { return page == Page::Menu || page == Page::Quick || hasText(); }

// ---- The first start ----

static const char *setupTitle() {
  static char shown[48];
  switch (state.setup) {
    case SetupStep::Find:
      if (!state.setupFound) return "Welcome";
      // fall through
    case SetupStep::Name:
      snprintf(shown, sizeof(shown), "Found %s", state.ossmFull);
      return shown;
    case SetupStep::Use: return "How will you use it?";
    case SetupStep::Wifi: return "Your WiFi";
    case SetupStep::Phone: return "Your phone";
    case SetupStep::Ost: return "Connect OST";
    default: return "Ready";
  }
}

static const char *setupText() {
  switch (state.setup) {
    case SetupStep::Find: return state.setupFound ? "One moment." : "Switch on your OSSM and keep it near. This remote finds it by itself.";
    case SetupStep::Name: return state.ownName[0] ? "Keep this name, or change it?" : "Give it a name? You see it on this remote, on your phone and in OST.";
    case SetupStep::Wifi:
      return state.progress.active ? "The remote and the OSSM are changing to your WiFi."
             : state.wifiConfigured ? "This needs your home WiFi, and the remote and the OSSM are not both on it now."
                                    : "This needs your home WiFi. With your phone you choose the network once, for the remote and the OSSM.";
    case SetupStep::Phone:
      return state.viewer ? "Scan the QR code with your phone, on the same WiFi, to follow and control the OSSM. Later: Menu, Viewer."
                          : "The live view does not answer yet. Later you find its QR code here: Menu, Viewer.";
    case SetupStep::Ost: return "OST runs on a computer on your WiFi. You compare a code, nothing to type. Later: Settings, Add-ons.";
    default: return "Turn the knobs: speed, depth, stroke.\nMiddle key: START and STOP.\nPress the left knob: menu.\nLater: Settings, Set up again.";
  }
}

// ---- Letting an app in ----

static bool addingApp() { return state.apps.step == AppStep::Opening || state.apps.step == AppStep::Open || state.apps.step == AppStep::Asked; }

static const char *addAppTitle() {
  // A question stands over this page: not the title of how it went before
  if (state.apps.request.number) return "Connect OST";
  if (state.apps.step == AppStep::Done) return "Connected";
  if (state.apps.step != AppStep::Ended) return "Connect OST";
  switch (state.apps.end) {
    case AppEnd::Refused: return "Refused";
    case AppEnd::Expired:
    case AppEnd::NoApp: return "Too late";
    case AppEnd::Moving: return "Machine not ready";
    case AppEnd::NoKey: return "The key is needed first";
    case AppEnd::NoAnswer: return "No answer";
    default: return "Not connected";
  }
}

static const char *addAppText() {
  static char shown[200];
  const AppsView &a = state.apps;
  const char *ossm = state.ossmName[0] ? state.ossmName : "the OSSM";
  const char *app = a.name[0] ? a.name : "The app";
  switch (a.step) {
    case AppStep::Opening: return "One moment, asking the OSSM.";
    case AppStep::Open:
      snprintf(shown, sizeof(shown), "On your computer, open OST and choose Add OSSM. Pick %s%s%s.\nOpen for %d:%02d.", ossm,
               state.ossmAddress[0] ? ", or type " : "", state.ossmAddress, a.window / 60, a.window % 60);
      return shown;
    case AppStep::Asked:
      snprintf(shown, sizeof(shown), "%s asks to connect.", app);
      return shown;
    case AppStep::Done:
      snprintf(shown, sizeof(shown), "%s now shows what the OSSM does. To move it, it asks here first.", app);
      return shown;
    case AppStep::Ended: break;
    default:
      return a.ready ? "OST runs on a computer on your WiFi. You compare a code, nothing to type."
                     : "OST reaches the OSSM over your home WiFi, and the OSSM is not on it now.";
  }
  switch (a.end) {
    case AppEnd::Refused:
      snprintf(shown, sizeof(shown), "%s got no access.", app);
      return shown;
    case AppEnd::Expired: return "Nobody answered within a minute. Nothing was changed.";
    case AppEnd::GaveUp: return "The app stopped before it was allowed. Nothing was changed.";
    case AppEnd::NoApp: return "No app asked within 2 minutes. Is OST open, on the same WiFi?";
    case AppEnd::Moving: return "This only works while the machine stands still. Stop it and try again.";
    case AppEnd::NoKey: return "This remote does not know the OSSM's key yet. Set up the WiFi again once, then it does.";
    default: return "The OSSM does not answer. Is it switched on and near?";
  }
}
static const char *brightnessName() { return state.brightness == 0 ? "Low" : state.brightness == 1 ? "Normal" : "High"; }

// The chosen one; the patterns when it is not there (streaming switched off)
static int shortcut() {
  int i = state.shortcut;
  return i < 0 || i >= SHORTCUT_COUNT || (SHORTCUTS[i] == Page::Streaming && !state.streaming) ? 0 : i;
}

// ---- Comfort limits of OST, changed while the show runs ----

static const char *const LIMIT_NAMES[OST_LIMITS] = {"Speed", "Maximum depth", "Stroke length", "Minimum depth"};
static const uint32_t LIMIT_SEND_MS = 250;   // after the last turn
static const uint32_t LIMIT_KEEP_MS = 2500;  // until OST shows the new value
static struct {
  int percent;
  uint32_t at;
  bool changed, sent;
} limitEdit[OST_LIMITS];

static int limitShown(int limit) { return limitEdit[limit].changed ? limitEdit[limit].percent : state.ost.limits[limit]; }

static bool mayLimit(int limit) {
  return state.ostPhase == OstPhase::Connected && state.ost.valid && state.ost.mayLimit && state.ost.limits[limit] >= 0;
}

static void setLimit(int limit, int percent) {
  if (!mayLimit(limit)) return;
  int shown[OST_LIMITS];
  for (int i = 0; i < OST_LIMITS; i++) shown[i] = limitShown(i);
  limitEdit[limit] = {ostLimitClamp(shown, limit, percent), lv_tick_get(), true, false};
}

static void sendLimits() {
  for (int i = 0; i < OST_LIMITS; i++) {
    auto &edit = limitEdit[i];
    if (!edit.changed) continue;
    uint32_t since = lv_tick_elaps(edit.at);
    if (!mayLimit(i)) edit.changed = false;
    else if (!edit.sent) {
      if (since < LIMIT_SEND_MS) continue;
      act.limit(i, edit.percent);
      edit.sent = true;
      edit.at = lv_tick_get();
    } else if (state.ost.limits[i] == edit.percent || since > LIMIT_KEEP_MS) {
      edit.changed = false;  // taken, or refused: what OST says counts
    }
  }
}

// ---- Force of Torque, with the left knob held ----

static const uint32_t FORCE_SHOWN_MS = 1500;
static struct {
  int percent;
  uint32_t at;  // the last turn
  bool changed, sent;
} forceEdit;
static bool turnedForce = false;
static lv_obj_t *forceBox = nullptr, *forceValue, *forceBar, *forceNote;

static bool mayForce() { return state.torque.phase == TorquePhase::Ready && state.torque.known; }
static int forceShown() { return forceEdit.changed ? forceEdit.percent : state.torque.force; }
static const char *torqueNote();

static void hideForce() {
  if (forceBox) lv_obj_delete(forceBox);
  forceBox = nullptr;
}

static void drawForce() {
  if (!forceBox) {
    forceBox = box(lv_layer_top(), 30, 62, 260, 96, look.card, 14);
    lv_obj_remove_flag(forceBox, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_border_width(forceBox, 2, 0);
    lv_obj_set_style_border_color(forceBox, color(look.accent), 0);
    lv_obj_align(text(forceBox, &lv_font_montserrat_18, look.text, "Force"), LV_ALIGN_TOP_LEFT, 14, 12);
    forceValue = text(forceBox, &lv_font_montserrat_24, look.accent);
    lv_obj_align(forceValue, LV_ALIGN_TOP_RIGHT, -14, 8);
    forceBar = lv_bar_create(forceBox);
    lv_obj_set_size(forceBar, 228, 10);
    lv_obj_align(forceBar, LV_ALIGN_TOP_MID, 0, 46);
    lv_obj_set_style_bg_color(forceBar, color(look.track), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(forceBar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(forceBar, color(look.accent), LV_PART_INDICATOR);
    forceNote = text(forceBox, &lv_font_montserrat_14, look.muted);
    lv_obj_set_width(forceNote, 232);
    lv_label_set_long_mode(forceNote, LV_LABEL_LONG_DOT);
    lv_obj_set_height(forceNote, 18);
    lv_obj_set_style_text_align(forceNote, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(forceNote, LV_ALIGN_TOP_MID, 0, 66);
  }
  char value[12] = "-";
  if (mayForce()) snprintf(value, sizeof(value), "%d%%", forceShown());
  setText(forceValue, value);
  lv_bar_set_value(forceBar, mayForce() ? forceShown() : 0, LV_ANIM_OFF);
  setText(forceNote, !mayForce() || state.torque.message[0] ? torqueNote() : state.torque.on ? "Lower is gentler" : "Torque is off");
}

static bool updatingOssm() { return state.ossmUpdate.phase == OssmUpdateView::Phase::Installing; }

// Stored by one-based position in QuickTiles. Append new choices at the end.
static const struct QuickItem {
  RowId id;
  const char *name, *icon, *choice;
} quickItems[] = {
  {ROW_ON, "Torque", LV_SYMBOL_REFRESH, "Torque on/off"},
  {ROW_MUTE, "Sound", LV_SYMBOL_VOLUME_MAX, "Sound on/off"},
  {ROW_BRIGHTNESS, "Screen", LV_SYMBOL_IMAGE, "Brightness"},
  {ROW_LIMITS, "Limits", LV_SYMBOL_VIDEO, "Streaming limits"},
  {ROW_SETTINGS, "Settings", LV_SYMBOL_SETTINGS},
  {ROW_PATTERNS, "Patterns", LV_SYMBOL_LIST},
  {ROW_VOLUME, "Volume", LV_SYMBOL_VOLUME_MID},
  {ROW_TUNE, "Boot sound", LV_SYMBOL_AUDIO},
  {ROW_FULL, "Full alert", LV_SYMBOL_BELL, "Battery full sound"},
  {ROW_VIBRATE, "Vibrate", LV_SYMBOL_BELL},
  {ROW_DARK, "Dark mode", LV_SYMBOL_IMAGE},
  {ROW_FORCE, "Force", LV_SYMBOL_REFRESH},
  {ROW_BOOST, "Boost", LV_SYMBOL_UP, "Speed boost"},
  {ROW_WIFI, "Connections", LV_SYMBOL_WIFI},
  {ROW_STREAMING, "Streaming", LV_SYMBOL_VIDEO},
  {ROW_VIEWER, "Viewer", LV_SYMBOL_EYE_OPEN},
  {ROW_TORQUE, "Torque menu", LV_SYMBOL_LIST},
  {ROW_SOUND, "Sounds", LV_SYMBOL_AUDIO, "Sound settings"},
  {ROW_WEB, "Web", LV_SYMBOL_SETTINGS, "Web settings"},
  {ROW_UPDATES, "Updates", LV_SYMBOL_DOWNLOAD},
};
static_assert(sizeof(quickItems) / sizeof(QuickItem) <= MAX_ROWS, "Too many quick choices");
static int quickSlot = 0;
static bool editQuick = false;
static Page quickLink = Page::Control;

static bool quickAvailable(RowId id) {
  switch (id) {
    case ROW_MUTE: case ROW_VOLUME: case ROW_TUNE: case ROW_FULL: case ROW_SOUND: return state.canSound;
    case ROW_STREAMING: case ROW_LIMITS: return state.streaming;
    case ROW_VIEWER: return state.viewer;
    case ROW_VIBRATE: return state.canVibrate;
    default: return true;
  }
}

static const QuickItem &quickItem(int slot) {
  unsigned key = state.quick.slots[slot];
  if (key && key <= sizeof(quickItems) / sizeof(QuickItem)) return quickItems[key - 1];
  if (slot == 1 && !state.canSound) return quickItems[13]; // WiFi
  if (slot == 3 && !state.streaming) return quickItems[15]; // Viewer
  return quickItems[slot];
}

static void addQuickTile(const QuickItem &item) {
  if (item.id == ROW_VIEWER && !state.viewer) {
    // Preserve the saved slot and allow a long press to reassign it.
    addRow(ROW_NONE, "Offline", "", false, LV_SYMBOL_MINUS);
    return;
  }
  Row &r = addRow(item.id, item.id == ROW_TORQUE ? "Torque" : item.name, "", true, item.icon);
  if (!quickAvailable(item.id)) {
    r.enabled = false;
    strcpy(r.value, "Off");
    return;
  }
  const char *value = "";
  switch (item.id) {
    case ROW_ON: case ROW_FORCE:
      r.enabled = state.torque.phase == TorquePhase::Ready && state.torque.known;
      if (!state.torque.known) value = "-";
      else if (item.id == ROW_ON) value = onOff(state.torque.on);
      else { snprintf(r.value, sizeof(r.value), "%d%%", forceShown()); return; }
      break;
    case ROW_MUTE:
      if (!state.sound) r.icon = LV_SYMBOL_MUTE;
      value = onOff(state.sound > 0);
      break;
    case ROW_BRIGHTNESS: value = brightnessName(); break;
    case ROW_LIMITS:
      value = "Streaming";
      r.enabled = state.ostPhase == OstPhase::Connected && state.ost.valid;
      break;
    case ROW_VOLUME:
      value = state.volume == 0 ? "Low" : state.volume == 1 ? "Medium" : "High";
      r.enabled = state.sound || state.tune || state.fullSound;
      break;
    case ROW_TUNE: value = onOff(state.tune); break;
    case ROW_FULL: value = onOff(state.fullSound); break;
    case ROW_VIBRATE: value = onOff(state.vibrate); break;
    case ROW_DARK: value = onOff(state.dark); r.enabled = !state.running; break;
    case ROW_BOOST: value = state.boost == 3 ? "3x" : state.boost == 2 ? "2x" : "Off"; break;
    case ROW_WIFI: value = state.homeWifi ? "Home" : "Direct"; break;
    case ROW_TORQUE: value = "Menu"; break;
    case ROW_VIEWER: value = "QR code"; break;
    case ROW_PATTERNS: nameAt(state.patterns, state.pattern, r.value, sizeof(r.value)); return;
    default: break;
  }
  snprintf(r.value, sizeof(r.value), "%s", value);
}

// Also what is needed to use it from here
static void addConnectOst() {
  if (state.apps.supported) addRow(ROW_APPS, "Apps", LV_SYMBOL_RIGHT, !state.progress.active);
  else addRow(ROW_PAIR, "Connect OST", LV_SYMBOL_RIGHT, !state.progress.active);
}

static void describe() {
  rowCount = 0;
  noteText[0] = '\0';
  char value[40];
  switch (page) {
    case Page::Control: break;
    case Page::Menu: {
      if (!nameAt(state.patterns, state.pattern, value, sizeof(value))) value[0] = '\0';
      addRow(ROW_PATTERNS, "Patterns", value, true, LV_SYMBOL_LIST);
      if (!state.torque.known) snprintf(value, sizeof(value), "%s", state.torque.phase == TorquePhase::NotPaired ? "Set up" : "");
      else if (state.torque.on) snprintf(value, sizeof(value), "On, %d%%", state.torque.force);
      else snprintf(value, sizeof(value), "Off");
      addRow(ROW_TORQUE, "Torque", value, true, LV_SYMBOL_REFRESH);
      const char *live = state.ostPhase == OstPhase::NotPaired ? "Set up"
                         : state.ostPhase != OstPhase::Connected || !state.ost.valid ? "" : state.ost.held ? "Paused" : "Active";
      if (state.streaming) addRow(ROW_STREAMING, "Streaming", live, true, LV_SYMBOL_VIDEO);
      if (state.canPullOut) addRow(ROW_RETRACT, "Pull out", "", true, LV_SYMBOL_LEFT);
      addRow(ROW_WIFI, "Connections", !state.wifiConfigured ? "Set up" : state.homeWifi ? "Home" : "Direct", true, LV_SYMBOL_WIFI);
      if (state.viewer) addRow(ROW_VIEWER, "Viewer", "QR code", true, LV_SYMBOL_EYE_OPEN);
      addRow(ROW_SETTINGS, "Settings", state.version, true, LV_SYMBOL_SETTINGS);
      break;
    }
    case Page::Quick:
      for (int i = 0; i < 6; ++i) addQuickTile(quickItem(i));
      break;
    case Page::QuickChoice:
      snprintf(noteText, sizeof(noteText), "Choose a shortcut for tile %d", quickSlot + 1);
      for (const auto &item : quickItems) {
        if (quickAvailable(item.id))
          addRow(item.id, item.choice ? item.choice : item.name, item.id == quickItem(quickSlot).id ? LV_SYMBOL_OK : "", true, item.icon);
      }
      break;
    case Page::Swipe:
      snprintf(noteText, sizeof(noteText), "On the main and Streaming screen.");
      addChoices(SWIPE_NAMES, swipe());
      if (!state.streaming) rowCount--;  // the last one
      break;
    case Page::Patterns:
      addChoices(state.patterns, state.pattern);
      for (int i = 0; i < rowCount; i++) {
        if (patternExperimental(rows[i].label)) {
          strcpy(rows[i].value, i == state.pattern ? "Experimental  " LV_SYMBOL_OK : "Experimental");
        }
      }
      break;
    case Page::Torque: {
      snprintf(noteText, sizeof(noteText), "%s", torqueNote());
      if (state.torque.phase == TorquePhase::NotPaired) {
        addRow(ROW_PAIR, "Connect", LV_SYMBOL_RIGHT);
        break;
      }
      bool ready = state.torque.phase == TorquePhase::Ready && state.torque.known;
      addRow(ROW_ON, "Torque", state.torque.known ? onOff(state.torque.on) : "-", ready);
      snprintf(value, sizeof(value), "%d%%", forceShown());
      addRow(ROW_FORCE, "Force", state.torque.known ? value : "-", ready);
      if (!nameAt(TORQUE_PROFILE_NAMES, state.torque.profile < 0 ? 99 : state.torque.profile, value, sizeof(value)))
        snprintf(value, sizeof(value), "Custom");
      addRow(ROW_PROFILE, "Response", state.torque.known ? value : "-", ready);
      break;
    }
    case Page::Streaming: {
      snprintf(noteText, sizeof(noteText), "%s", streamingNote());
      if (state.ostPhase == OstPhase::NotPaired || state.ostPhase == OstPhase::Denied) {
        addRow(ROW_PAIR, "Connect", LV_SYMBOL_RIGHT);
        break;
      }
      const OstState &o = state.ost;
      bool on = state.ostPhase == OstPhase::Connected && o.valid;
      bool may = on && !o.moderator;
      if (o.current[0]) snprintf(value, sizeof(value), "%.24s %d:%02d", o.current, o.remaining / 60, o.remaining % 60);
      else snprintf(value, sizeof(value), "%s", !on ? "" : o.held ? "" : "waiting for a tip");
      if (o.held && !o.homing) addRow(ROW_PLAY, ostNeedsHoming(o) ? "Start" : "Resume", value, may && ostCanStart(o), LV_SYMBOL_PLAY);
      else addRow(ROW_PLAY, "Pause", value, on, LV_SYMBOL_PAUSE);
      addRow(ROW_SKIP, "Skip", "", may && o.current[0], LV_SYMBOL_NEXT);
      addRow(ROW_LIMITS, "Comfort limits", LV_SYMBOL_RIGHT, on, LV_SYMBOL_SETTINGS);
      if (o.canSwitch) {
        char scene[40];
        ostPlainText(o.scene, scene, sizeof(scene));
        addRow(ROW_SCENE, "Scene", scene, may, LV_SYMBOL_VIDEO);
      }
      if (o.voteReady || o.voteOpen) addRow(ROW_VOTE, o.voteOpen ? "Close the vote" : "Start a vote", "", on, LV_SYMBOL_OK);
      if (o.wheel) addRow(ROW_WHEEL, "Spin the wheel", "", on, LV_SYMBOL_REFRESH);
      snprintf(value, sizeof(value), "%d", o.queue);
      addRow(ROW_CLEAR, "Clear the queue", value, may && o.queue > 0, LV_SYMBOL_TRASH);
      break;
    }
    case Page::Scenes: addChoices(state.ost.scenes, ostSceneIndex(state.ost)); break;
    case Page::Limits: {
      bool on = state.ostPhase == OstPhase::Connected && state.ost.valid;
      snprintf(noteText, sizeof(noteText), "%s", state.ostMessage[0] ? state.ostMessage : !on ? "Connecting to OST..."
               : !state.ost.mayLimit ? "Allow it in OST: Settings, Phone & TV." : "Right knob: choose. Left knob: change.");
      // Higher than this does nothing: the OSSM keeps to its own limits
      if (on && state.ost.mayLimit && !state.ostMessage[0]) {
        static const int OSSM[] = {OST_MAX_SPEED, OST_MAX_DEPTH, OST_MAX_STROKE};
        for (int i = 0; i < 3; i++) {
          if (state.torque.limits[i] < 0 || limitShown(OSSM[i]) <= state.torque.limits[i]) continue;
          snprintf(noteText, sizeof(noteText), "The OSSM's own limit is lower: %s %d%%.", i == 0 ? "speed" : i == 1 ? "depth" : "stroke",
                   state.torque.limits[i]);
          break;
        }
      }
      for (int i = 0; i < OST_LIMITS; i++) {
        int percent = limitShown(i);
        if (percent < 0) snprintf(value, sizeof(value), "-");
        else if (i != OST_MAX_SPEED && state.connected && state.ost.valid && state.travelMm > 0)
          snprintf(value, sizeof(value), "%d mm / %d%%", (state.travelMm * percent + 50) / 100, percent);
        else if (i == OST_MAX_SPEED && state.boosting) snprintf(value, sizeof(value), "%dx   %d%%", state.boost, percent);
        else snprintf(value, sizeof(value), "%d%%", percent);
        addRow(ROW_LIMIT + i, LIMIT_NAMES[i], value, mayLimit(i));
      }
      break;
    }
    case Page::Wifi:
      snprintf(noteText, sizeof(noteText), "%s", state.wifiConfigured ? state.wifiStatus : "No network set up yet.");
      for (char *c = noteText; *c; c++) if (*c == '\n') *c = ' ';
      {
        // Nothing that may break the connection while something moves
        const bool still = !state.running;
        const bool free = still && !state.progress.active;
        // Only what is needed now; everything by hand is under More
        if (state.progress.shown) addRow(ROW_PROGRESS, state.progress.active ? "In progress" : "Result", LV_SYMBOL_RIGHT);
        if (state.wifiConfigured && state.wifiFailed) addRow(ROW_RETRY, "Try again", "", free);
        else if (!state.connected) addRow(ROW_RECONNECT, "Reconnect", "", !state.progress.active);
        ostPlainText(state.wifiName, value, sizeof(value));
        if (state.wifiConfigured && !state.homeWifi) addRow(ROW_HOMEWIFI, "Use home WiFi", "", free);
        addRow(ROW_NETWORK, state.wifiConfigured ? "Change WiFi" : "Add WiFi", state.wifiConfigured ? value : "", free);
        if (state.apps.supported) addRow(ROW_APPS, "Apps", LV_SYMBOL_RIGHT, !state.progress.active);
        addRow(ROW_MORE, "More", LV_SYMBOL_RIGHT);
      }
      break;
    case Page::MoreWifi: {
      const bool free = !state.running && !state.progress.active;
      snprintf(noteText, sizeof(noteText), "Hold a line to read what it does.");
      addRow(ROW_STATUS, "Connection status", LV_SYMBOL_RIGHT);
      addRow(ROW_RECONNECT, "Reconnect", state.connected ? LV_SYMBOL_OK : "", !state.progress.active);
      // The page before this has the way back, and another network
      if (state.wifiConfigured && state.homeWifi) addRow(ROW_HOMEWIFI, "Work without WiFi", "", free);
      addRow(ROW_IMPROV, "WiFi with Improv", LV_SYMBOL_BLUETOOTH, free);
      addRow(ROW_OSSMS, "Choose OSSM", state.ossmFull, free);
      if (state.canName) addRow(ROW_RENAME, "Rename OSSM", LV_SYMBOL_RIGHT, state.connected && !state.progress.active);
      // The key of the OSSM's older firmware comes by a link, for Torque too
      if (!state.apps.supported) addRow(ROW_PAIR, "Connect with a link", LV_SYMBOL_RIGHT, !state.progress.active);
      if (state.ossmName[0]) addRow(ROW_FORGET, "Forget OSSM", LV_SYMBOL_TRASH, free);
      if (state.wifiConfigured) addRow(ROW_ERASE, "Erase WiFi", LV_SYMBOL_TRASH, free);
      break;
    }
    case Page::Progress:
      if (state.progress.active) {
        addRow(ROW_CANCEL, "Cancel", "", true, LV_SYMBOL_CLOSE);
      } else if (state.progress.failed) {
        addRow(ROW_AGAIN, "Try again", "", !state.running, LV_SYMBOL_REFRESH);
        if (state.progress.direct) {
          // Maybe it is another network by now. Back closes it.
          addRow(ROW_NETWORK, "Other WiFi", "", !state.running, LV_SYMBOL_WIFI);
          addRow(ROW_DIRECT, "Use directly", "without WiFi", !state.running, LV_SYMBOL_BLUETOOTH);
        } else {
          addRow(ROW_READY, "Close", "", true, LV_SYMBOL_CLOSE);
        }
      } else if (state.setup != SetupStep::Off) {
        addRow(ROW_READY, "Next", "", true, LV_SYMBOL_RIGHT);
      } else {
        addRow(ROW_READY, "Ready", "", true, LV_SYMBOL_OK);
        if (state.progress.wifi && state.viewer) addRow(ROW_VIEWER, "Live view", "QR code", true, LV_SYMBOL_EYE_OPEN);
        if (state.progress.wifi && state.streaming && state.apps.supported) addRow(ROW_ADD_APP, "Connect", "OST", state.apps.ready && !state.running, LV_SYMBOL_VIDEO);
        else if (state.progress.wifi && state.streaming && state.ostPhase == OstPhase::NotPaired) addRow(ROW_PAIR, "Connect", "OST", true, LV_SYMBOL_VIDEO);
      }
      break;
    case Page::Apps: {
      const AppsView &a = state.apps;
      const bool free = !state.running && !state.progress.active;
      snprintf(noteText, sizeof(noteText), "%s", state.running ? "Stop the OSSM first to connect something."
               : a.count >= APPS_MAX ? "The list is full: forget one first." : a.count > 0 ? "Press an app to forget it." : "Apps that may use your OSSM.");
      if (a.request.number) {
        snprintf(value, sizeof(value), "%.24s", a.request.name);
        addRow(ROW_REQUEST, "Answer", value, !a.request.answering);
      }
      addRow(ROW_ADD_APP, "Connect OST", LV_SYMBOL_RIGHT, free);
      for (int i = 0; i < a.count; i++) {
        appSeenText(a.apps[i], value, sizeof(value));
        addRow(ROW_APP + i, a.apps[i].name, value, a.apps[i].number != 0);
      }
      addRow(ROW_LINK, "Use OST from here", LV_SYMBOL_RIGHT, !state.progress.active);
      addRow(ROW_NEWKEY, "New access key", LV_SYMBOL_REFRESH, free && a.ready && state.homeWifi);
      break;
    }
    case Page::AddApp: {
      const AppsView &a = state.apps;
      if (addingApp()) {
        addRow(ROW_CLOSE, "Cancel", "", true, LV_SYMBOL_CLOSE);
      } else if (a.step == AppStep::Done) {
        addRow(ROW_CLOSE, "Ready", "", true, LV_SYMBOL_OK);
      } else {
        const bool free = !state.running && !state.progress.active;
        if (a.end == AppEnd::NoKey || !state.wifiConfigured) addRow(ROW_NETWORK, state.wifiConfigured ? "Set up" : "Add WiFi", "", free, LV_SYMBOL_WIFI);
        else if (!a.ready) addRow(ROW_HOMEWIFI, "Use WiFi", state.homeWifi ? "try again" : "", free, LV_SYMBOL_WIFI);
        else addRow(ROW_ADD_APP, a.step == AppStep::Ended ? "Try again" : "Connect", "", free, a.step == AppStep::Ended ? LV_SYMBOL_REFRESH : LV_SYMBOL_VIDEO);
        addRow(ROW_CLOSE, "Close", "", true, LV_SYMBOL_CLOSE);
      }
      break;
    }
    case Page::Connection: {
      const bool wifi = state.connected && state.wifiInUse;
      addRow(ROW_INFO, "OSSM", state.ossmFull[0] ? state.ossmFull : "-");
      addRow(ROW_INFO, "Connection", !state.connected ? "No answer" : wifi ? "Home WiFi" : "Direct");
      snprintf(value, sizeof(value), "%d", state.channel);
      addRow(ROW_INFO, "Channel", state.channel ? value : "-");
      ostPlainText(state.wifiName, value, sizeof(value));
      addRow(ROW_INFO, "Network", state.wifiConfigured ? value : "-");
      addRow(ROW_INFO, "OSSM address", state.ossmAddress[0] ? state.ossmAddress : "-");
      addRow(ROW_INFO, "Remote address", state.ownAddress[0] ? state.ownAddress : "-");
      addRow(ROW_INFO, "Live connection", state.viewer ? "On" : "Off");
      addRow(ROW_INFO, "Last error", state.lastError[0] ? state.lastError : "None");
      if (state.lastError[0]) addRow(ROW_AGAIN, "Try again", "", !state.running && !state.progress.active);
      break;
    }
    case Page::Ossms:
      snprintf(noteText, sizeof(noteText), "%s", state.running ? "Stop the OSSM first."
               : state.searching ? "Looking on every channel..." : state.ossms[0] ? "Choose your OSSM." : "None found. Is it switched on?");
      addChoices(state.ossms, state.ossm);
      for (int i = 0; i < rowCount; i++) rows[i].enabled = !state.running && !state.progress.active;
      addRow(ROW_SEARCH, "Search again", "", !state.running && !state.searching);
      break;
    case Page::Settings:
      snprintf(noteText, sizeof(noteText), "Hold a setting to read what it does.");
      addRow(ROW_WIFI, "Connections", LV_SYMBOL_RIGHT);
      addRow(ROW_WEB, "Web settings", state.web ? "On" : LV_SYMBOL_RIGHT);
      if (state.canVibrate) addRow(ROW_VIBRATE, "Vibrate", onOff(state.vibrate));
      if (!nameAt(SHORTCUT_NAMES, shortcut(), value, sizeof(value))) value[0] = '\0';
      addRow(ROW_SHORTCUT, "Right knob opens", value);
      if (state.boost > 1) snprintf(value, sizeof(value), "%dx", state.boost);
      else snprintf(value, sizeof(value), "Off");
      addRow(ROW_BOOST, "Hold right knob: speed", value);
      if (!nameAt(SWIPE_NAMES, swipe(), value, sizeof(value))) value[0] = '\0';
      addRow(ROW_SWIPE, "Swipe down", value, state.touch);
      addRow(ROW_TOUCH, "Touch screen", onOff(state.touch));
      if (state.canSound) {
        if (!nameAt(TOUCH_SOUND_NAMES, state.sound, value, sizeof(value))) value[0] = '\0';
        addRow(ROW_SOUND, "Sounds", value);
        addRow(ROW_TUNE, "Start-up sound", onOff(state.tune));
      }
      addRow(ROW_BRIGHTNESS, "Brightness", brightnessName());
      addRow(ROW_DARK, "Dark mode", onOff(state.dark), !state.running);
      snprintf(value, sizeof(value), "%d mA", state.chargeMa);
      addRow(ROW_CHARGE, "Charge current", value);
      addRow(ROW_ADDONS, "Add-ons", LV_SYMBOL_RIGHT);
      addRow(ROW_UPDATES, "Updates", LV_SYMBOL_RIGHT);
      addRow(ROW_SETUP, "Set up again", LV_SYMBOL_RIGHT, !state.running && !state.progress.active);
      break;
    case Page::Rename: break;  // see drawNamer
    case Page::Setup:
      switch (state.setup) {
        case SetupStep::Name:
          addRow(ROW_NEXT, "Keep", "", true, LV_SYMBOL_OK);
          addRow(ROW_RENAME, "Change", "the name", state.connected, LV_SYMBOL_EDIT);
          if (state.otherOssms) addRow(ROW_OSSMS, "Another", "OSSM", !state.running, LV_SYMBOL_LIST);
          break;
        case SetupStep::Use:
          snprintf(noteText, sizeof(noteText), "You can change this later.");
          addRow(ROW_USE, "Just this remote", "easiest", !state.running, LV_SYMBOL_OK);
          addRow(ROW_USE, "Also my phone", "WiFi", !state.running, LV_SYMBOL_WIFI);
          addRow(ROW_USE, "Also streaming, OST", "WiFi", !state.running, LV_SYMBOL_VIDEO);
          break;
        case SetupStep::Wifi:
          if (state.progress.active) {
            addRow(ROW_PROGRESS, "In progress", "", true, LV_SYMBOL_REFRESH);
            break;
          }
          addRow(ROW_WIFI_ON, state.wifiConfigured ? "Use WiFi" : "Add WiFi", "", !state.running, LV_SYMBOL_WIFI);
          if (state.wifiConfigured) addRow(ROW_NETWORK, "Other WiFi", "", !state.running, LV_SYMBOL_LIST);
          addRow(ROW_WITHOUT, "Use directly", "without WiFi", !state.running, LV_SYMBOL_BLUETOOTH);
          break;
        case SetupStep::Phone:
          addRow(ROW_VIEWER, "QR code", "", state.viewer, LV_SYMBOL_EYE_OPEN);
          addRow(ROW_NEXT, "Next", "", true, LV_SYMBOL_RIGHT);
          break;
        case SetupStep::Ost:
          addRow(state.apps.supported ? ROW_ADD_APP : ROW_PAIR, "Connect", "", !state.running, LV_SYMBOL_VIDEO);
          addRow(ROW_NEXT, "Next", "", true, LV_SYMBOL_RIGHT);
          break;
        case SetupStep::Ready: addRow(ROW_NEXT, "Done", "", true, LV_SYMBOL_OK); break;
        default: break;
      }
      break;
    case Page::Addons:
      snprintf(noteText, sizeof(noteText), "Select an add-on for details.");
      addRow(ROW_EJECT, "EJECT", onOff(state.eject));
      // Not during a show: STOP must keep reaching OST
      addRow(ROW_USE_OST, "OSSM Streaming Tools", onOff(state.streaming), !state.running);
      if (state.streaming) addConnectOst();
      else if (state.apps.count > 0) addRow(ROW_APPS, "Connected apps", LV_SYMBOL_RIGHT);
      break;
    case Page::Updates:
      snprintf(noteText, sizeof(noteText), "%s", state.running ? "Stop the OSSM first." : state.fit[0] ? state.fit : "Choose what to update.");
      addRow(ROW_UPDATE, "Remote", state.version, true, LV_SYMBOL_DOWNLOAD);
      if (updatingOssm()) snprintf(value, sizeof(value), "%d%%", state.ossmUpdate.progress);
      else snprintf(value, sizeof(value), "%.20s", state.torque.version);
      addRow(ROW_OSSM_UPDATE, "OSSM", value, true, LV_SYMBOL_DOWNLOAD);
      break;
    case Page::OssmUpdate: {
      const OssmUpdateView &u = state.ossmUpdate;
      bool ready = state.torque.phase == TorquePhase::Ready && state.torque.updatable;
      bool idle = u.phase == OssmUpdateView::Phase::Idle;
      if (state.torque.phase == TorquePhase::NotPaired) {
        snprintf(noteText, sizeof(noteText), "Needs the OSSM's key once.");
        addRow(ROW_PAIR, "Connect", LV_SYMBOL_RIGHT);
        break;
      }
      snprintf(noteText, sizeof(noteText), "%s", u.text[0] ? u.text
               : state.torque.phase == TorquePhase::NoWifi ? "Needs the home WiFi."
               : state.torque.phase == TorquePhase::Busy ? "Someone else controls the OSSM."
               : !ready ? "Connecting to the OSSM..." : state.running ? "Stop the OSSM first." : "No computer or phone needed.");
      if (u.phase == OssmUpdateView::Phase::Installing) {
        // ossm_update.cpp: half is the download, half is sending it
        snprintf(value, sizeof(value), "%d%%", u.progress);
        addRow(ROW_BUSY, u.progress < 50 ? "1/3  Downloading" : u.progress < 100 ? "2/3  Installing" : "3/3  Restarting", value);
      } else if (u.phase == OssmUpdateView::Phase::Available) {
        addRow(ROW_INSTALL, "Install", u.latest, ready && !state.running);
      } else {
        addRow(ROW_INSTALL, "Check for update", "", idle && ready);
      }
      addRow(ROW_VERSION, "Installed", state.torque.version[0] ? state.torque.version : "-", false);
      break;
    }
    case Page::Sound:
      addChoices(TOUCH_SOUND_NAMES, state.sound);
      addRow(ROW_VOLUME, "Volume", state.volume == 0 ? "Low" : state.volume == 1 ? "Medium" : "High", state.sound > 0 || state.tune || state.fullSound);
      addRow(ROW_FULL, "Battery full", onOff(state.fullSound));
      break;
    case Page::Shortcut:
      snprintf(noteText, sizeof(noteText), "Press the knob twice to return.");
      addChoices(SHORTCUT_NAMES, shortcut());
      if (!state.streaming) rowCount--;  // the last one
      break;
    case Page::Charge: {
      snprintf(noteText, sizeof(noteText), "Not above what the battery allows.");
      for (int ma : PAGES_CHARGE_MA) {
        snprintf(value, sizeof(value), "%d mA%s", ma, ma == 100 ? " (slow)" : ma == 1000 ? " (2000 mAh or more)" : "");
        addRow(ROW_CHOICE, value, ma == state.chargeMa ? LV_SYMBOL_OK : "");
      }
      break;
    }
  }
}

static const char *pageTitle() {
  switch (page) {
    case Page::Patterns: return "Patterns";
    case Page::Torque: return "Torque";
    case Page::Streaming: return "Streaming";
    case Page::Scenes: return "Scenes";
    case Page::Limits: return "Comfort limits";
    case Page::Wifi: return "Connections";
    case Page::MoreWifi: return "More connections";
    case Page::Progress: return state.progress.title;
    case Page::Connection: return "Connection status";
    case Page::Apps: return "Apps";
    case Page::AddApp: return addAppTitle();
    case Page::Ossms: return "Choose OSSM";
    case Page::Settings: return "Settings";
    case Page::Addons: return "Add-ons";
    case Page::Charge: return "Charge current";
    case Page::Sound: return "Sounds";
    case Page::Shortcut: return "Right knob opens";
    case Page::Quick: return "Quick settings";
    case Page::QuickChoice: return "Edit tile";
    case Page::Swipe: return "Swipe down";
    case Page::OssmUpdate: return "Update OSSM";
    case Page::Updates: return "Updates";
    case Page::Rename: return "Name of the OSSM";
    case Page::Setup: return setupTitle();
    default: return "Menu";
  }
}

// Carried out by pagesUpdate: it may replace the row whose event this is
static bool tapped = false;

static void rowHeld(lv_event_t *e);
static void turnNamer(int steps);
static const char *helpText(uint8_t id);
static void helpPress(lv_event_t *e);
static void drawKeys();

static void rowTapped(lv_event_t *e) {
  focused = (int)(intptr_t)lv_event_get_user_data(e);
  tapped = true;
}

static void buildRows() {
  lv_obj_clean(area);
  bool tiles = hasTiles();
  bool hasNote = noteText[0] != '\0';
  const int32_t above = hasText() ? PROGRESS_H : hasNote ? NOTE_H : 0;
  lv_obj_set_pos(area, 0, BAR + above + 2);
  lv_obj_set_size(area, 320, KEYS_Y - 4 - BAR - above - 2);
  for (int i = 0; i < rowCount; i++) {
    lv_obj_t *b;
    if (tiles) {
      b = box(area, 6 + (i % 3) * 104, (i / 3) * 85, 100, 81, look.card, 12);
      rowIcon[i] = text(b, &tile_icons, look.accent, rows[i].icon);
      lv_obj_align(rowIcon[i], LV_ALIGN_TOP_MID, 0, 7);
      rowLabel[i] = text(b, &lv_font_montserrat_16, look.text);
      lv_obj_align(rowLabel[i], LV_ALIGN_TOP_MID, 0, 38);
      rowValue[i] = text(b, &lv_font_montserrat_12, look.muted);
      lv_obj_set_width(rowValue[i], 92);
      lv_obj_set_style_text_align(rowValue[i], LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_align(rowValue[i], LV_ALIGN_TOP_MID, 0, 60);
    } else {
      b = box(area, 6, i * 40, 308, 36, look.card, 9);
      rowIcon[i] = nullptr;
      if (rows[i].icon) {
        rowIcon[i] = text(b, &lv_font_montserrat_16, look.accent, rows[i].icon);
        lv_obj_align(rowIcon[i], LV_ALIGN_LEFT_MID, 10, 0);
      }
      rowLabel[i] = text(b, &lv_font_montserrat_18, look.text);
      lv_obj_align(rowLabel[i], LV_ALIGN_LEFT_MID, rows[i].icon ? 38 : 12, 0);
      rowValue[i] = text(b, &lv_font_montserrat_16, look.accent);
      lv_obj_set_style_text_align(rowValue[i], LV_TEXT_ALIGN_RIGHT, 0);
      lv_obj_align(rowValue[i], LV_ALIGN_RIGHT_MID, -12, 0);
    }
    lv_label_set_long_mode(rowValue[i], LV_LABEL_LONG_DOT);
    lv_obj_set_height(rowValue[i], lv_font_get_line_height(tiles ? &lv_font_montserrat_12 : &lv_font_montserrat_16));
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    void *index = (void *)(intptr_t)i;
    if (page == Page::Patterns || (page != Page::Quick && helpText(rows[i].id))) {
      // Releasing halfway through a hold must not change the setting.
      lv_obj_add_event_cb(b, rowTapped, LV_EVENT_SHORT_CLICKED, index);
      lv_obj_add_event_cb(b, helpPress, LV_EVENT_PRESSED, index);
      lv_obj_add_event_cb(b, helpPress, LV_EVENT_PRESSING, index);
    } else {
      lv_obj_add_event_cb(b, rowTapped, LV_EVENT_CLICKED, index);
      if (page == Page::Quick) lv_obj_add_event_cb(b, rowHeld, LV_EVENT_LONG_PRESSED, index);
    }
    rowBox[i] = b;
    builtIds[i] = rows[i].id;
  }
  builtPage = page;
  builtCount = rowCount;
  shownFocus = -1;
}

static bool sameRows() {
  if (builtPage != page || builtCount != rowCount) return false;
  for (int i = 0; i < rowCount; i++) if (builtIds[i] != rows[i].id) return false;
  return true;
}

static void drawRows() {
  if (page == Page::Settings && focused < rowCount) {
    const auto id = rows[focused].id;
    const char *group = id == ROW_WIFI || id == ROW_WEB ? "Connections" :
      id == ROW_SHORTCUT || id == ROW_BOOST || id == ROW_SWIPE || id == ROW_TOUCH || id == ROW_VIBRATE ? "Controls" :
      id == ROW_BRIGHTNESS || id == ROW_DARK || id == ROW_SOUND || id == ROW_TUNE || id == ROW_VOLUME ? "Screen & sound" : "System";
    snprintf(noteText, sizeof(noteText), "%s  /  Hold for help", group);
  }
  setText(note, noteText);
  setShown(note, noteText[0] != '\0');
  uint8_t before = focused < builtCount && builtPage == page ? builtIds[focused] : (uint8_t)ROW_NONE;
  if (!sameRows()) {
    if (page == Page::Menu && builtCount < 0) before = remembered;
    // A row came or went: keep the focus on the same one
    if (before != ROW_NONE && before != ROW_CHOICE && before != ROW_INFO) {
      for (int i = 0; i < rowCount; i++) if (rows[i].id == before) focused = i;
    }
    buildRows();
  }
  if (focused >= rowCount) focused = rowCount > 0 ? rowCount - 1 : 0;
  for (int i = 0; i < rowCount; i++) {
    bool on = i == focused;
    bool changed = strcmp(lv_label_get_text(rowLabel[i]), rows[i].label) != 0 ||
                   strcmp(lv_label_get_text(rowValue[i]), rows[i].value) != 0;
    if (changed) {
      lv_label_set_text(rowLabel[i], rows[i].label);
      if (!hasTiles()) {
        lv_point_t size;
        lv_text_get_size(&size, rows[i].label, &lv_font_montserrat_18, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        int32_t room = 308 - 12 - 12 - 10 - (rows[i].icon ? 26 : 0) - size.x;
        lv_obj_set_width(rowValue[i], room > 20 ? room : 20);
        lv_obj_align(rowValue[i], LV_ALIGN_RIGHT_MID, -12, 0);
      }
      lv_label_set_text(rowValue[i], rows[i].value);
    }
    lv_opa_t opa = rows[i].enabled ? LV_OPA_COVER : LV_OPA_40;
    if (rowIcon[i]) setText(rowIcon[i], rows[i].icon);
    if (lv_obj_get_style_opa(rowBox[i], LV_PART_MAIN) != opa) lv_obj_set_style_opa(rowBox[i], opa, 0);
    lv_color_t wanted = color(on ? look.focus : look.card);
    if (lv_color_eq(lv_obj_get_style_bg_color(rowBox[i], LV_PART_MAIN), wanted)) continue;
    lv_obj_set_style_bg_color(rowBox[i], wanted, 0);
    lv_obj_set_style_text_color(rowLabel[i], color(on ? ink(look.focus) : look.text), 0);
    lv_obj_set_style_text_color(rowValue[i], color(on ? ink(look.focus) : hasTiles() ? look.muted : look.accent), 0);
    if (rowIcon[i]) lv_obj_set_style_text_color(rowIcon[i], color(on ? ink(look.focus) : look.accent), 0);
  }
  // Only when the focus moved, or a finger could not scroll the list
  if (rowCount > 0 && shownFocus != focused) lv_obj_scroll_to_view(rowBox[focused], LV_ANIM_OFF);
  shownFocus = focused;
}

// ---- Popups: change a number, or confirm ----

enum class Popup : uint8_t { None, Number, Confirm, Help, Preview, Request };
static Popup popup = Popup::None;
static lv_obj_t *popupBox = nullptr, *popupValue = nullptr, *popupBar = nullptr;
static int number, numberMin, numberMax, numberStep;
static void (*numberDone)(int) = nullptr;
static void (*confirmed)() = nullptr, (*declined)() = nullptr;
static const char *declineKey = "Cancel";
static char confirmKey[16];
static bool confirmDanger;
// Of an app, see showRequest
static uint32_t requestShown = 0;   // the one in the popup
static uint32_t requestLater = 0;   // closed without an answer: not by itself again

static void draw();
static bool confirmOverControl = false;  // asked there: the answer goes back to it
static bool asksLimit = false;

static void closePopup() {
  if (popup == Popup::Request) requestLater = requestShown;
  popup = Popup::None;
  confirmOverControl = asksLimit = false;
  declined = nullptr;
  declineKey = "Cancel";
  // Deferred: this may run from one of its own buttons
  if (popupBox) lv_obj_delete_async(popupBox);
  popupBox = popupValue = popupBar = nullptr;
}

static void openPopup(Popup kind) {
  closePopup();
  popup = kind;
  popupBox = box(list.screen, 0, BAR, 320, KEYS_Y - 2 - BAR, look.back, 0);
  lv_obj_add_flag(popupBox, LV_OBJ_FLAG_CLICKABLE);  // no taps on the list behind it
}

static constexpr uint32_t INFO_HOLD_MS = 1200;
static bool previewPending = false;
static uint32_t previewSince;
static const PatternExample *preview;
static lv_obj_t *previewDot, *previewTitle, *previewCaption, *previewLine, *previewIndex;

static const PatternExample *exampleAt(int index) {
  if (index < rowCount) {
    for (const auto &example : examples)
      if (!strcmp(rows[index].label, example.name)) return &example;
  }
  return nullptr;
}

// Use the machine's order and indices. A pattern without a recording is still
// selectable in the list, but is not part of the preview carousel.
static void browsePreview(int steps) {
  int available[MAX_ROWS], count = 0, current = -1;
  for (int i = 0; i < rowCount; ++i) {
    if (!exampleAt(i)) continue;
    if (i == focused) current = count;
    available[count++] = i;
  }
  if (current < 0) {
    closePopup();
    return;
  }
  current = (current + steps % count + count) % count;
  focused = available[current];
  preview = exampleAt(focused);
  drawRows();
  setText(previewTitle, preview->name);
  setText(previewCaption, preview->caption);
  lv_label_set_text_fmt(previewIndex, LV_SYMBOL_LEFT "  %d/%d  " LV_SYMBOL_RIGHT, current + 1, count);
  // LVGL keeps a reference to the points for the lifetime of the line.
  static lv_point_precise_t points[60];
  for (int i = 0; i < 60; ++i) {
    points[i].x = 12 + (i * 280 + 29) / 59;
    points[i].y = 12 + (preview->y[i] - 10) * 3;
  }
  lv_line_set_points(previewLine, points, 60);
  lv_obj_invalidate(previewLine);
  lv_obj_set_pos(previewDot, points[0].x - 5, points[0].y - 5);
  previewSince = lv_tick_get();
}

static void showPreview() {
  previewPending = false;
  if (page != Page::Patterns || popup != Popup::None || forceBox || !exampleAt(focused)) return;
  openPopup(Popup::Preview);
  previewTitle = text(popupBox, &lv_font_montserrat_18, look.text);
  lv_obj_align(previewTitle, LV_ALIGN_TOP_LEFT, 12, 4);
  previewIndex = text(popupBox, &lv_font_montserrat_14, look.accent);
  lv_obj_align(previewIndex, LV_ALIGN_TOP_RIGHT, -12, 7);
  lv_obj_t *plot = box(popupBox, 8, 32, 304, 90, look.card, 10);
  for (int i = 1; i < 5; ++i) box(plot, 12 + i * 56, 8, 1, 74, look.track, 0);
  previewLine = lv_line_create(plot);
  lv_obj_set_style_line_width(previewLine, 3, 0);
  lv_obj_set_style_line_color(previewLine, color(look.accent), 0);
  lv_obj_set_style_line_rounded(previewLine, true, 0);
  previewDot = box(plot, 0, 0, 11, 11, look.text, 6);
  previewCaption = text(popupBox, &lv_font_montserrat_16, look.text);
  lv_obj_set_width(previewCaption, 298);
  lv_obj_set_style_text_align(previewCaption, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(previewCaption, LV_ALIGN_TOP_MID, 0, 127);
  browsePreview(0);
}

static void updatePreview() {
  if (previewPending && lv_tick_elaps(previewSince) >= INFO_HOLD_MS) showPreview();
  if (popup != Popup::Preview) return;
  if (exampleAt(focused) != preview) {
    closePopup(); // the machine sent a different pattern list
    return;
  }
  int t = lv_tick_elaps(previewSince) % 5000;
  int i = t * 59 / 5000, fraction = t * 59 % 5000;
  int y = preview->y[i] * (5000 - fraction) + preview->y[i + 1] * fraction;
  lv_obj_set_pos(previewDot, 7 + t * 280 / 5000, 7 + (y * 3 + 2500) / 5000 - 30);
}

static void showNumber() {
  char value[12];
  snprintf(value, sizeof(value), "%d%%", number);
  setText(popupValue, value);
  lv_bar_set_value(popupBar, number, LV_ANIM_OFF);
}

static void changeNumber(int steps) {
  number += steps * numberStep;
  if (number < numberMin) number = numberMin;
  if (number > numberMax) number = numberMax;
  showNumber();
}

static void numberTapped(lv_event_t *e) { changeNumber((int)(intptr_t)lv_event_get_user_data(e)); }

static void askNumber(const char *title, const char *hint, int value, int min, int max, int step, void (*done)(int)) {
  openPopup(Popup::Number);
  number = value;
  numberMin = min;
  numberMax = max;
  numberStep = step;
  numberDone = done;
  lv_obj_align(text(popupBox, &lv_font_montserrat_18, look.muted, title), LV_ALIGN_TOP_MID, 0, 8);
  popupValue = text(popupBox, &lv_font_montserrat_30, look.text);
  lv_obj_align(popupValue, LV_ALIGN_TOP_MID, 0, 48);
  for (int side = -1; side <= 1; side += 2) {
    lv_obj_t *b = box(popupBox, side < 0 ? 16 : 244, 36, 60, 56, look.card, 12);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, numberTapped, LV_EVENT_CLICKED, (void *)(intptr_t)side);
    lv_obj_center(text(b, &lv_font_montserrat_24, look.accent, side < 0 ? LV_SYMBOL_MINUS : LV_SYMBOL_PLUS));
  }
  popupBar = lv_bar_create(popupBox);
  lv_obj_set_size(popupBar, 288, 10);
  lv_obj_align(popupBar, LV_ALIGN_TOP_MID, 0, 106);
  lv_bar_set_range(popupBar, 0, max);
  lv_obj_set_style_bg_color(popupBar, color(look.track), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(popupBar, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(popupBar, color(look.accent), LV_PART_INDICATOR);
  lv_obj_align(text(popupBox, &lv_font_montserrat_14, look.muted, hint), LV_ALIGN_TOP_MID, 0, 134);
  showNumber();
}

static void askConfirm(const char *title, const char *question, const char *yes, bool danger, void (*done)()) {
  openPopup(Popup::Confirm);
  confirmed = done;
  confirmDanger = danger;
  snprintf(confirmKey, sizeof(confirmKey), "%s", yes);
  lv_obj_align(text(popupBox, &lv_font_montserrat_22, look.text, title), LV_ALIGN_TOP_LEFT, 14, 14);
  lv_obj_t *body = text(popupBox, &lv_font_montserrat_16, look.muted, question);
  lv_obj_set_width(body, 292);
  lv_obj_align(body, LV_ALIGN_TOP_LEFT, 14, 52);
}

// ---- An app asks something ----

// A press that was already on its way does not answer it
static const uint32_t REQUEST_WAIT_MS = 1000;
static uint32_t requestSince = 0;
static bool requestOverControl = false;

static bool mayAnswer() { return lv_tick_elaps(requestSince) >= REQUEST_WAIT_MS; }
// Storing a key takes a moment, which a moving machine does not have
static bool mayAllow() { return mayAnswer() && !(state.apps.request.ask == AppAsk::Pair && state.running); }

static void requestNote() {
  const AppsView &a = state.apps;
  const bool pair = a.request.ask == AppAsk::Pair;
  char shown[96];
  if (pair && (state.running || a.refusal == AppEnd::Moving)) snprintf(shown, sizeof(shown), "Stop the machine first, then allow.  %d s", a.request.seconds);
  else if (a.refusal != AppEnd::None) snprintf(shown, sizeof(shown), "The OSSM did not take it. Try again.  %d s", a.request.seconds);
  else if (pair) snprintf(shown, sizeof(shown), "Allow only if OST shows this code.  %d s", a.request.seconds);
  else snprintf(shown, sizeof(shown), "Until it lets go, or the OSSM restarts.  %d s", a.request.seconds);
  setText(popupValue, shown);
}

static void showRequest() {
  const AppRequest &r = state.apps.request;
  requestOverControl = page == Page::Control;
  if (requestOverControl) pagesOpen(Page::Apps);
  openPopup(Popup::Request);
  requestShown = r.number;
  requestSince = lv_tick_get();
  const bool pair = r.ask == AppAsk::Pair;
  lv_obj_t *name = text(popupBox, &lv_font_montserrat_22, look.text, r.name);
  lv_obj_set_width(name, 292);
  lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
  lv_obj_set_height(name, 26);
  lv_obj_align(name, LV_ALIGN_TOP_LEFT, 14, 12);
  lv_obj_align(text(popupBox, &lv_font_montserrat_16, look.muted, pair ? "wants to connect to your OSSM" : "wants to control your OSSM"), LV_ALIGN_TOP_LEFT, 14, 42);
  if (pair) {
    char code[8];
    appCodeText(r.code, code);
    lv_obj_t *number = text(popupBox, &lv_font_montserrat_30, look.accent, code);
    lv_obj_set_style_text_letter_space(number, 4, 0);
    lv_obj_align(number, LV_ALIGN_TOP_MID, 0, 78);
  } else {
    lv_obj_t *body = text(popupBox, &lv_font_montserrat_16, look.text, "After this, tips and buttons there can move it. STOP here keeps working.");
    lv_obj_set_width(body, 292);
    lv_obj_align(body, LV_ALIGN_TOP_LEFT, 14, 74);
  }
  popupValue = text(popupBox, &lv_font_montserrat_14, look.muted);
  lv_obj_align(popupValue, LV_ALIGN_TOP_LEFT, 14, 138);
  requestNote();
}

static void endRequest() {
  const bool back = requestOverControl;
  closePopup();
  if (back) pagesOpen(Page::Control);
}

static void answerRequest(bool allow) {
  if (allow ? !mayAllow() : !mayAnswer()) return;
  const uint32_t number = requestShown;
  endRequest();
  requestLater = 0;  // when the answer does not arrive it comes back
  act.apps(allow ? AppsAction::Allow : AppsAction::Refuse, number);
  // Until the next state tells it itself
  state.apps.request.answering = true;
}

static void updateRequest() {
  const AppRequest &r = state.apps.request;
  if (popup == Popup::Request) {
    if (r.number != requestShown) endRequest();
    else requestNote();
  }
  if (r.number == 0) requestLater = 0;
  // Not over a question or number that is open: that one first
  if (popup == Popup::None && r.number != 0 && !r.answering && r.number != requestLater) showRequest();
}

static uint32_t askedApp = 0;
static Page appsFrom = Page::Wifi;
static void forgetApp() { act.apps(AppsAction::Forget, askedApp); }
static void newKey() { act.apps(AppsAction::NewKey, 0); }

// What a row does, shown by holding it; null: its name says it all
static const char *helpText(uint8_t id) {
  switch (id) {
    case ROW_SOUND: return "A short sound from the speaker when you tap the screen. Choose which one, and how loud. The knobs and keys make no sound.";
    case ROW_SHORTCUT: return "On Control: press to open this shortcut, double press to link depth and stroke, hold to reset knob 4. In menus: double press for Control.";
    case ROW_VIBRATE: return "The remote vibrates briefly when you press a knob or key.";
    case ROW_FULL: return "A sound when the battery is fully charged. The remote must be switched on while it charges. You hear it now when you turn this on.";
    case ROW_TUNE: return "A short tune with the animation when the remote is switched on. It is as loud as Volume under Sounds. You hear it now when you turn this on.";
    case ROW_MUTE: return "Turns the sound of taps off, or on again.";
    case ROW_BRIGHTNESS: return "The brightness of this screen. Lower saves battery.";
    case ROW_SWIPE: return "What a swipe down from the top edge does on the main and Streaming screen. A swipe up goes back to the main screen.";
    case ROW_BOOST: return "Hold the right knob while you turn the speed: it then changes 2 or 3 times as fast, up and down. The speed limit stays.";
    case ROW_TOUCH: return "Off: the screen ignores fingers, so nothing is tapped by accident. The knobs and keys do everything, also turning this on again.";
    case ROW_DARK: return "Light text on a dark screen, or the other way around. The remote restarts for this, so stop the machine first.";
    case ROW_CHARGE: return "How fast the battery charges. Higher is faster, but never choose more than your battery is rated for. When in doubt: 100 mA.";
    case ROW_ADDONS: return "Extras that most people do not need: EJECT and OSSM Streaming Tools. Switched off, they are not in the menus.";
    case ROW_EJECT:
      return "On: hold the on-screen Menu button to set depth and stroke to 0. A running machine moves out and stays there. "
             "It does not control an EJECT pump: this OSSM firmware has none.";
    case ROW_LIMITS: return "How fast, deep and long tips and viewers may move the machine. They never go past these.";
    case ROW_LIMIT + OST_MAX_SPEED: return "The highest speed in a show. Lower works at once, higher builds up slowly.";
    case ROW_LIMIT + OST_MAX_DEPTH: return "How far in a show may go. Lower works at once, higher builds up slowly.";
    case ROW_LIMIT + OST_MAX_STROKE: return "The longest stroke in a show. Lower works at once, higher builds up slowly.";
    case ROW_LIMIT + OST_MIN_DEPTH: return "The depth of a show does not go below this. Always less than the maximum depth.";
    case ROW_USE_OST:
      return "OSSM Streaming Tools (unreleased) links live tips to motion. On: the menu gets a Streaming tile. Off: this remote does not connect to it. "
             "Cannot change while the machine runs.";
    case ROW_WEB: return "Shows an address to open in a browser on a computer, with every setting, the colours of this remote, an own start-up sound and updates. Needs the home WiFi.";
    case ROW_APPS: return "Lets OSSM Streaming Tools use your OSSM: compare a code and allow it here. Also shows which apps have access, and takes it away again.";
    case ROW_ADD_APP: return page == Page::Apps ? "Opens your OSSM for one app, for 2 minutes. OST finds it, both show the same code, and you allow it here. No link or key to copy." : nullptr;
    case ROW_LINK: return "Only for the Streaming screen and the comfort limits on this remote. OST hands out a link for that, which you paste on a page that this remote opens.";
    case ROW_NEWKEY: return "For when somebody else has an old link, QR code or key of your OSSM: those stop working. The apps in this list keep their access. Other remotes set up the WiFi again.";
    case ROW_PAIR:
      if (page == Page::Wifi && state.connected) return "Shows an address to open on a computer or phone, where you paste a link from OST or the OSSM's viewer. With newer firmware on the OSSM, OST needs no link: see Updates.";
      return "Needed once. Shows an address to open on a computer or phone, where you paste a link from OST or the OSSM's viewer. "
                          "Then Streaming, Torque and Pull out work.";
    case ROW_UPDATES: return "New firmware for this remote or for the OSSM, over WiFi.";
    case ROW_UPDATE: return "New firmware for this remote, over WiFi: from the internet, or a file from your computer. Your settings are kept.";
    case ROW_OSSM_UPDATE: return "New firmware for the OSSM, downloaded and installed by this remote. Needs the home WiFi. The machine stops and restarts.";
    case ROW_ON: return "The machine gives way when it meets resistance, instead of pushing on with full force. Works with every pattern.";
    case ROW_FORCE: return "How hard the machine may push before it gives way. Lower is gentler. On any screen: hold the left knob and turn the right one.";
    case ROW_PROFILE: return "How it reacts to resistance. Soft gives way the most, then Balanced and Firm. Persistent tries again the most times.";
    case ROW_HOMEWIFI:
      return state.homeWifi ? "The remote and the OSSM leave the WiFi and talk directly, which works anywhere. Torque and Streaming need the WiFi. It is kept for later."
                            : "The remote and the OSSM go back to your home WiFi. Torque, Streaming, Pull out and the live view need it.";
    case ROW_RECONNECT: return "Looks for your OSSM on every channel. The pairing and all settings stay. Also works while it moves.";
    case ROW_STATUS: return "Which OSSM, how it is connected, the channel and addresses, and what went wrong last.";
    case ROW_OSSMS: return "Shows every OSSM that is switched on and near, to choose yours or read its key again. The pairing you have stays until the new one answers.";
    case ROW_RENAME: return page == Page::Setup ? nullptr : "A name of your own, up to 20 characters. The OSSM keeps it, so the viewer and OST show it too. Empty: the usual name again.";
    case ROW_SETUP: return "Goes through the first steps again: the name, and how you use the OSSM. Nothing is erased, and you can stop at any moment.";
    case ROW_FORGET: return "The remote forgets which OSSM is yours, and its key. The WiFi stays.";
    case ROW_MORE: return "Everything else by hand: reconnect, work without WiFi, set up again, choose another OSSM, or forget.";
    case ROW_ERASE: return "The remote and the OSSM forget the WiFi network and its password. The pairing stays.";
    case ROW_IMPROV: return "Use an Improv Wi-Fi client to send the network over Bluetooth. The remote joins first and then sends the settings to the OSSM.";
    case ROW_NETWORK: return "Scan a QR code with your phone, choose the network and enter its password. The remote then sets up the OSSM too. What works now stays until the new one does.";
    case ROW_VIEWER: return "A QR code that opens the OSSM's live viewer on your phone. It includes the control code, so do not share it.";
    default: return nullptr;
  }
}

static void showHelp() {
  if (popup != Popup::None || focused >= rowCount) return;
  const char *help = helpText(rows[focused].id);
  if (!help) return;
  openPopup(Popup::Help);
  lv_obj_align(text(popupBox, &lv_font_montserrat_22, look.text, rows[focused].label), LV_ALIGN_TOP_LEFT, 14, 10);
  lv_obj_t *body = text(popupBox, &lv_font_montserrat_16, look.muted, help);
  lv_obj_set_width(body, 292);
  lv_obj_align(body, LV_ALIGN_TOP_LEFT, 14, 42);
}

// Only help uses this longer delay. Keep the normal timing for keys and tile editing.
static void helpPress(lv_event_t *e) {
  static lv_point_t start;
  static uint32_t since;
  static bool cancelled;
  lv_indev_t *touch = lv_indev_active();
  lv_point_t point;
  lv_indev_get_point(touch, &point);
  if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
    start = point;
    since = lv_tick_get();
    cancelled = false;
    return;
  }
  if (cancelled) return;
  if (lv_indev_get_scroll_obj(touch) || abs(point.x - start.x) > 8 || abs(point.y - start.y) > 8) {
    cancelled = true;
    return;
  }
  if (lv_tick_elaps(since) < INFO_HOLD_MS) return;
  cancelled = true;
  rowHeld(e);
}

static void rowHeld(lv_event_t *e) {
  focused = (int)(intptr_t)lv_event_get_user_data(e);
  if (page == Page::Quick && popup == Popup::None) {
    lv_indev_wait_release(lv_indev_active());
    editQuick = true; // rebuild after LVGL has finished dispatching the event
    return;
  }
  drawRows();
  if (page == Page::Patterns) showPreview();
  else showHelp();
  // Lifting the finger must not also change the setting
  if (popup == Popup::Help || page == Page::Patterns) lv_indev_wait_release(lv_indev_active());
  drawKeys();
}

// ---- What the rows do ----

static void ostStart() { act.ost("start", nullptr); }
static void ostResume() { act.ost("resume", nullptr); }
static void ostClear() { act.ost("clear-queue", nullptr); }
static int wantedCharge = 0;
static void setCharge() {
  act.setting(PagesSetting::ChargeMa, wantedCharge);
  pagesOpen(Page::Settings);
}
static int askedLimit = 0;
static void ossmInstall() { act.ossmUpdate(true); }
static void setDark() { act.setting(PagesSetting::Dark, !state.dark); }

static void choose(int index) {
  char name[64];
  switch (page) {
    case Page::Patterns:
      act.pattern(index);
      pagesOpen(Page::Control);
      break;
    case Page::Scenes:
      if (nameAt(state.ost.scenes, index, name, sizeof(name))) act.ost("obs-scene", name);
      pagesOpen(Page::Streaming);
      break;
    case Page::Ossms: act.connection(ConnectionAction::PairOssm, index); break;
    case Page::Sound: act.setting(PagesSetting::Sound, index); break;  // it plays: stay to compare
    case Page::Swipe:
      act.setting(PagesSetting::Swipe, index);
      pagesOpen(Page::Settings);
      break;
    case Page::Shortcut:
      act.setting(PagesSetting::Shortcut, index);
      pagesOpen(Page::Settings);
      break;
    case Page::Charge:
      wantedCharge = PAGES_CHARGE_MA[index];
      if (wantedCharge <= state.chargeMa || wantedCharge <= 100) setCharge();
      else {
        snprintf(name, sizeof(name), "Charge with %d mA?", wantedCharge);
        askConfirm(name, "Only when the battery is rated for this current. Too much can damage it or cause a fire.", "Yes", true, setCharge);
      }
      break;
    default: break;
  }
}

void pagesConfirm(const char *title, const char *question, const char *yes, void (*done)()) {
  if (page == Page::Control) pagesOpen(Page::Wifi);
  askConfirm(title, question, yes, false, done);
}

void pagesAskTakeOver(const char *who, void (*done)()) {
  const bool control = page == Page::Control;
  if (control) pagesOpen(Page::Menu);
  char title[40];
  snprintf(title, sizeof(title), "%s controls it", who);
  askConfirm(title, "Take over? It then listens to this remote and no longer to the other. Nothing moves until you press START again.", "Take over", false, done);
  confirmOverControl = control;
  draw();
}

void pagesAskLimit(const char *title, const char *question, const char *yes, bool danger, void (*raise)(), void (*keep)()) {
  if (page != Page::Control || popup != Popup::None) return;
  pagesOpen(Page::Menu);
  askConfirm(title, question, raise ? yes : "OK", danger, raise ? raise : keep);
  declined = keep;
  declineKey = raise ? "Keep" : "Back";
  confirmOverControl = asksLimit = true;
  draw();
}

bool pagesAsksLimit() { return asksLimit; }

static void eraseWifi() { act.connection(ConnectionAction::EraseWifi, 0); }
static void forgetPairing() { act.connection(ConnectionAction::ForgetPairing, 0); }

static int heard = 2;  // the last sound chosen, for turning it on again

static void activate() {
  if (focused >= rowCount || !rows[focused].enabled) return;
  if (page == Page::QuickChoice) {
    for (const auto &item : quickItems) {
      if (item.id != rows[focused].id) continue;
      state.quick.slots[quickSlot] = 1 + (&item - quickItems);
      act.saveQuick(state.quick);
      pagesOpen(Page::Quick);
      return;
    }
    return;
  }
  switch (rows[focused].id) {
    case ROW_PATTERNS: pagesOpen(Page::Patterns); break;
    case ROW_TORQUE: pagesOpen(Page::Torque); break;
    case ROW_STREAMING: pagesOpen(Page::Streaming); break;
    case ROW_WIFI: {
      const Page from = page;
      pagesOpen(Page::Wifi);
      if (from == Page::Settings) backTo = from;
      break;
    }
    case ROW_RETRACT:
      askConfirm("Pull out?", "Moves all the way out. The next Start uses the previous depth and stroke.", "Pull out", true, []() {
        if (state.canPullOut && !keyStops()) act.retract();
        pagesOpen(Page::Control);
      });
      break;
    case ROW_SETTINGS: pagesOpen(Page::Settings); break;
    case ROW_VIEWER: if (state.viewer) act.viewer(); break;
    case ROW_PAIR:
    case ROW_LINK: act.pair(); break;
    case ROW_APPS:
      appsFrom = page;
      pagesOpen(Page::Apps);
      break;
    case ROW_ADD_APP:
      // Before the page: main.cpp closes the window when that is left
      if (state.apps.ready) {
        act.apps(AppsAction::Open, 0);
        state.apps.step = AppStep::Opening;
      }
      if (page != Page::AddApp) pagesOpen(Page::AddApp);
      break;
    case ROW_CLOSE: pagesOpen(Page::Apps); break;
    case ROW_REQUEST:
      if (state.apps.request.number) showRequest();
      break;
    case ROW_NEWKEY:
      askConfirm("New access key?", "Old viewer links, QR codes and typed-in keys stop working. Apps in the list stay connected. The OSSM restarts; it takes about a minute.", "New key", true, newKey);
      break;
    case ROW_WEB: act.web(); break;
    case ROW_ON: act.torque(!state.torque.on); break;
    case ROW_FORCE: askNumber("Force", "Turn, then press OK", forceShown(), 1, 100, 1, act.force); break;
    case ROW_PROFILE: act.profile((state.torque.profile + 1) % 4); break;
    case ROW_PLAY:
      if (!state.ost.held || state.ost.homing) act.ost("pause", nullptr);
      else if (ostNeedsHoming(state.ost))
        askConfirm("Start OSSM?", "The OSSM may move to calibrate first. Keep its path clear. The queue can then start.", "Start", false, ostStart);
      else askConfirm("Resume?", "Tips can move the machine after that.", "Resume", false, ostResume);
      break;
    case ROW_SKIP: act.ost("skip", nullptr); break;
    case ROW_SCENE: pagesOpen(Page::Scenes); break;
    case ROW_LIMITS: pagesOpen(Page::Limits); break;
    case ROW_LIMIT + OST_MAX_SPEED:
    case ROW_LIMIT + OST_MAX_DEPTH:
    case ROW_LIMIT + OST_MAX_STROKE:
    case ROW_LIMIT + OST_MIN_DEPTH: {
      askedLimit = rows[focused].id - ROW_LIMIT;
      // Its bounds now: the two depths never pass each other
      int shown[OST_LIMITS];
      for (int i = 0; i < OST_LIMITS; i++) shown[i] = limitShown(i);
      askNumber(rows[focused].label, "Turn, then press OK", shown[askedLimit], ostLimitClamp(shown, askedLimit, 0),
                ostLimitClamp(shown, askedLimit, 100), 1, [](int percent) { setLimit(askedLimit, percent); });
      break;
    }
    case ROW_VOTE: act.ost(state.ost.voteOpen ? "vote-close" : "vote-start", nullptr); break;
    case ROW_WHEEL: act.ost("wheel-spin", nullptr); break;
    case ROW_CLEAR: askConfirm("Clear the queue?", "All waiting tips are removed.", "Clear", true, ostClear); break;
    case ROW_RENAME: pagesOpen(Page::Rename); break;
    case ROW_SETUP: act.setup(SetupAction::Start, 0); break;
    case ROW_NEXT: act.setup(SetupAction::Next, 0); break;
    case ROW_USE: act.setup(SetupAction::Use, focused); break;
    case ROW_WIFI_ON: act.setup(SetupAction::Wifi, 0); break;
    case ROW_WITHOUT: act.setup(SetupAction::WithoutWifi, 0); break;
    case ROW_RETRY: act.setting(PagesSetting::HomeWifi, state.homeWifi); break;
    case ROW_HOMEWIFI: act.setting(PagesSetting::HomeWifi, page == Page::AddApp || !state.homeWifi); break;
    case ROW_NETWORK: act.wifiSetup(); break;
    case ROW_IMPROV: act.improv(); break;
    case ROW_RECONNECT: act.connection(ConnectionAction::Reconnect, 0); break;
    case ROW_STATUS: pagesOpen(Page::Connection); break;
    case ROW_MORE: pagesOpen(Page::MoreWifi); break;
    case ROW_PROGRESS: pagesOpen(Page::Progress); break;
    case ROW_OSSMS: pagesOpen(Page::Ossms); break;
    case ROW_SEARCH: act.connection(ConnectionAction::SearchOssms, 0); break;
    case ROW_FORGET:
      askConfirm("Forget this OSSM?", "The remote forgets this OSSM and its key. After that it uses the first OSSM that answers, or the one you choose.", "Forget", true, forgetPairing);
      break;
    case ROW_ERASE:
      askConfirm("Erase WiFi?", "The remote and the OSSM forget the network. Torque, Streaming and the live view stop until you add WiFi again.", "Erase", true, eraseWifi);
      break;
    case ROW_CANCEL: act.connection(ConnectionAction::Cancel, 0); break;
    case ROW_READY: act.connection(ConnectionAction::Close, 0); break;
    case ROW_AGAIN: act.connection(ConnectionAction::Retry, 0); break;
    case ROW_DIRECT: act.setting(PagesSetting::HomeWifi, false); break;
    case ROW_VIBRATE: act.setting(PagesSetting::Vibrate, !state.vibrate); break;
    case ROW_USE_OST:
      if (state.streaming)
        askConfirm("OST (unreleased)", "OSSM Streaming Tools links live tips to motion. Disable to hide Streaming and disconnect this remote from OST.", "Disable", false,
                   []() { if (!state.running) act.setting(PagesSetting::Streaming, false); });
      else
        askConfirm("OST (unreleased)", "OSSM Streaming Tools links live tips to motion. Enable to show Streaming and connect to OST on your computer.", "Enable", false,
                   []() { if (!state.running) act.setting(PagesSetting::Streaming, true); });
      break;
    case ROW_SOUND: pagesOpen(Page::Sound); break;
    case ROW_VOLUME: act.setting(PagesSetting::Volume, (state.volume + 1) % 3); break;
    case ROW_SHORTCUT: pagesOpen(Page::Shortcut); break;
    case ROW_FULL: act.setting(PagesSetting::FullSound, !state.fullSound); break;
    case ROW_TUNE: act.setting(PagesSetting::Tune, !state.tune); break;
    case ROW_MUTE: act.setting(PagesSetting::Sound, state.sound > 0 ? 0 : heard); break;
    case ROW_BRIGHTNESS: act.setting(PagesSetting::Brightness, (state.brightness + 1) % 3); break;
    case ROW_SWIPE: pagesOpen(Page::Swipe); break;
    case ROW_BOOST: act.setting(PagesSetting::Boost, state.boost % 3 + 1); break;
    case ROW_TOUCH:
      if (!state.touch) act.setting(PagesSetting::Touch, true);
      else askConfirm("Turn off touch?", "The screen then ignores your fingers; the knobs and keys keep working. To turn it on again: left knob for the menu, then Settings, Touch screen.", "Turn off", false,
                      []() { act.setting(PagesSetting::Touch, false); });
      break;
    case ROW_DARK: askConfirm(state.dark ? "Light mode?" : "Dark mode?", "The remote restarts for this.", "Restart", false, setDark); break;
    case ROW_CHARGE: pagesOpen(Page::Charge); break;
    case ROW_ADDONS: pagesOpen(Page::Addons); break;
    case ROW_EJECT:
      if (state.eject)
        askConfirm("Disable EJECT?", "Holding Menu on the touchscreen will no longer reset depth and stroke to zero. Pull out stays available in the menu.", "Disable", false,
                   []() { act.setting(PagesSetting::Eject, false); });
      else
        askConfirm("Enable EJECT?", "Hold Menu on the touchscreen to set depth and stroke to zero. If running, the machine moves out. The left knob still controls Torque.", "Enable", true,
                   []() { act.setting(PagesSetting::Eject, true); });
      break;
    case ROW_UPDATES: pagesOpen(Page::Updates); break;
    case ROW_UPDATE: act.update(); break;
    case ROW_OSSM_UPDATE: pagesOpen(Page::OssmUpdate); break;
    case ROW_INSTALL:
      if (state.ossmUpdate.phase == OssmUpdateView::Phase::Available)
        askConfirm("Update the OSSM?", "The motor switches off and the OSSM restarts. Keep both switched on, about 2 minutes.", "Install", false, ossmInstall);
      else act.ossmUpdate(false);
      break;
    case ROW_CHOICE: choose(focused); break;
    default: {
      const int at = rows[focused].id - ROW_APP;
      if (at < 0 || at >= state.apps.count) break;
      char question[128];
      snprintf(question, sizeof(question), "%s is disconnected at once and loses its access. To use it again, connect it again.", state.apps.apps[at].name);
      askedApp = state.apps.apps[at].number;
      askConfirm("Forget this app?", question, "Forget", true, forgetApp);
      break;
    }
  }
}

// ---- Typing a name ----

// Only what the OSSM takes, and the screen has: no accents, " or backslash
#define NAMER_SPACE "space"
#define NAMER_SAVE "Save"
static const char *const NAMER_LOWER[] = {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n", "a", "s", "d", "f", "g", "h", "j", "k", "l", "\n",
                                          LV_SYMBOL_UP, "z", "x", "c", "v", "b", "n", "m", LV_SYMBOL_BACKSPACE, "\n", "123", "-", NAMER_SPACE, "'", NAMER_SAVE, ""};
static const char *const NAMER_UPPER[] = {"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n", "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
                                          LV_SYMBOL_UP, "Z", "X", "C", "V", "B", "N", "M", LV_SYMBOL_BACKSPACE, "\n", "123", "-", NAMER_SPACE, "'", NAMER_SAVE, ""};
static const char *const NAMER_SIGNS[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n", "@", "#", "&", "*", "+", "=", "/", "(", ")", "\n",
                                          "_", ".", ",", ":", ";", "!", "?", "%", LV_SYMBOL_BACKSPACE, "\n", "abc", "-", NAMER_SPACE, "'", NAMER_SAVE, ""};
static const int NAMER_KEYS = 10 + 9 + 9 + 5, NAMER_SHIFT = 19;

static lv_obj_t *namer = nullptr, *namerText, *namerCount, *namerNote, *namerKeys;
static char newName[DEVICE_OWN_NAME_MAX + 1] = "";
static const char *const *namerMap = NAMER_UPPER;
static bool namerByKnob = false;  // the knob chose a key: pressing it types that
static bool namerSent = false;

static const char *namerKey() {
  const uint32_t key = lv_buttonmatrix_get_selected_button(namerKeys);
  const char *name = key == LV_BUTTONMATRIX_BUTTON_NONE ? nullptr : lv_buttonmatrix_get_button_text(namerKeys, key);
  return name ? name : "";
}
static bool namerTypes() { return namer && namerByKnob && strcmp(namerKey(), NAMER_SAVE) != 0; }

static void setNamerMap(const char *const *map) {
  if (map == namerMap) return;
  namerMap = map;
  const uint32_t key = lv_buttonmatrix_get_selected_button(namerKeys);
  lv_buttonmatrix_set_map(namerKeys, map);
  // The same places in every map
  lv_buttonmatrix_set_selected_button(namerKeys, key);
}

static void saveName() {
  if (state.naming == NameStep::Busy) return;
  namerSent = true;
  act.rename(newName);
  // Until the next state tells it itself
  state.naming = NameStep::Busy;
}

static void typeKey() {
  const char *key = namerKey();
  size_t len = strlen(newName);
  if (!key[0] || state.naming == NameStep::Busy) return;
  if (!strcmp(key, NAMER_SAVE)) return saveName();
  namerSent = false;  // what went wrong was read
  if (!strcmp(key, LV_SYMBOL_UP)) return setNamerMap(namerMap == NAMER_UPPER ? NAMER_LOWER : NAMER_UPPER);
  if (!strcmp(key, "123")) return setNamerMap(NAMER_SIGNS);
  if (!strcmp(key, "abc")) return setNamerMap(NAMER_LOWER);
  if (!strcmp(key, LV_SYMBOL_BACKSPACE)) {
    if (len > 0) newName[len - 1] = '\0';
  } else if (len < DEVICE_OWN_NAME_MAX) {
    const bool space = !strcmp(key, NAMER_SPACE);
    if (space && (len == 0 || newName[len - 1] == ' ')) return;
    newName[len] = space ? ' ' : key[0];
    newName[len + 1] = '\0';
  }
  // A capital to begin with, then small letters
  if (namerMap != NAMER_SIGNS) setNamerMap(newName[0] ? NAMER_LOWER : NAMER_UPPER);
}

static void namerTouched(lv_event_t *) {
  namerByKnob = false;
  lv_obj_remove_state(namerKeys, LV_STATE_FOCUS_KEY);
  typeKey();
  draw();
}

static void startNamer() {
  if (page != Page::Rename) return;
  snprintf(newName, sizeof(newName), "%s", state.ownName);
  namerMap = newName[0] ? NAMER_LOWER : NAMER_UPPER;
  namerByKnob = !state.touch;
  namerSent = false;
}

static void buildNamer() {
  namer = box(list.screen, 0, BAR, 320, KEYS_Y - 3 - BAR, look.back, 0);
  lv_obj_t *field = box(namer, 6, 2, 308, 32, look.card, 9);
  namerText = text(field, &lv_font_montserrat_18, look.text);
  lv_obj_align(namerText, LV_ALIGN_LEFT_MID, 10, 0);
  namerCount = text(field, &lv_font_montserrat_12, look.muted);
  lv_obj_align(namerCount, LV_ALIGN_RIGHT_MID, -10, 0);
  namerNote = text(namer, &lv_font_montserrat_14, look.muted);
  lv_obj_set_size(namerNote, 304, 18);
  lv_label_set_long_mode(namerNote, LV_LABEL_LONG_DOT);
  lv_obj_set_pos(namerNote, 10, 36);

  namerKeys = lv_buttonmatrix_create(namer);
  lv_obj_remove_style_all(namerKeys);
  lv_obj_set_pos(namerKeys, 2, 56);
  lv_obj_set_size(namerKeys, 316, KEYS_Y - 3 - BAR - 56);
  lv_obj_set_style_pad_gap(namerKeys, 3, 0);
  lv_obj_set_style_text_font(namerKeys, &lv_font_montserrat_18, LV_PART_ITEMS);
  lv_obj_set_style_text_color(namerKeys, color(look.text), LV_PART_ITEMS);
  lv_obj_set_style_bg_color(namerKeys, color(look.card), LV_PART_ITEMS);
  lv_obj_set_style_bg_opa(namerKeys, LV_OPA_COVER, LV_PART_ITEMS);
  lv_obj_set_style_radius(namerKeys, 6, LV_PART_ITEMS);
  for (lv_state_t chosen : {LV_STATE_PRESSED, LV_STATE_FOCUS_KEY}) {
    lv_obj_set_style_bg_color(namerKeys, color(look.focus), (lv_style_selector_t)LV_PART_ITEMS | chosen);
    lv_obj_set_style_text_color(namerKeys, color(ink(look.focus)), (lv_style_selector_t)LV_PART_ITEMS | chosen);
  }
  lv_buttonmatrix_set_map(namerKeys, namerMap);
  static lv_buttonmatrix_ctrl_t widths[NAMER_KEYS];
  for (int i = 0; i < NAMER_KEYS; i++) {
    static const uint8_t LAST[] = {3, 2, 8, 2, 4};
    const int width = i < 19 ? 1 : i < 28 ? i == NAMER_SHIFT || i == 27 ? 3 : 2 : LAST[i - 28];
    // Only the backspace repeats while it is held
    widths[i] = (lv_buttonmatrix_ctrl_t)(width | (i == 27 ? 0 : LV_BUTTONMATRIX_CTRL_NO_REPEAT));
  }
  lv_buttonmatrix_set_ctrl_map(namerKeys, widths);
  lv_obj_add_event_cb(namerKeys, namerTouched, LV_EVENT_VALUE_CHANGED, nullptr);
  if (namerByKnob) turnNamer(0);
}

static void drawNamer() {
  if (page != Page::Rename) {
    if (namer) lv_obj_delete(namer);
    namer = nullptr;
    return;
  }
  if (!namer) buildNamer();
  char shown[48];
  const bool empty = !newName[0];
  // Empty: what it is called then
  if (empty) snprintf(shown, sizeof(shown), "|%s", state.usualName);
  else snprintf(shown, sizeof(shown), "%s|", newName);
  setText(namerText, shown);
  setTint(namerText, empty ? look.muted : look.text);
  snprintf(shown, sizeof(shown), "%d/%d", (int)strlen(newName), DEVICE_OWN_NAME_MAX);
  setText(namerCount, shown);
  const bool failed = namerSent && state.naming == NameStep::Failed;
  setText(namerNote, namerSent && state.naming == NameStep::Busy ? "Saving..." : failed ? state.nameError
                     : empty ? "Empty: the usual name." : "Visible to others on your WiFi.");
  setTint(namerNote, failed ? ORANGE : look.muted);
}

static void turnNamer(int steps) {
  if (!namer) return;
  int key = (int)lv_buttonmatrix_get_selected_button(namerKeys);
  if (key < 0 || key >= NAMER_KEYS) key = 0;
  else if (namerByKnob) key = ((key + steps) % NAMER_KEYS + NAMER_KEYS) % NAMER_KEYS;
  namerByKnob = true;
  lv_obj_add_state(namerKeys, LV_STATE_FOCUS_KEY);
  lv_buttonmatrix_set_selected_button(namerKeys, key);
  lv_obj_invalidate(namerKeys);
  drawKeys();
}

static void pressNamer() {
  if (namerTypes()) typeKey();
  else saveName();
}

// Saved: back to where it was opened
static void updateNamer() {
  if (page != Page::Rename || !namerSent || state.naming != NameStep::Done) return;
  namerSent = false;
  const bool setup = state.setup != SetupStep::Off;
  pagesOpen(Page::MoreWifi);
  if (setup) act.setup(SetupAction::Next, 0);
}

// ---- Keys and knobs ----

// The middle key, while it is down
static bool keyDown = false, keyDone = false, motorDone = false;
static bool startOnRelease = false;
static uint32_t keySince = 0;
static uint32_t holdMs() { return state.holdMs; }
static const uint32_t HOLD_SHOWN = 200;  // not for a short press

static void middleKey(Frame &f, const char *name, uint32_t background) {
  uint32_t held = keyDown ? lv_tick_elaps(keySince) : 0;
  bool holding = held >= HOLD_SHOWN;
  setShown(f.hold, holding);
  if (holding) {
    if (held > holdMs()) held = holdMs();
    int32_t width = (state.touch ? 100 : 153) * (int32_t)(held - HOLD_SHOWN) / (int32_t)(holdMs() - HOLD_SHOWN);
    lv_obj_set_size(f.hold, width, state.touch ? KEYS_H : 21);
    lv_obj_set_style_radius(f.hold, state.touch ? 10 : 6, 0);
    char left[16] = "Off request";
    int tenths = (holdMs() - held + 99) / 100;
    if (!motorDone) snprintf(left, sizeof(left), "Off in %d.%d", tenths / 10, tenths % 10);
    setKey(f, 1, left, 0x4A1A24);
    return;
  }
  if (keyStops()) setKey(f, 1, "STOP", RED);
  else if (state.stopped) setKey(f, 1, "Stopped", GREY);
  else if (state.guarded) setKey(f, 1, "Stopped", GREY);
  else setKey(f, 1, name, background);
}

static void drawKeys() {
  Frame &f = page == Page::Control ? control : list;
  arrangeKeys(f);
  if (page == Page::Control) {
    setKnobs(f, "Speed", "Depth", "Stroke", lv_label_get_text(sensationTitle));
    setKey(f, 0, "Menu", look.focus);
    middleKey(f, state.connected ? "Start" : "Connect", state.connected ? GREEN : look.focus);
    char name[16];
    nameAt(SHORTCUT_NAMES, shortcut(), name, sizeof(name));
    setKey(f, 2, name, look.focus);
    return;
  }
  middleKey(f, page != Page::Setup ? "Control" : state.setup == SetupStep::Ready ? "Close" : "Later", look.focus);
  if (popup == Popup::Number) setKnobs(f, "Change", "", "", "Change");
  else if (popup != Popup::None) setKnobs(f, "", "", "", "");
  else if (page == Page::Limits) setKnobs(f, "Change", "", "", "Choose");
  else setKnobs(f, "", "", "", "Choose");
  if (page == Page::Progress && state.progress.active && popup == Popup::None) {
    setKey(f, 0, "Hide", look.focus);
    if (!keyStops() && !state.stopped && !state.guarded && !keyDown) setKey(f, 1, "Control", look.focus);
    setKey(f, 2, "Cancel", look.focus);
  } else if (popup == Popup::Confirm) {
    setKey(f, 0, declineKey, look.focus);
    setKey(f, 2, confirmKey, confirmDanger ? RED : GREEN);
  } else if (popup == Popup::Number) {
    setKey(f, 0, "Cancel", look.focus);
    setKey(f, 2, "OK", GREEN);
  } else if (popup == Popup::Request) {
    setKey(f, 0, "Refuse", mayAnswer() ? look.focus : GREY);
    setKey(f, 2, "Allow", mayAllow() ? GREEN : GREY);
  } else if (popup == Popup::Preview) {
    setKey(f, 0, "Back", look.focus);
    setKey(f, 2, "Select", look.focus);
  } else if (page == Page::Rename) {
    setKey(f, 0, "Back", look.focus);
    setKey(f, 2, namerTypes() ? "Type" : "Save", namerTypes() ? look.focus : state.naming == NameStep::Busy ? GREY : GREEN);
  } else if (page == Page::Setup && popup == Popup::None) {
    setKey(f, 0, state.setupBack ? "Back" : "", look.focus);
    setKey(f, 2, rowCount > 0 ? "OK" : "", look.focus);
  } else {
    // Help: both close it
    setKey(f, 0, "Back", look.focus);
    setKey(f, 2, "OK", look.focus);
  }
}

// Above everything, also a panel; STOP stays within reach
static void drawWarning() {
  static lv_obj_t *warning = nullptr, *action = nullptr;
  if (!state.stopNotConfirmed || !used) {
    if (warning) lv_obj_delete(warning);
    warning = nullptr;
    return;
  }
  lv_obj_t *top = lv_layer_top();
  if (!warning) {
    warning = box(top, 0, 0, 320, 240, look.back, 0);
    lv_obj_add_flag(warning, LV_OBJ_FLAG_CLICKABLE);
    auto banner = box(warning, 0, 0, 320, 46, RED, 0);
    lv_obj_center(text(banner, &lv_font_montserrat_20, WHITE, "Stop not confirmed"));
    auto note = text(warning, &lv_font_montserrat_16, look.text,
                     "If the machine is still moving,\nswitch off the power.");
    lv_obj_set_style_text_align(note, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(note, LV_ALIGN_TOP_MID, 0, 72);
    auto hint = text(warning, &lv_font_montserrat_14, look.text, "Hold STOP to request motor off");
    lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 164);
    auto retry = box(warning, 56, KEYS_Y, 208, KEYS_H, RED, 10);
    lv_obj_add_flag(retry, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(retry, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_add_event_cb(retry, keyMiddleDown, LV_EVENT_PRESSED, nullptr);
    lv_obj_add_event_cb(retry, keyMiddleUp, LV_EVENT_RELEASED, nullptr);
    lv_obj_add_event_cb(retry, keyMiddleLost, LV_EVENT_PRESS_LOST, nullptr);
    action = text(retry, &lv_font_montserrat_16, WHITE);
    lv_obj_center(action);
  }
  setText(action, keyDown && motorDone ? "Motor off requested" : keyDown ? "STOP requested" : "STOP again");
  // A panel may have been opened later
  if (lv_obj_get_index(warning) != (int32_t)lv_obj_get_child_count(top) - 1) lv_obj_move_foreground(warning);
}

static void draw() {
  drawWarning();
  if (page != Page::Control) {
    setText(list.title, pageTitle());
    describe();
    drawRows();
    setShown(progressBar, page == Page::OssmUpdate && updatingOssm());
    lv_bar_set_value(progressBar, state.ossmUpdate.progress, LV_ANIM_OFF);
  }
  bool meter = page == Page::Control && feels();
  const int32_t nameWidth = meter ? 148 : 300;
  if (page == Page::Control && lv_obj_get_style_width(patternLabel, LV_PART_MAIN) != nameWidth) {
    // The pattern's name makes room for it, also when Torque was switched on another page
    lv_obj_set_width(patternLabel, nameWidth);
    lv_obj_set_height(patternLabel, 24);
    lv_obj_set_style_text_font(patternLabel, meter ? &lv_font_montserrat_16 : &lv_font_montserrat_20, 0);
    lv_obj_align(patternLabel, LV_ALIGN_TOP_MID, meter ? -78 : 0, BAR + (meter ? 5 : 2));
  }
  updateMeter(controlMeter, meter);
  if (page == Page::Control) {
    const char *notice = state.offerPullOut ? "Pull out: press STOP key again" :
                         state.awaitingPullOut ? "Pull out: waiting for standstill" : state.notice;
    setText(noticeText, notice);
    setShown(noticeText, notice[0] != '\0');
  }
  bool torque = page == Page::Torque && feels() && !state.torque.message[0];
  updateMeter(torqueMeter, torque);
  if (page != Page::Control) {
    setShown(note, noteText[0] && !torque);
    setShown(progressText, hasText());
    setShown(progressSpinner, page == Page::Setup ? state.setup == SetupStep::Find && !state.setupFound : page == Page::AddApp ? addingApp() : page == Page::Progress && state.progress.active);
    const char *shown = page == Page::Setup ? setupText() : page == Page::AddApp ? addAppText() : state.progress.text;
    if (hasText() && strcmp(lv_label_get_text(progressText), shown) != 0) {
      lv_label_set_text(progressText, shown);
      lv_point_t size;
      lv_text_get_size(&size, shown, &lv_font_montserrat_16, 0, 0, 296, LV_TEXT_FLAG_NONE);
      lv_obj_set_style_text_font(progressText, size.y <= PROGRESS_H - 6 ? &lv_font_montserrat_16 : &lv_font_montserrat_14, 0);
    }
  }
  drawNamer();
  drawKeys();
  updateBattery(page == Page::Control ? control : list);
  updateLink();
}

Page pagesCurrent() { return page; }
bool pagesPopupOpen() { return popup != Popup::None; }
const char *pagesFocusedLabel() { return page != Page::Control && focused < rowCount ? rows[focused].label : ""; }

// Until the first start is over, everything it opens comes back to it
static Page landing(Page next) {
  if (state.setup == SetupStep::Off) return next == Page::Setup ? Page::Control : next;
  switch (next) {
    case Page::Progress: case Page::AddApp: case Page::Ossms: case Page::Rename: return next;
    default: return Page::Setup;
  }
}

void pagesOpen(Page next) {
  next = landing(next);
  previewPending = false;
  closePopup();
  if (page == Page::Menu && focused < rowCount) remembered = rows[focused].id;
  if (next == Page::Control || next == Page::Menu) backTo = Page::Menu;
  if (page == Page::Quick) {
    quickSlot = focused;
    quickLink = next;
  }
  bool returning = next == Page::Quick && page != Page::Control && page == quickLink;
  if (next == Page::Control || next == Page::Menu || next == Page::Quick) quickLink = Page::Control;
  page = next;
  focused = returning ? quickSlot : 0;
  if (next == Page::Patterns) focused = state.pattern;
  if (next == Page::Sound) focused = state.sound;
  if (next == Page::Shortcut) focused = shortcut();
  if (next == Page::Swipe) focused = swipe();
  if (next == Page::Setup && state.setup == SetupStep::Use) focused = (int)state.setupUse;
  if (next == Page::Rename) startNamer();
  if (next == Page::Scenes && ostSceneIndex(state.ost) > 0) focused = ostSceneIndex(state.ost);
  builtCount = -1;
  if (next == Page::Control) remembered = ROW_NONE;
  draw();
  if (used) lv_screen_load(next == Page::Control ? control.screen : list.screen);
}

void pagesTurn(int steps) {
  if (steps == 0 || page == Page::Control) return;
  if (popup == Popup::Preview) {
    browsePreview(steps);
    return;
  }
  if (page == Page::Patterns && rowCount > 0) {
    previewPending = true;
    previewSince = lv_tick_get();
  }
  if (popup == Popup::Number) changeNumber(steps);
  if (popup == Popup::None && page == Page::Rename) {
    turnNamer(steps);
    return;
  }
  if (popup != Popup::None || rowCount == 0) return;
  focused += steps;
  if (focused < 0) focused = 0;
  if (focused >= rowCount) focused = rowCount - 1;
  drawRows();
}

void pagesLeftKnob(int steps) {
  if (steps == 0) return;
  if (popup == Popup::Number) changeNumber(steps);
  if (page != Page::Limits || popup != Popup::None || focused >= rowCount) return;
  int limit = rows[focused].id - ROW_LIMIT;
  if (limit == OST_MAX_SPEED && state.boosting) steps *= state.boost;
  setLimit(limit, limitShown(limit) + steps);
  draw();
}

static void updateForce() {
  uint32_t since = lv_tick_elaps(forceEdit.at);
  if (!mayForce()) forceEdit.changed = false;
  if (forceEdit.changed && !forceEdit.sent && since >= LIMIT_SEND_MS) {
    act.force(forceEdit.percent);
    forceEdit.sent = true;
  } else if (forceEdit.changed && forceEdit.sent && (state.torque.force == forceEdit.percent || since > LIMIT_KEEP_MS)) {
    forceEdit.changed = false;  // taken, or refused: what the OSSM says counts
  }
  // As long as the knob is held, and a moment after a turn
  bool shown = popup == Popup::None && (state.forceHeld || (forceBox && turnedForce && since <= FORCE_SHOWN_MS));
  if (!shown) turnedForce = false;
  if (shown) drawForce();
  else hideForce();
}

bool pagesForceKnob(int steps) {
  if (!used || popup != Popup::None) return false;
  if (steps == 0) return true;
  int percent = forceShown() + steps;
  forceEdit.at = lv_tick_get();
  turnedForce = true;
  if (mayForce()) {
    forceEdit.percent = percent < 1 ? 1 : percent > 100 ? 100 : percent;
    forceEdit.changed = true;
    forceEdit.sent = false;
  }
  drawForce();
  return true;
}

void pagesLeft() {
  if (state.stopNotConfirmed) return;
  if (popup == Popup::Request) {
    answerRequest(false);
    draw();
    return;
  }
  if (popup != Popup::None) {
    const bool back = confirmOverControl;
    void (*no)() = declined;
    closePopup();
    if (back) pagesOpen(Page::Control);
    if (no) no();
    draw();
    return;
  }
  if (page != Page::Control && page == quickLink) {
    pagesOpen(Page::Quick);
    return;
  }
  switch (page) {
    case Page::Control: pagesOpen(Page::Menu); break;
    case Page::Menu: pagesOpen(Page::Control); break;
    case Page::Limits:
    case Page::Scenes: pagesOpen(Page::Streaming); break;
    case Page::Charge:
    case Page::Sound:
    case Page::Shortcut:
    case Page::Swipe:
    case Page::Addons:
    case Page::Updates: pagesOpen(Page::Settings); break;
    case Page::OssmUpdate: pagesOpen(Page::Updates); break;
    case Page::Setup:
      if (state.setupBack) act.setup(SetupAction::Back, 0);
      break;
    case Page::Rename:
    case Page::Connection:
    case Page::Ossms: pagesOpen(Page::MoreWifi); break;
    case Page::Progress:
    case Page::MoreWifi: pagesOpen(Page::Wifi); break;
    case Page::Apps: pagesOpen(appsFrom); break;
    case Page::AddApp: pagesOpen(Page::Apps); break;
    default: {
      Page to = backTo;
      backTo = Page::Menu;
      pagesOpen(to);
      break;
    }
  }
}

void pagesLeftHold() {
  if (state.stopNotConfirmed) return;
  if (page == Page::Control && state.eject) act.pullOut();
}

void pagesMiddleDown() {
  keyDown = true;
  startOnRelease = page == Page::Control && state.connected;
  motorDone = false;
  keySince = lv_tick_get();
  keyDone = keyStops() || state.stopped || state.guarded;
  if (keyStops()) act.stop();
  else if (state.stopped) act.stop();
}

void pagesMiddleUp() {
  bool press = keyDown && !keyDone && !motorDone;
  keyDown = false;
  if (!press) return;
  if (page == Page::Control && !state.connected) pagesOpen(Page::Wifi);
  else if (page == Page::Control && startOnRelease && !keyStops() && !state.stopped && !state.guarded) act.start();
  else if (page == Page::Setup && popup == Popup::None) act.setup(SetupAction::Leave, 0);
  else pagesOpen(Page::Control);
}

void pagesMiddle() {
  pagesMiddleDown();
  pagesMiddleUp();
}

static void keyMiddleLost(lv_event_t *) { keyDown = false; }

void pagesRight() {
  if (state.stopNotConfirmed) return;
  if (popup == Popup::Number) {
    int value = number;
    void (*done)(int) = numberDone;
    closePopup();
    done(value);
  } else if (popup == Popup::Confirm) {
    void (*done)() = confirmed;
    const bool back = confirmOverControl;
    closePopup();
    if (back) pagesOpen(Page::Control);
    done();
  } else if (popup == Popup::Request) {
    answerRequest(true);
  } else if (popup == Popup::Preview) {
    bool unchanged = exampleAt(focused) == preview;
    closePopup();
    if (unchanged) choose(focused);
  } else if (popup == Popup::Help) {
    closePopup();
  } else if (page == Page::Control) {
    pagesOpen(SHORTCUTS[shortcut()]);
    backTo = Page::Control;
    return;
  } else if (page == Page::Rename) {
    pressNamer();
  } else {
    activate();
  }
  draw();
}

void pagesRightDouble() {
  if (state.stopNotConfirmed) return;
  if (popup == Popup::None && page == Page::Rename) {
    // Quick typing
    pagesRight();
    pagesRight();
  } else if (page != Page::Control && page != Page::Setup && popup != Popup::Request) {
    pagesOpen(Page::Control);
  }
}

void pagesRightHold() {
  if (state.stopNotConfirmed) return;
  if (page == Page::Quick && popup == Popup::None) {
    pagesOpen(Page::QuickChoice);
    return;
  }
  if (page == Page::Control || page == Page::Rename) return;
  if (page == Page::Patterns) showPreview();
  else showHelp();
  drawKeys();
}

void pagesUpdate(const PagesState &next) {
  state = next;
  if (state.stopNotConfirmed) keyDone = true;
  if (!used) return;
  if (state.sound > 0) heard = state.sound;
  if (page == Page::Progress && !state.progress.shown) pagesOpen(Page::Wifi);
  // It began or ended, or goes to its next step
  static SetupStep setup = SetupStep::Off;
  if (landing(page) != page) pagesOpen(page);
  else if (page == Page::Setup && setup != state.setup) pagesOpen(page);
  setup = state.setup;
  updateNamer();
  sendLimits();
  updateForce();
  // Also when nothing moves: a paused motor holds the rod
  if (keyDown && !motorDone && lv_tick_elaps(keySince) >= holdMs()) {
    motorDone = true;
    act.motorOff();
  }
  setShown(linkedLabel, state.linked);
  if (state.boosting) {
    char times[8];
    snprintf(times, sizeof(times), "%dx", state.boost);
    setText(boostText, times);
  }
  setShown(boostBadge, state.boosting);
  if (editQuick && page == Page::Quick && popup == Popup::None) pagesOpen(Page::QuickChoice);
  editQuick = false;
  if (tapped && popup == Popup::None && page != Page::Control) pagesRight();
  tapped = false;
  // Other choices from here: begin at the first
  static AppStep before = AppStep::Idle;
  if (page == Page::AddApp && state.apps.step != before) {
    focused = 0;
    builtCount = -1;
  }
  before = state.apps.step;
  updateRequest();
  draw();
  updatePreview();
}

// ---- Swipes ----

static int32_t touchedY = 0;

static void onSwipe(lv_event_t *e) {
  lv_indev_t *indev = (lv_indev_t *)lv_event_get_target(e);
  if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
    lv_point_t point;
    lv_indev_get_point(indev, &point);
    previewPending = false;
    touchedY = point.y;
    return;
  }
  lv_obj_t *obj = (lv_obj_t *)lv_event_get_param(e);
  // Not on a panel over the screen
  if (!used || !obj || lv_obj_get_screen(obj) != (page == Page::Control ? control.screen : list.screen)) return;
  lv_dir_t way = lv_indev_get_gesture_dir(indev);
  if (popup == Popup::Preview && touchedY >= BAR && touchedY < KEYS_Y &&
      (way == LV_DIR_LEFT || way == LV_DIR_RIGHT)) {
    lv_indev_wait_release(indev);
    browsePreview(way == LV_DIR_LEFT ? 1 : -1);
    return;
  }
  if (page == Page::Setup || page == Page::Rename) {
    // Leads nowhere, and is no tap on the key it started at. Not on STOP.
    if (lv_indev_get_active_obj() != list.key[1]) lv_indev_wait_release(indev);
    return;
  }
  if (way == LV_DIR_TOP) {
    // Up: back to Control. A list that is longer than the screen scrolls
    // instead, there it starts at the keys. Not on START/STOP: that one stops
    // at once, and may be held to switch the motor off.
    lv_obj_t *key = lv_indev_get_active_obj();
    if (key == list.key[1] || key == control.key[1] || (page == Page::Control && touchedY < KEYS_Y)) return;
    lv_indev_wait_release(indev);
    if (page == Page::Control) return;  // only no tap on the key
    // Quick settings lie over the screen they were opened from
    if (page == Page::Quick) pagesLeft();
    else pagesOpen(Page::Control);
    return;
  }
  if (popup != Popup::None) return;
  if (way != LV_DIR_BOTTOM || touchedY >= BAR + NOTE_H || (page != Page::Control && page != Page::Streaming)) return;
  // Lifting the finger must not also tap where it started
  lv_indev_wait_release(indev);
  if (swipe() == 0) return;
  Page to = SWIPES[swipe()];
  if (to == page) to = Page::Control;  // back and forth
  Page from = page;
  quickLink = Page::Control;
  pagesOpen(to);
  if (to != Page::Control) backTo = from;
}

void pagesAttach(lv_indev_t *indev) {
  lv_indev_add_event_cb(indev, onSwipe, LV_EVENT_PRESSED, nullptr);
  lv_indev_add_event_cb(indev, onSwipe, LV_EVENT_GESTURE, nullptr);
}

// ---- Setup ----

struct Widgets {
  lv_obj_t *home, *speedSlider, *speedValue, *depthSlider, *depthValue, *strokeSlider, *strokeValue, *sensationSlider;
  lv_obj_t *pattern, *connect, *keyL, *keyM, *keyR;
};
static Widgets original;

static void useWidgets(const Widgets &w) {
  ui_Home = w.home;
  ui_homespeedslider = w.speedSlider;
  ui_homespeedvalue = w.speedValue;
  ui_homedepthslider = w.depthSlider;
  ui_homedepthvalue = w.depthValue;
  ui_homestrokeslider = w.strokeSlider;
  ui_homestrokevalue = w.strokeValue;
  ui_homesensationslider = w.sensationSlider;
  ui_HomePatternLabel = w.pattern;
  ui_connect = w.connect;
  ui_HomeButtonL = w.keyL;
  ui_HomeButtonM = w.keyM;
  ui_HomeButtonR = w.keyR;
}

static bool ownLook = false;
static const Palette *standard = &DARK;

static void buildList();
static void useOwn();

void pagesTheme(uint32_t *colors) { memcpy(colors, &look, sizeof(look)); }

void pagesSetTheme(const uint32_t *colors) {
  static_assert(sizeof(Palette) == PAGES_COLORS * sizeof(uint32_t), "pages.h");
  ownLook = colors != nullptr;
  if (colors) memcpy(&look, colors, sizeof(look));
  else look = *standard;
  if (!control.screen) return;

  // The same screens again in the new colours, with the values they showed:
  // main.cpp reads the speed back from its slider
  closePopup();
  lv_obj_t *const oldControl = control.screen, *const oldList = list.screen;
  lv_obj_t *const oldLabels[] = {patternLabel, speedValue, depthValue, strokeValue, sensationTitle, sensationText};
  lv_obj_t *const oldSliders[] = {speedSlider, depthHidden, rangeSlider, sensationSlider};
  buildControl();
  buildList();
  lv_obj_t *const labels[] = {patternLabel, speedValue, depthValue, strokeValue, sensationTitle, sensationText};
  lv_obj_t *const sliders[] = {speedSlider, depthHidden, rangeSlider, sensationSlider};
  for (int i = 0; i < 4; i++) setText(labels[i], lv_label_get_text(oldLabels[i]));
  fitEffect(sensationTitle, lv_label_get_text(oldLabels[4]), 14);
  fitEffect(sensationText, lv_label_get_text(oldLabels[5]), 37);
  for (int i = 0; i < 4; i++) {
    lv_slider_set_range(sliders[i], lv_slider_get_min_value(oldSliders[i]), lv_slider_get_max_value(oldSliders[i]));
    lv_slider_set_value(sliders[i], lv_slider_get_value(oldSliders[i]), LV_ANIM_OFF);
  }
  lv_slider_set_start_value(rangeSlider, lv_slider_get_left_value(oldSliders[2]), LV_ANIM_OFF);
  builtCount = shownFocus = -1;
  if (used) {
    useOwn();
    draw();
    lv_screen_load(page == Page::Control ? control.screen : list.screen);
  }
  lv_obj_delete(oldControl);
  lv_obj_delete(oldList);
}

void pagesInit(bool dark, const PagesActions &actions) {
  standard = dark ? &DARK : &LIGHT;
  if (!ownLook) look = *standard;
  act = actions;
  original = {ui_Home, ui_homespeedslider, ui_homespeedvalue, ui_homedepthslider, ui_homedepthvalue, ui_homestrokeslider,
              ui_homestrokevalue, ui_homesensationslider, ui_HomePatternLabel, ui_connect, ui_HomeButtonL, ui_HomeButtonM,
              ui_HomeButtonR};
  buildControl();
  buildList();
}

static void buildList() {
  namer = nullptr;  // it was on the screen before this one
  buildFrame(list, false);
  // A name can make it long
  lv_obj_set_size(list.title, 246, lv_font_get_line_height(&lv_font_montserrat_16));
  lv_label_set_long_mode(list.title, LV_LABEL_LONG_DOT);
  note = text(list.screen, &lv_font_montserrat_14, look.muted);
  lv_obj_set_width(note, 304);
  lv_label_set_long_mode(note, LV_LABEL_LONG_DOT);
  lv_obj_set_height(note, 18);
  lv_obj_set_pos(note, 10, BAR + 2);
  buildMeter(torqueMeter, list.screen, 10, BAR + 1, 300, 20);
  progressBar = lv_bar_create(list.screen);
  lv_obj_set_size(progressBar, 296, 18);
  lv_obj_set_pos(progressBar, 12, 146);
  lv_obj_set_style_bg_color(progressBar, color(look.track), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(progressBar, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(progressBar, color(GREEN), LV_PART_INDICATOR);
  lv_obj_add_flag(progressBar, LV_OBJ_FLAG_HIDDEN);
  progressText = text(list.screen, &lv_font_montserrat_16, look.text);
  lv_obj_set_width(progressText, 296);
  lv_label_set_long_mode(progressText, LV_LABEL_LONG_WRAP);
  lv_obj_set_pos(progressText, 12, BAR + 6);
  lv_obj_add_flag(progressText, LV_OBJ_FLAG_HIDDEN);
  progressSpinner = lv_spinner_create(list.screen);
  lv_obj_set_size(progressSpinner, 48, 48);
  lv_obj_set_pos(progressSpinner, 188, BAR + PROGRESS_H + 18);
  lv_obj_set_style_arc_width(progressSpinner, 5, LV_PART_MAIN);
  lv_obj_set_style_arc_width(progressSpinner, 5, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(progressSpinner, color(look.track), LV_PART_MAIN);
  lv_obj_set_style_arc_color(progressSpinner, color(look.accent), LV_PART_INDICATOR);
  lv_obj_remove_flag(progressSpinner, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(progressSpinner, LV_OBJ_FLAG_HIDDEN);
  area = lv_obj_create(list.screen);
  lv_obj_remove_style_all(area);
  lv_obj_set_scroll_dir(area, LV_DIR_VER);
  // Keep the thumb visible in the six-pixel margin whenever the list overflows.
  lv_obj_set_scrollbar_mode(area, LV_SCROLLBAR_MODE_AUTO);
  lv_obj_set_style_width(area, 4, LV_PART_SCROLLBAR);
  lv_obj_set_style_pad_right(area, 1, LV_PART_SCROLLBAR);
  lv_obj_set_style_radius(area, LV_RADIUS_CIRCLE, LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_color(area, color(look.accent), LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_opa(area, LV_OPA_COVER, LV_PART_SCROLLBAR);
}

bool pagesStopWarning() { return used && state.stopNotConfirmed; }
bool pagesUsed() { return used; }

static void useOwn() {
  useWidgets({control.screen, speedSlider, speedValue, depthHidden, depthValue, rangeSlider, strokeValue,
              sensationSlider, patternLabel, control.title, control.key[0], control.key[1], control.key[2]});
}

void pagesUse(bool on) {
  if (on == used) return;
  used = on;
  if (on) useOwn();
  else useWidgets(original);
  if (on) pagesOpen(Page::Control);
  else {
    closePopup();
    hideForce();
    forceEdit.changed = false;
    page = Page::Control;
    lv_screen_load(ui_Start);
  }
}
