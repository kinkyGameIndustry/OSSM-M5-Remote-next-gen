// Renders the real OSSM-M5-Remote LVGL screens (src/ui/ui.c) on a computer,
// 320x240 RGB565, for the README. Run render.sh instead of building this directly.
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include "lvgl.h"
#include "ui/ui.h"
#include "language.h"
#include "overlay.h"
#include "improv_ble.h"
#include "boot_animation.h"
#include "power_off.h"
#include "pages.h"
#include "knob_hold.h"
#include "stop_double_click.h"
#include "wifi_flow.h"

#include <initializer_list>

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

// What the screens asked main.cpp to do
static char asked[96] = "";
static void ask(const char *what, int value = 0) { snprintf(asked, sizeof asked, "%s %d", what, value); }
static PagesState state;
static const PagesActions ACTIONS = {
    []() { ask("start"); }, []() { ask("stop"); }, []() { ask("pullout"); }, []() { ask("again"); }, []() { ask("motor-off"); }, [](int i) { ask("pattern", i); },
    [](bool on) { ask("torque", on); }, [](int v) { ask("force", v); }, [](int i) { ask("profile", i); },
    [](const char *action, const char *name) { snprintf(asked, sizeof asked, "ost %s%s%s", action, name ? " " : "", name ? name : ""); },
    [](int limit, int percent) { snprintf(asked, sizeof asked, "limit %d %d", limit, percent); },
    []() { ask("pair"); }, []() { ask("web"); }, []() { ask("viewer"); }, []() { ask("wifi"); }, []() { ask("update"); },
    [](bool install) { ask("ossm-update", install); },
    [](PagesSetting s, int v) { snprintf(asked, sizeof asked, "setting %d %d", (int)s, v); },
    [](const QuickLayout &layout) { state.quick = layout; }, []() { ask("improv"); },
    [](ConnectionAction action, int value) { snprintf(asked, sizeof asked, "connection %d %d", (int)action, value); },
    [](AppsAction action, uint32_t number) { snprintf(asked, sizeof asked, "apps %d %u", (int)action, (unsigned)number); },
    [](const char *name) { snprintf(asked, sizeof asked, "rename '%s'", name); },
    [](SetupAction action, int value) { snprintf(asked, sizeof asked, "setup %d %d", (int)action, value); }};
static bool did(const char *what) {
  bool same = strcmp(asked, what) == 0;
  if (!same) fprintf(stderr, "asked \"%s\", not \"%s\"\n", asked, what);
  asked[0] = '\0';
  return same;
}

static lv_display_t *display;

static void page(const char *name) {
  pagesUpdate(state);
  shot(display, lv_screen_active(), name);
}

// as the Home branch of loop() in main.cpp shows the values
static void home(int speed, int depth, int stroke, int sensation, const char *pattern, const char *name) {
  lv_slider_set_value(ui_homespeedslider, speed, LV_ANIM_OFF);
  lv_label_set_text_fmt(ui_homespeedvalue, "%d", speed);
  lv_label_set_text_fmt(ui_homedepthvalue, "%d", depth);
  lv_bar_set_start_value(ui_homestrokeslider, depth - stroke, LV_ANIM_OFF);
  lv_slider_set_value(ui_homestrokeslider, depth, LV_ANIM_OFF);
  lv_label_set_text_fmt(ui_homestrokevalue, "%d", stroke);
  lv_slider_set_value(ui_homesensationslider, sensation, LV_ANIM_OFF);
  lv_label_set_text(ui_HomePatternLabel, pattern);
  pagesShowSensation(pattern, sensation);
  page(name);
}

// A finger, through LVGL's own touch handling
static lv_point_t finger;
static bool touching = false;
static lv_indev_t *touch;
static void readTouch(lv_indev_t *, lv_indev_data_t *data) {
  data->point = finger;
  data->state = touching ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}
static void swipe(int x, int from, int to, int dx = 0) {
  for (int i = 0; i <= 10; i++) {
    finger = {x + dx * i / 10, from + (to - from) * i / 10};
    touching = true;
    now_ms += 20;
    lv_indev_read(touch);
  }
  touching = false;
  now_ms += 20;
  lv_indev_read(touch);
  pagesUpdate(state);
  for (int i = 0; i < 20; i++) { now_ms += 20; lv_timer_handler(); }
}

static void focusOn(const char *label) {
  pagesTurn(-99);
  for (int i = 0; i < 40 && strcmp(pagesFocusedLabel(), label) != 0; i++) pagesTurn(1);
  expect(strcmp(pagesFocusedLabel(), label) == 0, label);
}

// Inspect the rendered margin so an unstyled (invisible) scrollbar fails too.
static int scrollIndicatorY() {
  lv_refr_now(display);
  for (int y = 28; y < 196; ++y)
    if (fb[y * 320 + 317] != fb[y * 320 + 319]) return y;
  return -1;
}

static void swipes() {
  expect(pagesCurrent() == Page::Control, "swipes start at Control");
  swipe(100, 5, 120);
  expect(pagesCurrent() == Page::Quick && asked[0] == '\0', "swipe down: quick settings, and nothing tapped");
  page("39-quick");
  expect(scrollIndicatorY() == -1, "no scrollbar on a full grid that fits");
  focusOn("Sound");
  pagesRight();
  expect(did("setting 6 0"), "quick: sound off");
  focusOn("Screen");
  pagesRight();
  expect(did("setting 12 2"), "quick: brightness");
  // Hold a disabled tile. Releasing must not select the row underneath.
  finger = {50, 150};
  touching = true;
  for (int i = 0; i < 40; ++i) {
    now_ms += 20;
    lv_indev_read(touch);
    pagesUpdate(state);
  }
  touching = false;
  now_ms += 20;
  lv_indev_read(touch);
  pagesUpdate(state);
  expect(pagesCurrent() == Page::QuickChoice && !asked[0], "hold opens tile picker");
  page("39b-quick-choice");
  expect(scrollIndicatorY() >= 0, "edit tile has a scrollbar");
  focusOn("Connections");
  pagesRight();
  page("39c-quick-custom");
  expect(pagesCurrent() == Page::Quick && state.quick.slots[3] && !strcmp(pagesFocusedLabel(), "Connections"), "replace fourth tile");
  pagesRight();
  expect(pagesCurrent() == Page::Wifi, "quick link opens WiFi");
  pagesLeft();
  expect(pagesCurrent() == Page::Quick && !strcmp(pagesFocusedLabel(), "Connections"), "back to tile");
  pagesRightHold();
  focusOn("Volume");
  pagesLeft();
  expect(!strcmp(pagesFocusedLabel(), "Connections"), "cancel preserves tile");
  pagesRightHold();
  focusOn("Boot sound");
  pagesRight();
  pagesRight();
  expect(did(state.tune ? "setting 13 0" : "setting 13 1"), "custom quick toggle");
  state.quick = QuickLayout{};
  pagesUpdate(state);
  swipe(100, 180, 60);
  expect(pagesCurrent() == Page::Control && asked[0] == '\0', "swipe up closes it");
  swipe(100, 100, 190);
  expect(pagesCurrent() == Page::Control, "only from the top");
  state.swipe = 6;
  pagesUpdate(state);
  swipe(200, 10, 130);
  expect(pagesCurrent() == Page::Streaming, "swipe down: streaming");
  swipe(200, 10, 130);
  expect(pagesCurrent() == Page::Control, "and again: back");
  state.swipe = 3;
  pagesUpdate(state);
  swipe(200, 10, 130);
  expect(pagesCurrent() == Page::Torque, "swipe down: torque");
  pagesLeft();
  expect(pagesCurrent() == Page::Control, "Back to where the swipe was");
  state.swipe = 0;
  pagesUpdate(state);
  swipe(200, 10, 130);
  expect(pagesCurrent() == Page::Control && asked[0] == '\0', "swipe off");
  state.swipe = 1;
  // Up: back to Control
  swipe(100, 220, 100);
  expect(pagesCurrent() == Page::Control && asked[0] == '\0', "swipe up on Control: nothing");
  for (Page from : {Page::Menu, Page::Torque, Page::Streaming, Page::Charge, Page::Updates, Page::Wifi, Page::Settings, Page::Patterns}) {
    pagesOpen(from);
    pagesUpdate(state);
    swipe(50, 220, 100);
    expect(pagesCurrent() == Page::Control && asked[0] == '\0', "swipe up from the keys: Control, and nothing tapped");
  }
  pagesOpen(Page::Menu);
  pagesUpdate(state);
  swipe(100, 180, 60);
  expect(pagesCurrent() == Page::Control && asked[0] == '\0', "swipe up on the menu's tiles");
  pagesOpen(Page::Settings);
  pagesUpdate(state);
  int topY = scrollIndicatorY();
  expect(topY >= 0, "settings scrollbar visible before scrolling");
  auto pressRow = [](int samples, int y) {
    touching = true;
    finger = {100, y};
    for (int i = 0; i < samples; ++i) {
      now_ms += 20;
      lv_indev_read(touch);
      pagesUpdate(state);
    }
  };
  auto releaseRow = []() {
    touching = false;
    now_ms += 20;
    lv_indev_read(touch);
    pagesUpdate(state);
  };
  lv_obj_update_layout(lv_screen_active());
  pressRow(45, 100);
  releaseRow();
  expect(!pagesPopupOpen() && !asked[0] && pagesCurrent() == Page::Settings, "brief hold does nothing");
  pressRow(25, 100);
  pressRow(45, 80);
  releaseRow();
  expect(!pagesPopupOpen() && !asked[0], "moving cancels help");
  pressRow(65, 100);
  releaseRow();
  expect(pagesPopupOpen() && !asked[0], "stationary hold opens help without activating row");
  pagesLeft();
  for (int i = 0; i < 15; i++) swipe(100, 180, 60);
  expect(scrollIndicatorY() > topY, "scrollbar follows touch");
  expect(pagesCurrent() == Page::Settings && asked[0] == '\0', "a long list scrolls, also at its end");
  pagesRightHold();
  expect(pagesPopupOpen(), "help open");
  pagesUpdate(state);
  for (int i = 0; i < 5; i++) { now_ms += 20; lv_timer_handler(); }
  swipe(100, 180, 60);
  expect(pagesCurrent() == Page::Control && !pagesPopupOpen() && asked[0] == '\0', "swipe up in a panel: Control");
  pagesOpen(Page::Streaming);
  pagesUpdate(state);
  pagesOpen(Page::Settings);
  state.running = true;
  pagesUpdate(state);
  swipe(160, 220, 100);
  expect(did("stop 0") && pagesCurrent() == Page::Settings, "from STOP: stops, and no swipe");
  state.running = false;
  pagesUpdate(state);
  pagesOpen(Page::Control);
  state.boosting = true;
  page("42-home-boost");
  state.boosting = false;
  // Touch off: names instead of keys
  state.touch = false;
  page("40-home-no-touch");
  state.running = true;
  page("40b-home-no-touch-running");
  state.running = false;
  pagesUpdate(state);
  pagesLeft();
  page("40c-menu-no-touch");
  state.touch = true;
  pagesLeft();
  page("40d-home-touch-again");
}

// What Torque feels, and the key held
static void resistance() {
  TorqueView before = state.torque;
  state.running = true;
  state.torque.resistance = 12;
  page("45-home-resistance-low");
  state.torque.resistance = 64;
  page("45b-home-resistance");
  state.torque.step = TorqueStep::Give;
  page("45c-home-giving-way");
  state.torque.step = TorqueStep::Retry;
  state.torque.attempt = 2;
  state.torque.attempts = 3;
  page("45d-home-retry");
  state.torque.step = TorqueStep::Push;
  state.torque.shorter = true;
  pagesOpen(Page::Torque);
  page("46-torque-resistance");
  // Switched off here: the pattern's name takes its place back on Control
  expect(lv_obj_get_style_width(ui_HomePatternLabel, LV_PART_MAIN) == 148, "pattern name beside the resistance");
  state.torque.on = false;
  pagesUpdate(state);
  pagesOpen(Page::Control);
  pagesUpdate(state);
  expect(lv_obj_get_style_width(ui_HomePatternLabel, LV_PART_MAIN) == 300, "pattern name centred after Torque off");
  state.torque = before;
  state.running = false;
  state.torque.on = false;
  state.torque.motorOff = true;
  page("47-home-motor-off");
  // Stopped by itself: the key does nothing for a moment, then it is START
  state.guarded = true;
  page("53-home-stopped-itself");
  asked[0] = '\0';
  pagesMiddle();
  expect(asked[0] == '\0', "no start while guarded");
  state.guarded = false;
  strcpy(state.torque.fault, "tracking");
  page("54-home-error");
  pagesMiddle();
  expect(did("start 0"), "START comes back by itself");
  state.torque = before;
  pagesUpdate(state);
  asked[0] = '\0';
  // A finger that stays on the key: only the motor off, no start
  finger = {160, 218};
  auto hold = [](int ms) {
    touching = true;
    for (int i = 0; i < ms / 20; i++) { now_ms += 20; lv_indev_read(touch); pagesUpdate(state); }
  };
  auto letGo = []() { touching = false; lv_indev_read(touch); pagesUpdate(state); };
  hold(700);
  expect(asked[0] == '\0', "not off before the time is over");
  page("48-home-hold");
  hold(600);
  expect(did("motor-off 0"), "START held: motor off");
  letGo();
  expect(asked[0] == '\0', "and no start when it is let go");
  hold(100);
  letGo();
  expect(did("start 0"), "a tap starts");
  // STOP and pulling out on the way down, however quick
  state.running = true;
  pagesUpdate(state);
  pagesMiddleDown();
  expect(did("stop 0"), "STOP on the way down");
  state.running = false;
  state.stopped = true;
  pagesUpdate(state);
  pagesMiddleUp();
  expect(asked[0] == '\0', "and nothing on the way up");
  pagesMiddleDown();
  expect(did("stop 0"), "repeat STOP on the second press");
  state.stopped = false;
  pagesUpdate(state);
  pagesMiddleUp();
  expect(asked[0] == '\0', "never a start after that");
}

// Other colours while the screens are shown
static void themes() {
  const uint32_t ocean[] = {0x0B1620, 0x14283A, 0x2B4A63, 0xEAF6FF, 0x8FB3CC, 0x5CD0E6, 0x1C7FA8};
  const uint32_t pale[] = {0xFFF7F0, 0xFFFFFF, 0xF0D9C4, 0x2B1B10, 0x7A6250, 0xB3541E, 0xFFC94D};
  lv_slider_set_value(ui_homespeedslider, 120, LV_ANIM_OFF);
  pagesSetTheme(ocean);
  expect(lv_screen_active() == ui_Home && lv_slider_get_value(ui_homespeedslider) == 120, "a theme keeps the values");
  page("50-theme-control");
  pagesOpen(Page::Settings);
  pagesSetTheme(pale);
  page("50b-theme-light-settings");
  pagesTurn(3);
  expect(pagesCurrent() == Page::Settings && !strcmp(pagesFocusedLabel(), "Hold right knob: speed"), "and the page");
  uint32_t now[PAGES_COLORS];
  pagesTheme(now);
  expect(now[6] == 0xFFC94D, "reads the theme back");
  pagesSetTheme(nullptr);
  pagesOpen(Page::Control);
  page("50c-theme-standard");
}

// What wifi_flow.cpp says, with an OSSM that does what each step needs
struct FakeHost : WifiFlowHost {
  FlowTest test_ = FlowTest::Running;
  FlowSend sent_ = FlowSend::Searching;
  uint32_t counter = 0;
  void test(const char *, const char *) override {}
  FlowTest tested() override { return test_; }
  void testEnd() override {}
  void search() override {}
  void pin(uint8_t) override {}
  void release() override {}
  uint32_t command(int32_t) override { return ++counter; }
  void send(const uint8_t *, const char *, const char *, uint32_t) override {}
  FlowSend sent() override { return sent_; }
  void sendCancel() override {}
  void saveNext(const char *, const char *, const uint8_t *) override {}
  void useNext() override {}
  void commitNext() override {}
  void dropNext() override {}
  void enable(bool) override {}
  void forget() override {}
  void sendDirect() override {}
  void pair(const uint8_t *) override {}
  void newKey() override {}
  void paired(bool) override {}
};

// The page with this text: everything above the buttons, the title before the battery
static void progressPage(WifiFlow &flow, const FlowInput &in, uint32_t now, const char *name) {
  ProgressView &p = state.progress;
  p.shown = flow.shown();
  p.active = flow.active();
  p.failed = flow.step() == FlowStep::Failed;
  p.wifi = flow.step() == FlowStep::Done && (flow.kind() == FlowKind::Setup || flow.kind() == FlowKind::Home);
  p.direct = flow.kind() == FlowKind::Setup || flow.kind() == FlowKind::Home;
  flow.text("OSSM 42AB", in, now, p.title, sizeof(p.title), p.text, sizeof(p.text));
  pagesUpdate(state);
  if (pagesCurrent() != Page::Progress) pagesOpen(Page::Progress);
  lv_obj_t *screen = lv_screen_active();
  lv_obj_update_layout(screen);
  bool title = false, body = false;
  for (uint32_t i = 0; i < lv_obj_get_child_count(screen); i++) {
    lv_obj_t *label = lv_obj_get_child(screen, i);
    if (!lv_obj_check_type(label, &lv_label_class)) continue;
    if (!strcmp(lv_label_get_text(label), p.title)) title = lv_obj_get_x2(label) < 258;
    if (!strcmp(lv_label_get_text(label), p.text)) body = p.text[0] && lv_obj_get_y2(label) <= 112;
  }
  if (!title || !body) fprintf(stderr, "\"%s\": \"%s\"\n", p.title, p.text);
  expect(title && body, "a title and a text that fit");
  if (name) page(name);
}

static void progress() {
  FakeHost host;
  WifiFlow flow(host);
  uint32_t now = 1000;
  FlowInput in;
  in.connected = in.identity = in.device.link = in.device.known = true;
  const uint8_t id[6] = {0x24, 0x58, 0x7c, 0x7c, 0x42, 0xab};
  memcpy(in.mac, id, 6);
  memcpy(in.device.status.deviceId, id, 6);
  in.device.status.features = DEVICE_FEATURES_REMOTE | DEVICE_FEATURE_WIFI;
  in.device.generation = 1;
  // Also with the longest name a network can have
  for (const char *ssid : {"MyNetwork", "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW"}) {
    const bool shots = ssid[0] == 'M';
    auto next = [&](const char *name = nullptr) { flow.update(in, now += 100); progressPage(flow, in, now, shots ? name : nullptr); };
    host.test_ = FlowTest::Running;
    host.sent_ = FlowSend::Searching;
    in.device.status.flags = DEVICE_FLAG_WANTS_WIFI | DEVICE_FLAG_HOME_WIFI;
    in.device.status.network = 1;
    flow.setup(ssid, "a password", false, now);
    next();
    next("13a-progress-test");
    asked[0] = '\0';
    expect(!strcmp(pagesFocusedLabel(), "Cancel"), "cancel while it goes on");
    pagesRight();
    expect(did("connection 5 0"), "cancelled");
    host.test_ = FlowTest::Works;
    next();
    next();
    now += 9000;
    next();
    now += 1000;
    in.messages++;
    next("13b-progress-prepare");
    next();
    in.device.status.ack = host.counter;
    next();
    in.device.status.flags = DEVICE_FLAG_BLUETOOTH;
    next();
    host.sent_ = FlowSend::Connecting;
    next("13c-progress-send");
    host.sent_ = FlowSend::Joining;
    next("13d-progress-joining");
    host.sent_ = FlowSend::Online;
    next();
    next("13e-progress-connect");
    in.device.status.flags = DEVICE_FLAG_WANTS_WIFI | DEVICE_FLAG_HOME_WIFI;
    in.device.status.network = deviceLinkNetworkTag(ssid);
    in.joined = true;
    next();
    WifiFlow blocked = flow;
    in.viewer = true;
    state.viewer = true;
    state.ostPhase = OstPhase::NotPaired;
    next("13f-progress-done");
    expect(flow.step() == FlowStep::Done, "the setup ends");
    if (shots) {
      focusOn("Ready");
      pagesRight();
      expect(did("connection 6 0"), "ready");
      focusOn("Live view");
      pagesRight();
      expect(did("viewer 0"), "live view");
      focusOn("Connect");
      pagesRight();
      expect(did("pair 0"), "connect OST");
    }
    in.viewer = false;
    blocked.update(in, now + 40000);
    progressPage(blocked, in, now, nullptr);
    in.joined = false;
    in.noAccessPoint = true;
    flow.home(ssid, "a password", now);
    next();
    in.messages++;
    for (int i = 0; i < 4; i++) { now += 9000; next(); }
    expect(flow.note() == FlowNote::NoAccessPoint, "too far from the access point");
    in.noAccessPoint = false;

    // Every way it can fail
    for (FlowTest result : {FlowTest::WrongPassword, FlowTest::NotFound, FlowTest::Failed}) {
      host.test_ = result;
      flow.setup(ssid, "a password", false, now);
      next();
      next(result == FlowTest::WrongPassword ? "13g-progress-password" : nullptr);
      expect(flow.step() == FlowStep::Failed, "a network that does not work");
    }
    if (shots) {
      focusOn("Try again");
      pagesRight();
      expect(did("connection 7 0"), "try again");
      focusOn("Other WiFi");
      pagesRight();
      expect(did("wifi 0"), "another network when this one fails");
      focusOn("Use directly");
      pagesRight();
      expect(did("setting 5 0"), "directly instead");
    }
    in.device.status.flags = DEVICE_FLAG_BLUETOOTH;
    in.device.status.features = DEVICE_FEATURES_REMOTE;  // takes it at once
    for (FlowSend result : {FlowSend::Unavailable, FlowSend::Refused, FlowSend::NotFound, FlowSend::NoConnection, FlowSend::OtherKey, FlowSend::Lost}) {
      host.sent_ = result;
      flow.setup(ssid, "a password", true, now);
      next();
      in.messages++;
      for (int i = 0; i < 6; i++) next();
      now += 80000;
      next();
      expect(flow.finished(), "every way of sending ends");
    }
    in.device.status.features = DEVICE_FEATURES_REMOTE | DEVICE_FEATURE_WIFI;
    in.running = true;
    flow.direct(now);
    next();
    in.running = false;
    // Refused without the key: it has to be switched off and on
    for (FlowKind kind : {FlowKind::Setup, FlowKind::Direct, FlowKind::Forget}) {
      in.device.status.flags = DEVICE_FLAG_WANTS_WIFI | DEVICE_FLAG_HOME_WIFI;
      in.device.status.result = CommandResult::NotPaired;
      if (kind == FlowKind::Setup) flow.setup(ssid, "a password", true, now);
      else if (kind == FlowKind::Direct) flow.direct(now);
      else flow.forget(now);
      next();
      in.messages++;
      next();
      next();
      in.device.status.ack = host.counter;
      next(kind == FlowKind::Setup ? "13h-progress-restart" : nullptr);
      next();
      expect(kind == FlowKind::Setup ? flow.step() == FlowStep::Restart : flow.finished(), "without the key");
      in.device.status.result = CommandResult::Ok;
    }
    // Confirmed, or not
    for (FlowKind kind : {FlowKind::Direct, FlowKind::Forget}) {
      in.device.status.flags = DEVICE_FLAG_WANTS_WIFI | DEVICE_FLAG_HOME_WIFI;
      in.device.status.network = 1;
      if (kind == FlowKind::Direct) flow.direct(now);
      else flow.forget(now);
      next();
      in.messages++;
      next();
      next();
      in.device.status.ack = host.counter;
      next();
      in.device.status.flags = 0;
      in.device.status.network = 0;
      next();
      expect(flow.step() == FlowStep::Done, "confirmed");
    }
    flow.reconnect(now);
    next();
    in.messages++;
    next();
    expect(flow.step() == FlowStep::Done, "reconnected");
    in.connected = false;
    for (int i = 0; i < 2; i++) {
      if (i) flow.pair(id, now);
      else flow.reconnect(now);
      next();
      now += 9000;
      next();
      now += 30000;
      next();
      expect(flow.error() == FlowError::NoAnswer, "no answer");
    }
    in.connected = true;
    flow.pair(id, now);
    next();
    in.messages++;
    next();
    expect(flow.step() == FlowStep::Done, "paired");
  }
  // Closed: back to the connections
  state.progress = ProgressView();
  pagesUpdate(state);
  expect(pagesCurrent() == Page::Wifi, "the result is closed");
}

static void later(uint32_t ms) {
  now_ms += ms;
  pagesUpdate(state);
}

static bool textFits(int index) {
  lv_obj_update_layout(lv_screen_active());
  lv_obj_t *box = lv_obj_get_child(lv_screen_active(), -1);
  lv_obj_t *label = lv_obj_get_child(box, index);
  return lv_obj_get_y2(label) <= lv_obj_get_height(box) && lv_obj_get_x2(label) <= lv_obj_get_width(box);
}

static void question(AppAsk ask, uint32_t number, const char *name, uint32_t code) {
  AppRequest &r = state.apps.request;
  r = {};
  r.number = number;
  r.ask = ask;
  r.code = code;
  r.seconds = 57;
  strcpy(r.name, name);
}

// Connecting OST, from the connections and back
static void letAppsIn() {
  const PagesState before = state;
  AppsView &a = state.apps;
  a = AppsView();
  a.supported = a.ready = a.listed = true;
  pagesOpen(Page::Addons);
  pagesUpdate(state);
  focusOn("Apps");
  pagesRight();
  expect(pagesCurrent() == Page::Apps, "the apps");
  page("70-apps-none");
  a.count = 3;
  a.apps[0] = {0x112233, "OST on laptop", true, true, DEVICE_NEVER};
  a.apps[1] = {0x445566, "OST in Chrome", false, false, 95};
  a.apps[2] = {0x778899, "123456789012345678901234", false, false, DEVICE_NEVER};
  page("71-apps");
  for (const char *row : {"Connect OST", "Use OST from here", "New access key"}) {
    focusOn(row);
    pagesRightHold();
    expect(pagesPopupOpen() && textFits(1), row);
    pagesRight();
    lv_timer_handler();
  }
  focusOn("Use OST from here");
  pagesRight();
  expect(did("pair 0"), "the link stays");
  focusOn("New access key");
  page("72-apps-end");
  pagesRight();
  expect(asked[0] == '\0' && textFits(1), "a new key asks first");
  page("73-new-key");
  pagesRight();
  expect(did("apps 4 0"), "a new key");
  focusOn("123456789012345678901234");
  pagesRight();
  expect(asked[0] == '\0' && textFits(1), "forgetting asks first");
  page("74-forget");
  pagesRight();
  expect(did("apps 3 7833753"), "the right app");
  // Another list by now: the question is still about the same app
  focusOn("OST in Chrome");
  pagesRight();
  a.apps[1] = a.apps[2];
  a.count = 2;
  pagesUpdate(state);
  pagesRight();
  expect(did("apps 3 4478310"), "the app that was asked about");

  focusOn("Connect OST");
  pagesRight();
  expect(did("apps 0 0") && pagesCurrent() == Page::AddApp, "open for an app");
  a.step = AppStep::Opening;
  page("75-add-opening");
  a.step = AppStep::Open;
  a.window = 105;
  page("76-add-open");
  // It asks: a press that came just before does not answer
  a.step = AppStep::Asked;
  strcpy(a.name, "OST on laptop");
  question(AppAsk::Pair, 9, "OST on laptop", 481205);
  pagesUpdate(state);
  expect(pagesPopupOpen() && textFits(3) && textFits(2), "the question");
  pagesRight();
  pagesLeft();
  pagesRightDouble();
  expect(asked[0] == '\0' && pagesPopupOpen(), "not at once");
  page("77-ask-pair");
  later(1000);
  state.running = true;
  pagesUpdate(state);
  pagesRight();
  expect(asked[0] == '\0' && pagesPopupOpen() && textFits(3), "not while it moves");
  page("77b-ask-pair-moving");
  pagesMiddle();
  expect(did("stop 0") && pagesPopupOpen(), "STOP works over the question");
  state.running = false;
  pagesUpdate(state);
  pagesRight();
  expect(did("apps 1 9") && !pagesPopupOpen() && pagesCurrent() == Page::AddApp, "allowed");
  pagesUpdate(state);
  // The OSSM did not take it: it asks again
  later(1100);
  expect(pagesPopupOpen(), "back when it did not arrive");
  a.refusal = AppEnd::NoAnswer;
  later(1100);
  expect(textFits(3), "why");
  pagesLeft();
  expect(did("apps 2 9") && !pagesPopupOpen(), "refused");
  a.request.answering = true;
  pagesUpdate(state);
  expect(!pagesPopupOpen(), "waits for the OSSM");
  a.refusal = AppEnd::None;
  // Another one while the first is still open: its own press
  a.request.answering = false;
  question(AppAsk::Pair, 10, "OST on laptop", 42);
  pagesUpdate(state);
  later(1100);
  question(AppAsk::Pair, 11, "Somebody else", 43);
  pagesUpdate(state);
  pagesRight();
  expect(asked[0] == '\0' && pagesPopupOpen(), "the next question waits again");
  a.request = {};
  pagesUpdate(state);
  expect(!pagesPopupOpen() && pagesCurrent() == Page::AddApp, "it is gone");

  a.step = AppStep::Done;
  page("78-add-done");
  focusOn("Ready");
  pagesRight();
  expect(pagesCurrent() == Page::Apps, "back to the list");
  a.step = AppStep::Ended;
  pagesOpen(Page::AddApp);
  for (AppEnd end : {AppEnd::Refused, AppEnd::Expired, AppEnd::GaveUp, AppEnd::NoApp, AppEnd::Moving, AppEnd::NoKey, AppEnd::NoAnswer}) {
    a.step = AppStep::Open;
    pagesUpdate(state);
    a.step = AppStep::Ended;
    a.end = end;
    char name[32];
    snprintf(name, sizeof name, "79-add-ended-%d", (int)end);
    page(name);
    if (end == AppEnd::NoKey) {
      focusOn("Set up");
      pagesRight();
      expect(did("wifi 0"), "the key comes with the WiFi");
    } else {
      expect(!strcmp(pagesFocusedLabel(), "Try again"), "the first choice");
      pagesRight();
      expect(did("apps 0 0"), "again");
    }
  }
  a.step = AppStep::Idle;
  a.end = AppEnd::None;
  a.ready = false;
  page("80-add-no-wifi");
  focusOn("Use WiFi");
  pagesRight();
  expect(did("setting 5 1"), "the home WiFi, never directly");
  state.wifiConfigured = false;
  pagesUpdate(state);
  focusOn("Add WiFi");
  pagesRight();
  expect(did("wifi 0"), "add WiFi first");
  state.wifiConfigured = true;
  a.ready = true;
  pagesLeft();
  pagesLeft();
  expect(pagesCurrent() == Page::Addons, "back to the add-ons");

  // Control, asked while the main screen is shown and the machine runs
  pagesOpen(Page::Control);
  state.running = true;
  question(AppAsk::Control, 20, "OST on laptop", 0);
  pagesUpdate(state);
  expect(pagesPopupOpen() && textFits(2) && textFits(3), "control");
  later(1100);
  page("81-ask-control");
  pagesRight();
  expect(did("apps 1 20") && pagesCurrent() == Page::Control, "allowed, and back where it was");
  a.request.answering = true;
  pagesUpdate(state);
  a.request = {};
  state.running = false;
  pagesUpdate(state);
  // Put off with Home: not by itself again, but it can still be answered
  question(AppAsk::Control, 21, "OST on laptop", 0);
  pagesUpdate(state);
  pagesMiddle();
  pagesUpdate(state);
  expect(asked[0] == '\0' && !pagesPopupOpen() && pagesCurrent() == Page::Control, "put off");
  pagesOpen(Page::Addons);
  focusOn("Apps");
  pagesRight();
  focusOn("Answer");
  pagesRight();
  later(1100);
  pagesLeft();
  expect(did("apps 2 21") && pagesCurrent() == Page::Apps, "answered later");
  a.request = {};
  // Not over a question that is open
  focusOn("New access key");
  pagesRight();
  question(AppAsk::Control, 22, "OST on laptop", 0);
  later(1100);
  pagesRight();
  expect(did("apps 4 0"), "the first question first");
  pagesUpdate(state);
  expect(pagesPopupOpen(), "then the next");
  a.request = {};
  pagesUpdate(state);
  state = before;
  pagesOpen(Page::Menu);
  pagesOpen(Page::Wifi);
  pagesUpdate(state);
}

// From the menu, and back there
static void connections() {
  const OstPhase ost = state.ostPhase;
  state.ossmName = state.ossmFull = state.usualName = "OSSM 42AB";
  state.canName = true;
  state.ossmAddress = "192.168.1.42";
  state.ownAddress = "192.168.1.43";
  state.channel = 6;
  state.connected = state.wifiInUse = state.homeWifi = state.viewer = true;
  state.wifiStatus = "OSSM 42AB: on the home WiFi.";
  pagesUpdate(state);
  focusOn("Connections");
  pagesRight();
  expect(pagesCurrent() == Page::Wifi, "connections");
  page("08-connected");
  // Connected: two choices, the rest under More
  focusOn("Change WiFi");
  pagesRight();
  expect(did("wifi 0"), "another WiFi");
  pagesTurn(1);
  expect(!strcmp(pagesFocusedLabel(), "More"), "right after it");
  pagesTurn(1);
  expect(!strcmp(pagesFocusedLabel(), "More"), "and that is all");
  // Not connected: that first
  state.connected = false;
  pagesTurn(-99);
  pagesUpdate(state);
  focusOn("Reconnect");
  pagesTurn(-1);
  expect(!strcmp(pagesFocusedLabel(), "Reconnect"), "at the top");
  page("08e-connections-offline");
  pagesRight();
  expect(did("connection 0 0"), "reconnect");
  state.connected = true;
  pagesUpdate(state);
  focusOn("More");
  pagesRight();
  expect(pagesCurrent() == Page::MoreWifi, "more");
  page("08d-more");
  focusOn("Reconnect");
  pagesRight();
  expect(did("connection 0 0"), "reconnect by hand");
  focusOn("Work without WiFi");
  pagesRight();
  expect(did("setting 5 0"), "directly");
  focusOn("Erase WiFi");
  page("08b-connections-end");
  pagesRight();
  expect(asked[0] == '\0' && pagesPopupOpen(), "erasing asks first");
  page("08c-erase");
  pagesRight();
  expect(did("connection 4 0"), "erased");
  focusOn("Forget OSSM");
  pagesRight();
  expect(asked[0] == '\0' && pagesPopupOpen(), "forgetting asks first");
  pagesLeft();
  expect(asked[0] == '\0' && !pagesPopupOpen(), "and can be cancelled");
  // Every row explains itself
  for (const char *row : {"Reconnect", "Work without WiFi", "Connection status", "Choose OSSM",
                          "WiFi with Improv", "Forget OSSM", "Erase WiFi"}) {
    focusOn(row);
    pagesRightHold();
    lv_obj_update_layout(lv_screen_active());
    lv_obj_t *box = lv_obj_get_child(lv_screen_active(), -1);
    expect(pagesPopupOpen() && lv_obj_get_y2(lv_obj_get_child(box, 1)) <= lv_obj_get_height(box), row);
    pagesRight();
    lv_timer_handler();
  }
  // Moving: only what does not touch the connection
  state.running = true;
  pagesUpdate(state);
  for (const char *row : {"Work without WiFi", "Choose OSSM", "Forget OSSM", "Erase WiFi", "WiFi with Improv"}) {
    focusOn(row);
    pagesRight();
    expect(asked[0] == '\0' && !pagesPopupOpen() && pagesCurrent() == Page::MoreWifi, "not while it moves");
  }
  focusOn("Reconnect");
  pagesRight();
  expect(did("connection 0 0"), "reconnect also while it moves");
  pagesMiddle();
  expect(did("stop 0") && pagesCurrent() == Page::MoreWifi, "STOP on every screen");
  state.running = false;

  focusOn("Connection status");
  pagesRight();
  page("14-status");
  pagesTurn(99);
  expect(!strcmp(pagesFocusedLabel(), "Last error"), "nothing to try again");
  state.lastError = "Wrong password";
  pagesUpdate(state);
  focusOn("Try again");
  page("14b-status-error");
  pagesRight();
  expect(did("connection 7 0"), "try the last one again");
  state.lastError = "";
  pagesLeft();

  focusOn("Choose OSSM");
  pagesRight();
  state.searching = true;
  state.ossms = "OSSM 42AB";
  state.ossm = 0;
  page("14c-pair-searching");
  state.searching = false;
  state.ossms = "OSSM 42AB\nOSSM 90F1";
  page("14d-pair");
  focusOn("OSSM 90F1");
  pagesRight();
  expect(did("connection 2 1"), "another OSSM");
  focusOn("Search again");
  pagesRight();
  expect(did("connection 1 0"), "search again");
  state.ossms = "";
  state.ossm = -1;
  pagesUpdate(state);
  pagesRight();
  expect(did("connection 1 0"), "nothing found: search again");
  pagesLeft();
  expect(pagesCurrent() == Page::MoreWifi, "back to More");
  pagesLeft();
  expect(pagesCurrent() == Page::Wifi, "back to the connections");
  // Older firmware on the OSSM: its key comes by a link
  focusOn("More");
  pagesRight();
  pagesUpdate(state);
  focusOn("Connect with a link");
  pagesRight();
  expect(did("pair 0"), "the link");
  pagesLeft();
  pagesUpdate(state);

  letAppsIn();
  progress();
  state.homeWifi = state.viewer = state.wifiInUse = false;
  state.wifiBars = 0;
  state.wifiStatus = "OSSM 42AB: connected directly.";
  page("03-direct");
  focusOn("Change WiFi");
  pagesRight();
  expect(did("wifi 0"), "another WiFi without using it now");
  focusOn("Use home WiFi");
  pagesRight();
  expect(did("setting 5 1"), "back to the home WiFi");
  state.homeWifi = state.wifiFailed = true;
  state.wifiStatus = "Switch the OSSM off and on, try again.";
  page("09-restart");
  focusOn("Try again");
  pagesRight();
  expect(did("setting 5 1"), "older OSSM: try again");
  state.wifiFailed = false;
  state.wifiStatus = "OSSM 42AB: direct, WiFi too weak here.";
  page("05-no-access-point");
  state.wifiConfigured = state.homeWifi = false;
  state.wifiName = "";
  state.wifiStatus = "OSSM 42AB: connected directly.";
  page("02-not-configured");
  focusOn("Add WiFi");
  pagesRight();
  expect(did("wifi 0"), "WiFi setup");
  pagesConfirm("Add your WiFi first?", "This needs your home WiFi. Setting it up takes about a minute, with your phone.", "Add WiFi", []() { ask("wifi"); });
  page("02b-wifi-first");
  pagesRight();
  expect(did("wifi 0"), "and from what needs it");
  pagesLeft();
  expect(pagesCurrent() == Page::Menu, "back to the menu");
  focusOn("Settings");
  pagesRight();
  focusOn("Connections");
  pagesRight();
  pagesLeft();
  expect(pagesCurrent() == Page::Settings && !strcmp(pagesFocusedLabel(), "Connections"), "from Settings, and back there");
  pagesLeft();
  state.wifiConfigured = state.homeWifi = state.viewer = state.wifiInUse = true;
  state.wifiBars = 4;
  state.wifiName = "MyNetwork";
  state.ostPhase = ost;
  pagesUpdate(state);
}

static void ossmRs() {
  lv_obj_t *oldHome = ui_Home;
  pagesUse(true);
  expect(pagesUsed() && ui_Home != oldHome && lv_screen_active() == ui_Home, "the own Control screen");
  state.connected = true;
  state.battery = 73;
  state.patterns = T_PATTERN_OPTIONS;
  state.pattern = 7;
  state.version = "2.7.9";
  state.canSound = true;  // CoreS3
  state.sound = 2;
  state.chargeMa = 500;
  state.wifiConfigured = state.homeWifi = state.viewer = true;
  state.wifiName = "MyNetwork";
  state.wifiStatus = "OSSM:\n192.168.1.42";
  lv_slider_set_range(ui_homespeedslider, 0, 600);
  state.wifiInUse = true;
  state.wifiBars = 4;
  home(0, 0, 0, 0, "Knot", "01a-home-start");
  state.running = true;
  home(240, 150, 90, 20, "Knot", "01-home");
  pagesMiddle();
  expect(did("stop 0"), "middle key stops while running");
  state.running = false;
  state.linked = true;
  state.charging = true;
  home(600, 180, 180, -60, "Stop'n'Go", "01b-home-charging");
  state.linked = state.charging = false;
  home(240, 150, 90, 0, "Simple Stroke", "01e-home-not-used");
  // Verify the actual rendered fonts, including the widest in/out speed ratios.
  char patterns[] = T_PATTERN_OPTIONS "\nTorque";
  lv_obj_t *card = lv_obj_get_parent(ui_homesensationslider);
  for (char *pattern = strtok(patterns, "\n"); pattern; pattern = strtok(nullptr, "\n")) {
    for (int v = -100; v <= 100; ++v) {
      pagesShowSensation(pattern, v);
      lv_obj_update_layout(card);
      for (int i = 0; i < 2; ++i) {
        lv_obj_t *label = lv_obj_get_child(card, i);
        lv_point_t size;
        lv_text_get_size(&size, lv_label_get_text(label), lv_obj_get_style_text_font(label, LV_PART_MAIN),
                         0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        expect(size.x <= lv_obj_get_width(label) && lv_obj_get_y2(label) < lv_obj_get_y(ui_homesensationslider) - 5, pattern);
      }
    }
  }
  home(240, 150, 90, -100, "Teasing Pounding", "01f-home-teasing");
  home(240, 150, 90, 100, "Half'n'Half", "01j-home-half");
  state.battery = 9;
  state.connected = false;
  home(0, 0, 0, 0, "Knot", "01b-home-no-ossm");
  pagesMiddle();
  expect(pagesCurrent() == Page::Wifi && !asked[0], "offline key opens connection options without starting");
  pagesOpen(Page::Control);
  state.reconnecting = true;
  page("01h-home-reconnecting");
  state.reconnecting = false;
  state.battery = 73;
  pagesMiddleDown();
  state.connected = true;
  pagesUpdate(state);
  pagesMiddleUp();
  expect(!asked[0], "a connection during a press never starts the motor");
  pagesUpdate(state);
  pagesMiddle();
  expect(did("start 0"), "middle key starts on Control");
  // STOP again just after a STOP: only stops
  state.stopped = state.canPullOut = true;
  state.offerPullOut = true;
  home(240, 150, 90, 0, "Knot", "01g-home-pull-out");
  state.offerPullOut = false;
  state.awaitingPullOut = true;
  page("01ga-pull-out-wait");
  state.awaitingPullOut = false;
  pagesUpdate(state);
  pagesMiddle();
  expect(did("stop 0"), "second STOP");
  pagesOpen(Page::Menu);
  focusOn("Pull out");
  pagesRight();
  expect(pagesPopupOpen() && !asked[0], "retraction needs confirmation");
  page("01i-confirm-pull-out");
  pagesRight();
  expect(did("again 0"), "explicit retraction");
  state.canPullOut = false;
  home(240, 150, 90, 0, "Knot", "01h-home-stopped");
  pagesMiddle();
  expect(did("stop 0"), "second STOP never starts");
  state.stopped = false;
  pagesUpdate(state);
  pagesLeftHold();
  expect(asked[0] == '\0', "no pull out without the add-on");
  state.eject = true;
  pagesUpdate(state);
  pagesLeftHold();
  expect(did("pullout 0"), "hold left: pull out");
  state.eject = false;

  // Patterns: the current one focused; OK chooses and goes back
  pagesRight();
  expect(pagesCurrent() == Page::Patterns && strcmp(pagesFocusedLabel(), "Knot") == 0, "patterns: current focused");
  page("01c-patterns");
  int middleY = scrollIndicatorY();
  expect(middleY > 28, "patterns scrollbar starts partway down the list");
  pagesTurn(-5);
  expect(scrollIndicatorY() >= 0 && scrollIndicatorY() < middleY, "scrollbar follows the knob");
  now_ms += 900;
  pagesUpdate(state);
  expect(!pagesPopupOpen(), "no preview while browsing");
  now_ms += 350;
  pagesUpdate(state);
  expect(pagesPopupOpen() && !asked[0], "dwell previews without sending");
  now_ms += 1850;
  page("01i-pattern-preview");
  auto checkPreview = [](const char *name) {
    expect(pagesPopupOpen() && !strcmp(pagesFocusedLabel(), name) && !asked[0], name);
  };
  swipe(260, 100, 100, -200);
  checkPreview("Hammerjack");
  swipe(60, 100, 100, 200);
  checkPreview("Half'n'Half");
  pagesTurn(1);
  checkPreview("Hammerjack");
  pagesTurn(-3);
  checkPreview("Simple Stroke");
  pagesTurn(-1);
  checkPreview("Heartbeat");
  page("01k-preview-last");
  pagesTurn(1);
  checkPreview("Simple Stroke");
  pagesLeft();
  expect(!pagesPopupOpen() && !strcmp(pagesFocusedLabel(), "Simple Stroke"), "back keeps last preview focused");
  lv_obj_update_layout(lv_screen_active());
  now_ms += 30; lv_timer_handler();
  finger = {100, 48};
  touching = true;
  for (int i = 0; i < 68; ++i) {
    now_ms += 20;
    lv_indev_read(touch);
    pagesUpdate(state);
  }
  touching = false;
  lv_indev_read(touch);
  pagesUpdate(state);
  expect(pagesPopupOpen() && !asked[0], "touch preview does not select on release");
  pagesLeft();
  expect(!pagesPopupOpen() && pagesCurrent() == Page::Patterns && !asked[0], "back cancels preview");
  pagesRightHold();
  expect(pagesPopupOpen(), "right knob hold previews");
  pagesTurn(1);
  pagesRight();
  expect(did("pattern 1") && pagesCurrent() == Page::Control, "choose browsed pattern");

  // Experimental ones say so; the name and index stay the OSSM's
  pagesOpen(Page::Patterns);
  pagesTurn(10);
  expect(!strcmp(pagesFocusedLabel(), "Black Hole"), "experimental: plain name");
  page("01l-patterns-experimental");
  pagesRight();
  expect(did("pattern 17") && pagesCurrent() == Page::Control, "choose an experimental pattern");
  state.pattern = 17;
  pagesUpdate(state);
  for (const char *name : {"Random", "Black Hole", "Pinball"}) {
    char file[32];
    snprintf(file, sizeof(file), "01m-home-%c", name[0] | 32);
    home(240, 150, 90, 0, name, file);
  }
  pagesOpen(Page::Patterns);
  page("01n-experimental-chosen");
  pagesRightHold();
  page("01o-experimental-preview");
  pagesLeft();
  pagesLeft();
  home(240, 150, 90, 0, "Knot", "01p-home-known-again");

  // The machine may reorder patterns and include ones without a recording.
  state.patterns = "Push\nCustom\nKnot";
  state.pattern = 0;
  pagesUpdate(state);
  pagesOpen(Page::Patterns);
  pagesRightHold();
  lv_obj_update_layout(lv_screen_active());
  swipe(260, 100, 100, -200);
  checkPreview("Knot");
  pagesRight();
  expect(did("pattern 2") && pagesCurrent() == Page::Control, "select original machine index after swipe");
  state.patterns = T_PATTERN_OPTIONS;
  state.pattern = 7;
  pagesUpdate(state);

  // Menu
  state.torque.phase = TorquePhase::Ready;
  state.torque.known = state.torque.on = true;
  state.torque.force = 60;
  state.torque.profile = 1;
  strcpy(state.torque.version, "2.5.0-test.4");
  strcpy(state.torque.board, "ossm-alt");
  state.torque.updatable = true;
  state.ostPhase = OstPhase::Connected;
  static const char SNAPSHOT[] = R"({"hold":null,"stopState":"","startupHoming":false,"depthPreview":null,
    "machine":{"inControl":true,"homing":"homed","motor":"moving","engine":"playing"},"toys":{"route":"ossm","ready":false},
    "current":{"name":"Deep pulse","remaining":32,"total":60},"queue":[{"id":1},{"id":2},{"id":3}],"queueSeconds":130,
    "obs":{"connected":true,"canSwitch":true,"scene":"Close-up","scenes":["Start soon","Wide","Close-up","Be right back"]},
    "voteReady":{"question":"Next?","seconds":60},"vote":null,"wheel":{"colors":["#fff"],"results":[]},"device":{"role":"control"}})";
  expect(ostParse(SNAPSHOT, &state.ost), "snapshot");
  pagesUpdate(state);
  pagesLeft();
  expect(pagesCurrent() == Page::Menu, "left opens the menu");
  page("00b-menu");
  focusOn("Viewer");
  pagesRight();
  expect(did("viewer 0"), "confirmed WiFi session opens viewer");
  state.viewer = false;
  pagesUpdate(state);
  pagesTurn(-99);
  pagesTurn(4);
  expect(!strcmp(pagesFocusedLabel(), "Settings"), "no viewer tile without a session");
  pagesOpen(Page::MoreWifi);
  focusOn("WiFi with Improv");
  pagesRight();
  expect(did("improv 0"), "Improv starts from WiFi");
  state.running = true;
  pagesUpdate(state);
  pagesRight();
  expect(!asked[0], "no Improv while moving");
  state.running = false;
  state.viewer = true;
  pagesUpdate(state);
  pagesOpen(Page::Quick);
  pagesRightHold();
  focusOn("Viewer");
  pagesRight();
  state.viewer = false;
  pagesUpdate(state);
  pagesRight();
  expect(!strcmp(pagesFocusedLabel(), "Offline") && !asked[0], "offline shortcut cannot show QR");
  state.viewer = true;
  pagesUpdate(state);
  expect(!strcmp(pagesFocusedLabel(), "Viewer"), "viewer shortcut restored");
  state.quick = QuickLayout{};
  pagesOpen(Page::Menu);
  pagesMiddle();
  expect(pagesCurrent() == Page::Control && asked[0] == '\0', "Home while nothing runs");
  pagesLeft();

  // The top bar: network, OSSM, OST, force, battery
  pagesOpen(Page::Control);
  page("55-bar-all");
  state.wifiBars = 2;
  state.torque.force = 100;
  state.torque.phase = TorquePhase::Busy;
  page("55b-bar-weak-app");
  pagesOpen(Page::Shortcut);
  page("55c-bar-list");
  pagesOpen(Page::Control);
  state.torque.phase = TorquePhase::Ready;
  state.torque.motorOff = true;
  state.ostPhase = OstPhase::Off;
  page("55d-bar-motor-off");
  strcpy(state.torque.fault, "tracking");
  state.ostPhase = OstPhase::Connected;
  page("55e-bar-error");
  state.torque.fault[0] = '\0';
  state.torque.motorOff = false;
  state.homeWifi = state.wifiInUse = false;
  state.wifiBars = 0;
  state.ostPhase = OstPhase::NoWifi;
  page("55f-bar-direct");
  state.homeWifi = true;
  state.connected = false;
  page("55g-bar-nothing");
  state.streaming = false;
  page("55h-bar-ost-off");
  state.battery = 0;
  state.noBattery = true;
  page("56-no-battery");
  overlayShowMessage("No remote PCB found", "This firmware is meant for an M5 on the OSSM M5 Remote PCB, with its knobs, "
                                            "START/STOP key and battery. Switch the M5 off before you connect it.");
  shot(display, lv_screen_active(), "57-no-pcb");
  overlayHide();
  state.battery = 73;
  state.noBattery = false;
  page("56b-battery-back");
  state.streaming = state.connected = state.wifiInUse = true;
  state.wifiBars = 4;
  state.torque.force = 60;
  state.ostPhase = OstPhase::Connected;
  pagesOpen(Page::Menu);

  // Torque
  focusOn("Torque");
  pagesRight();
  page("20-torque");
  pagesRight();
  expect(did("torque 0"), "Torque off");
  focusOn("Force");
  pagesRight();
  expect(pagesPopupOpen(), "Force popup");
  pagesTurn(-15);
  expect(asked[0] == '\0', "Force is sent when confirmed");
  page("21-torque-force");
  pagesRight();
  expect(did("force 45") && !pagesPopupOpen(), "Force sent");
  pagesRight();
  pagesTurn(-99);
  pagesRight();
  expect(did("force 1"), "Force not below 1%");
  pagesRight();
  pagesTurn(5);
  pagesLeft();
  expect(asked[0] == '\0' && pagesCurrent() == Page::Torque, "Cancel keeps Force");
  focusOn("Response");
  pagesRight();
  expect(did("profile 2"), "next profile");
  TorqueView ready = state.torque;
  state.torque.phase = TorquePhase::Busy;
  page("20b-torque-busy");
  pagesRight();
  expect(asked[0] == '\0', "no changes while another app controls");
  state.torque = TorqueView();
  page("20c-torque-connect");
  pagesRight();
  expect(did("pair 0"), "Torque: connect");
  state.torque = ready;
  pagesLeft();

  // Streaming
  focusOn("Streaming");
  pagesRight();
  state.running = true;
  page("22-streaming");
  pagesRight();
  expect(did("ost pause"), "first row pauses");
  pagesMiddle();
  expect(did("stop 0"), "STOP from the streaming screen");
  focusOn("Skip");
  pagesRight();
  expect(did("ost skip"), "skip");
  focusOn("Scene");
  pagesRight();
  expect(strcmp(pagesFocusedLabel(), "Close-up") == 0, "current scene focused");
  page("24-scenes");
  pagesTurn(1);
  pagesRight();
  expect(did("ost obs-scene Be right back") && pagesCurrent() == Page::Streaming, "scene chosen");
  focusOn("Comfort limits");
  pagesRight();
  state.ost.limits[OST_MAX_SPEED] = 50;
  state.ost.limits[OST_MAX_DEPTH] = 70;
  state.ost.limits[OST_MAX_STROKE] = 60;
  state.ost.limits[OST_MIN_DEPTH] = 10;
  page("38b-limits-not-allowed");
  pagesLeftKnob(5);
  pagesRight();
  now_ms += 300;
  pagesUpdate(state);
  expect(asked[0] == '\0' && !pagesPopupOpen(), "no limits unless OST allows it");
  state.ost.mayLimit = true;
  state.boosting = true;
  page("38d-limits-boost");
  state.boosting = false;
  page("38-limits");
  pagesLeftKnob(-3);
  pagesLeftKnob(-2);
  pagesUpdate(state);
  expect(asked[0] == '\0', "a limit waits for the end of the turn");
  now_ms += 300;
  pagesUpdate(state);
  expect(did("limit 0 45"), "speed limit with the left knob");
  pagesUpdate(state);
  expect(asked[0] == '\0', "sent once");
  state.ost.limits[OST_MAX_SPEED] = 45;
  focusOn("Stroke length");
  pagesLeftKnob(-4);
  now_ms += 300;
  pagesUpdate(state);
  expect(did("limit 2 56"), "stroke limit");
  focusOn("Maximum depth");
  pagesLeftKnob(5);
  now_ms += 300;
  pagesUpdate(state);
  expect(did("limit 1 75"), "maximum depth, right is more");
  page("38-limits");
  pagesLeftKnob(-99);
  now_ms += 300;
  pagesUpdate(state);
  expect(did("limit 1 11"), "maximum depth stays above the minimum");
  now_ms += 2600;
  pagesUpdate(state);
  focusOn("Minimum depth");
  pagesLeftKnob(3);
  now_ms += 300;
  pagesUpdate(state);
  expect(did("limit 3 13"), "minimum depth has a knob too");
  now_ms += 2600;
  pagesUpdate(state);
  pagesRight();
  pagesLeftKnob(2);
  pagesTurn(99);
  page("38c-limit-number");
  pagesRight();
  now_ms += 300;
  pagesUpdate(state);
  expect(did("limit 3 69"), "minimum depth stays below the maximum");
  pagesMiddle();
  expect(did("stop 0"), "STOP on the limits");
  // The force, with the left knob held: on this screen too
  TorqueView torqueBefore = state.torque;
  state.torque.phase = TorquePhase::Ready;
  state.torque.known = state.torque.on = true;
  state.torque.message[0] = '\0';
  state.torque.force = 50;
  pagesUpdate(state);
  state.forceHeld = true;
  page("52b-force-let-go");
  now_ms += 5000;
  page("52c-force-held");
  expect(asked[0] == '\0', "holding shows the force and changes nothing");
  state.forceHeld = false;
  page("52d-force-gone");
  expect(pagesForceKnob(2), "force knob");
  pagesForceKnob(-1);
  pagesUpdate(state);
  expect(asked[0] == '\0', "the force waits for the end of the turn");
  page("52-force");
  now_ms += 300;
  pagesUpdate(state);
  expect(did("force 51"), "force sent once");
  state.torque.force = 51;
  pagesUpdate(state);
  pagesForceKnob(-99);
  now_ms += 300;
  pagesUpdate(state);
  expect(did("force 1"), "force not below 1%");
  pagesForceKnob(99);
  now_ms += 300;
  pagesUpdate(state);
  expect(did("force 100"), "force not above 100%");
  state.torque.phase = TorquePhase::Busy;
  pagesUpdate(state);
  pagesForceKnob(-1);
  now_ms += 300;
  pagesUpdate(state);
  expect(asked[0] == '\0', "no force while another app controls the OSSM");
  now_ms += 1600;
  state.torque = torqueBefore;
  pagesUpdate(state);
  pagesOpen(Page::Limits);
  pagesLeft();
  expect(pagesCurrent() == Page::Streaming, "Back to Streaming");
  focusOn("Clear the queue");
  page("22c-streaming-end");
  pagesRight();
  expect(asked[0] == '\0' && pagesPopupOpen(), "clearing asks first");
  pagesRight();
  expect(did("ost clear-queue"), "queue cleared");
  state.running = false;
  state.ost.held = true;
  strcpy(state.ost.hold, "Stopped by the performer");
  state.ost.motorOff = true;
  state.ost.current[0] = '\0';
  page("22b-streaming-stopped");
  focusOn("Start");
  pagesRight();
  expect(asked[0] == '\0', "Start asks first");
  page("23-streaming-start");
  pagesRight();
  expect(did("ost start"), "Start after confirming");
  state.ost.motorOff = false;
  pagesUpdate(state);
  focusOn("Resume");
  pagesRight();
  pagesLeft();
  expect(asked[0] == '\0' && pagesCurrent() == Page::Streaming, "Cancel does not resume");
  state.ost.inControl = false;
  pagesUpdate(state);
  pagesRight();
  expect(!pagesPopupOpen(), "no Start when OST cannot");
  state.ostPhase = OstPhase::NotPaired;
  page("22d-streaming-connect");
  pagesRight();
  expect(did("pair 0"), "Streaming: connect");
  pagesLeft();

  // Connections and settings
  connections();
  focusOn("Settings");
  pagesRight();
  page("26-settings");
  focusOn("Sounds");
  pagesRight();
  expect(pagesCurrent() == Page::Sound && !strcmp(pagesFocusedLabel(), "Tap"), "sounds: current focused");
  page("35-touch-sound");
  pagesTurn(1);
  pagesRight();
  expect(did("setting 6 3") && pagesCurrent() == Page::Sound, "another sound, and stay to compare");
  focusOn("Volume");
  pagesRight();
  expect(did("setting 8 1"), "volume");
  focusOn("Battery full");
  pagesRight();
  expect(did("setting 14 0"), "no sound when full");
  state.full = true;
  page("51-battery-full");
  state.full = false;
  pagesLeft();
  focusOn("Start-up sound");
  pagesRight();
  expect(did("setting 13 0"), "no start-up sound");
  page("26c-settings-start-up");
  focusOn("Hold right knob: speed");
  pagesRight();
  expect(did("setting 11 3"), "3x");
  focusOn("Swipe down");
  pagesRight();
  page("41-swipe");
  pagesTurn(-9);
  pagesRight();
  expect(did("setting 10 0") && pagesCurrent() == Page::Settings, "swipe off chosen");
  focusOn("Right knob opens");
  pagesRight();
  page("36-shortcut");
  focusOn("Streaming");
  pagesRight();
  expect(did("setting 9 4") && pagesCurrent() == Page::Settings, "right knob opens Streaming");
  state.shortcut = 4;
  pagesUpdate(state);
  pagesRightDouble();
  expect(pagesCurrent() == Page::Control, "twice: back to Control");
  page("37-home-shortcut");
  pagesRight();
  expect(pagesCurrent() == Page::Streaming, "the shortcut");
  pagesLeft();
  expect(pagesCurrent() == Page::Control, "Back returns to Control");
  state.streaming = false;
  pagesUpdate(state);
  pagesRight();
  expect(pagesCurrent() == Page::Patterns, "Patterns while streaming is off");
  pagesLeft();
  state.streaming = true;
  state.shortcut = 0;
  pagesUpdate(state);
  pagesLeft();
  expect(pagesCurrent() == Page::Menu, "the menu");
  focusOn("Settings");
  pagesRight();
  pagesTurn(2);
  expect(!strcmp(pagesFocusedLabel(), "Right knob opens"), "no Vibrate without a motor");
  state.canSound = false;
  state.canVibrate = true;
  pagesUpdate(state);
  pagesTurn(-9);
  pagesTurn(2);
  expect(!strcmp(pagesFocusedLabel(), "Vibrate"), "Vibrate with a motor, no sound without a speaker");
  pagesRight();
  expect(did("setting 0 0"), "vibrate off");
  state.canSound = true;
  state.canVibrate = false;
  pagesUpdate(state);
  // Holding a row explains it, and changes nothing
  for (const char *row : {"Hold right knob: speed", "Swipe down", "Brightness", "Sounds", "Right knob opens", "Touch screen", "Dark mode", "Charge current", "Add-ons",
                          "Updates"}) {
    focusOn(row);
    pagesRightHold();
    lv_obj_update_layout(lv_screen_active());
    lv_obj_t *box = lv_obj_get_child(lv_screen_active(), -1);
    expect(pagesPopupOpen() && lv_obj_get_y2(lv_obj_get_child(box, 1)) <= lv_obj_get_height(box), row);
    if (!strcmp(row, "Charge current")) page("33-settings-help");
    pagesRight();
    lv_timer_handler();
    expect(!pagesPopupOpen() && asked[0] == '\0' && pagesCurrent() == Page::Settings, "help closes, nothing changed");
  }
  // Streaming off: no tile, and the menu is still at Settings
  focusOn("Add-ons");
  pagesRight();
  expect(pagesCurrent() == Page::Addons, "the add-ons");
  for (const char *row : {"EJECT", "OSSM Streaming Tools", "Connect OST"}) {
    focusOn(row);
    pagesRightHold();
    expect(pagesPopupOpen() && textFits(1), row);
    pagesRight();
    lv_timer_handler();
  }
  focusOn("EJECT");
  pagesRight();
  page("82d-eject-enable");
  expect(pagesPopupOpen() && !asked[0] && textFits(1), "EJECT asks first");
  pagesLeft();
  expect(!asked[0] && !pagesPopupOpen(), "cancel keeps EJECT off");
  pagesRight();
  pagesRight();
  expect(did("setting 3 1"), "enable EJECT");
  state.eject = true;
  pagesUpdate(state);
  pagesRight();
  page("82e-eject-disable");
  expect(pagesPopupOpen() && !asked[0] && textFits(1), "disable EJECT asks first");
  pagesRight();
  expect(did("setting 3 0"), "disable EJECT");
  state.eject = false;
  pagesUpdate(state);
  focusOn("OSSM Streaming Tools");
  page("82-addons");
  state.running = true;
  pagesUpdate(state);
  focusOn("OSSM Streaming Tools");
  page("82c-addons-running");
  pagesRight();
  expect(asked[0] == '\0', "streaming stays on while it runs");
  state.running = false;
  pagesUpdate(state);
  pagesRight();
  page("82f-ost-disable");
  expect(pagesPopupOpen() && !asked[0] && textFits(1), "OST asks before disconnect");
  state.running = true;
  pagesUpdate(state);
  pagesRight();
  expect(!asked[0], "running blocks pending disconnect");
  state.running = false;
  pagesUpdate(state);
  pagesRight();
  pagesRight();
  expect(did("setting 7 0"), "streaming off");
  state.streaming = false;
  page("82b-addons-off");
  pagesTurn(9);
  expect(!strcmp(pagesFocusedLabel(), "OSSM Streaming Tools"), "nothing of OST while it is off");
  state.apps.count = 1;
  pagesUpdate(state);
  focusOn("Connected apps");
  pagesRight();
  expect(pagesCurrent() == Page::Apps, "what has access can still be forgotten");
  pagesLeft();
  state.apps.count = 0;
  pagesUpdate(state);
  pagesLeft();
  expect(pagesCurrent() == Page::Settings, "back to Settings");
  pagesLeft();
  expect(!strcmp(pagesFocusedLabel(), "Settings"), "menu at Settings, streaming off");
  page("34-menu-no-streaming");
  pagesTurn(-9);
  for (int i = 0; i < 5; i++, pagesTurn(1)) expect(strcmp(pagesFocusedLabel(), "Streaming"), "no Streaming tile");
  pagesRight();
  focusOn("Add-ons");
  pagesRight();
  focusOn("OSSM Streaming Tools");
  pagesRight();
  page("82g-ost-enable");
  expect(pagesPopupOpen() && !asked[0] && textFits(1), "unreleased OST asks first");
  pagesLeft();
  expect(!asked[0], "cancel keeps OST off");
  pagesRight();
  pagesRight();
  expect(did("setting 7 1"), "streaming on");
  state.streaming = true;
  pagesUpdate(state);
  pagesLeft();
  pagesLeft();
  expect(!strcmp(pagesFocusedLabel(), "Settings"), "menu at Settings, streaming on");
  pagesRight();
  focusOn("Charge current");
  pagesRight();
  page("27-charge");
  pagesTurn(2);
  pagesRight();
  expect(asked[0] == '\0' && pagesPopupOpen(), "a higher current asks first");
  page("27b-charge-confirm");
  pagesRight();
  expect(did("setting 4 1000") && pagesCurrent() == Page::Settings, "charge current set");
  focusOn("Touch screen");
  pagesRight();
  page("43-touch-off");
  expect(asked[0] == '\0' && pagesPopupOpen(), "turning touch off asks first");
  pagesLeft();
  expect(asked[0] == '\0', "touch stays on after Cancel");
  pagesRight();
  pagesRight();
  expect(did("setting 1 0"), "touch off");
  focusOn("Web settings");
  pagesRight();
  expect(did("web 0"), "the page for a computer");
  focusOn("Updates");
  page("26b-settings-end");
  // A finger scrolls the list, and it stays there
  lv_obj_t *list = lv_obj_get_child(lv_screen_active(), -1);
  int32_t top = lv_obj_get_scroll_y(list);
  lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
  pagesUpdate(state);
  expect(top > 0 && lv_obj_get_scroll_y(list) == 0, "the list stays where a finger scrolled it");
  pagesTurn(-1);
  pagesTurn(1);
  expect(lv_obj_get_scroll_y(list) == top, "the knob scrolls to its row again");
  pagesRight();
  page("44-updates");
  pagesRight();
  expect(did("update 0"), "update");
  focusOn("OSSM");
  pagesRight();
  page("29-ossm-update");
  pagesRight();
  expect(did("ossm-update 0"), "OSSM: check");
  state.ossmUpdate.phase = OssmUpdateView::Phase::Available;
  strcpy(state.ossmUpdate.latest, "2.5.0");
  strcpy(state.ossmUpdate.text, "A new version is available.");
  page("30-ossm-update-available");
  state.running = true;
  pagesUpdate(state);
  pagesRight();
  expect(asked[0] == '\0' && !pagesPopupOpen(), "no update while it runs");
  state.running = false;
  pagesUpdate(state);
  pagesRight();
  page("31-ossm-update-confirm");
  expect(asked[0] == '\0' && pagesPopupOpen(), "installing asks first");
  pagesRight();
  expect(did("ossm-update 1"), "OSSM: install");
  state.ossmUpdate.phase = OssmUpdateView::Phase::Installing;
  state.ossmUpdate.progress = 42;
  strcpy(state.ossmUpdate.text, "Installing. Keep both switched on");
  page("32-ossm-update-installing");
  pagesLeft();
  expect(pagesCurrent() == Page::Updates, "back to Updates");
  pagesMiddle();
  page("32b-home-ossm-update");
  state.ossmUpdate = OssmUpdateView();
  pagesUpdate(state);
  expect(pagesCurrent() == Page::Control && asked[0] == '\0', "Home");
}

// A limit that is in the way: the texts of limitReached() in main.cpp
static void limits() {
  const auto raise = []() { ask("raise"); };
  const auto keep = []() { ask("keep"); };
  state.notice = "Stroke limit of this remote: 100%";
  page("62-limit-notice");
  state.notice = "";
  pagesAskLimit("Depth limit: 60%", "Set on this remote, for depth and stroke. Keep this limit, or raise it to 70%? Nothing goes faster or deeper until you turn the knob again.",
                "Set 70%", true, raise, keep);
  expect(pagesPopupOpen() && pagesAsksLimit() && textFits(0) && textFits(1), "keep or raise?");
  page("62b-limit-own");
  pagesLeft();
  expect(did("keep 0") && !pagesPopupOpen() && !pagesAsksLimit() && pagesCurrent() == Page::Control, "kept, and back");
  pagesAskLimit("Speed limit: 90%", "Set in the OSSM, for every app and remote. Keep this limit, or raise it to 100% for all of them?", "Set 100%", true, raise, keep);
  expect(textFits(1), "the limit of the OSSM");
  page("62c-limit-ossm");
  state.stops = state.running = true;
  pagesUpdate(state);
  pagesMiddle();
  expect(did("stop 0") && pagesPopupOpen(), "STOP works over it");
  state.stops = state.running = false;
  pagesUpdate(state);
  pagesRight();
  expect(did("raise 0") && !pagesPopupOpen() && pagesCurrent() == Page::Control, "raised, and back");
  pagesAskLimit("Speed limit: 60%", "The OSSM itself has this limit, for every app and remote. To raise it, press STOP first and turn the knob again.", nullptr, false, nullptr, keep);
  expect(textFits(1), "only to read");
  page("62d-limit-moving");
  pagesRight();
  expect(did("keep 0") && pagesCurrent() == Page::Control, "read, and back");
  pagesAskLimit("Speed limit", "The OSSM itself has this limit, for every app and remote. Change it in its live view: Options, Safety limits. "
                               "With the home WiFi on you can also raise it here.", nullptr, false, nullptr, keep);
  expect(textFits(1), "without the WiFi");
  pagesLeft();
  expect(did("keep 0"), "read");
  pagesAskLimit("Speed limit: 100%", "With Torque on, a force of 100% allows at most 100% of the speed. Raise Force for more speed: it then also pushes harder.",
                "Torque", false, []() { pagesOpen(Page::Torque); }, keep);
  expect(textFits(1), "by the force");
  page("62e-limit-force");
  pagesRight();
  expect(pagesCurrent() == Page::Torque && asked[0] == '\0', "to Torque");
  pagesAskLimit("Speed limit", "Not here", "Yes", true, raise, keep);
  expect(!pagesPopupOpen(), "only asked on Control");
  pagesOpen(Page::Control);
  pagesUpdate(state);
}

// An OSSM with the device link: what it says that it does (updatePages() in main.cpp)
static void machine() {
  const PagesState before = state;
  pagesOpen(Page::Control);
  state.connected = true;
  state.reconnecting = false;
  state.machine = "Ready";
  home(240, 150, 90, 20, "Knot", "60-machine-ready");
  asked[0] = '\0';
  pagesMiddle();
  expect(did("start 0"), "ready: START");
  state.running = state.stops = true;
  state.machine = "Calibrating";
  page("60b-machine-homing");
  state.machine = "Active";
  state.operatedBy = "Viewer";
  page("60c-machine-active-viewer");
  pagesMiddle();
  expect(did("stop 0"), "active: STOP");
  state.running = state.stops = false;
  state.machine = "Paused";
  // A knob, and then START: a question, and back on Control either way
  state.operatedBy = "OST";
  state.notice = "Other remote controls: START to take over";
  page("60g-notice");
  lv_point_t noticeSize;
  lv_text_get_size(&noticeSize, state.notice, &lv_font_montserrat_14, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  expect(noticeSize.x <= 308, "the notice fits on its line");
  state.notice = "";
  pagesMiddle();
  expect(did("start 0"), "START is main.cpp's to refuse");
  pagesAskTakeOver("Other remote", []() { ask("take over"); });
  expect(pagesPopupOpen() && textFits(0) && textFits(1), "take over?");
  page("60h-take-over");
  pagesLeft();
  expect(asked[0] == '\0' && !pagesPopupOpen() && pagesCurrent() == Page::Control, "no, and back");
  pagesAskTakeOver("OST", []() { ask("take over"); });
  state.stops = state.running = true;
  pagesUpdate(state);
  pagesMiddle();
  expect(did("stop 0") && pagesPopupOpen(), "STOP works over it");
  state.stops = state.running = false;
  pagesUpdate(state);
  pagesRight();
  expect(did("take over 0") && !pagesPopupOpen() && pagesCurrent() == Page::Control, "yes, and back");
  pagesAskTakeOver("OST", []() { ask("take over"); });
  pagesMiddle();
  expect(asked[0] == '\0' && !pagesPopupOpen() && pagesCurrent() == Page::Control, "START does not answer it");
  limits();
  state.operatedBy = "";
  page("60d-machine-paused");
  pagesOpen(Page::Menu);
  page("60e-machine-menu");
  pagesOpen(Page::Control);
  // An error: STOP on Control, but the lists keep the way back
  state.stops = true;
  state.machine = "Fault";
  state.fault = "Restart the motor";
  page("60f-machine-fault");
  pagesMiddle();
  expect(did("stop 0"), "fault: STOP");
  pagesOpen(Page::Menu);
  pagesMiddle();
  expect(asked[0] == '\0' && pagesCurrent() == Page::Control, "fault: Home from the menu");
  // That one may be tried again
  state.fault = "Calibration failed";
  state.stops = false;
  page("60g-machine-homing-failed");
  pagesMiddle();
  expect(did("start 0"), "homing failed: START");
  state.stops = true;
  state.fault = "";
  // Heard, but no recent state
  state.connected = false;
  state.reconnecting = true;
  state.machine = "Unknown";
  for (lv_obj_t *label : {ui_homespeedvalue, ui_homedepthvalue, ui_homestrokevalue}) lv_label_set_text(label, "--");
  pagesShowSensation("Knot", 20, false);
  page("60h-machine-unknown");
  pagesMiddle();
  expect(did("stop 0"), "unknown: STOP");
  pagesOpen(Page::Menu);
  pagesMiddle();
  expect(did("stop 0") && pagesCurrent() == Page::Menu, "unknown: STOP on every screen");
  state.reconnecting = false;
  pagesUpdate(state);
  pagesMiddle();
  expect(asked[0] == '\0' && pagesCurrent() == Page::Control, "gone: Home again");
  // STOP that does not get through, also above a panel
  state.connected = state.running = state.stopNotConfirmed = true;
  state.machine = "Active";
  page("60i-machine-stop-not-confirmed");
  finger = {160, 218};
  touching = true;
  lv_indev_read(touch);
  expect(did("stop 0"), "touch retries STOP immediately");
  touching = false;
  lv_indev_read(touch);
  expect(!asked[0], "no start on touch release");
  state.running = state.stops = state.stopped = false;
  state.canPullOut = state.eject = true;
  pagesUpdate(state);
  pagesLeftHold();
  pagesLeft();
  pagesRight();
  expect(!asked[0] && pagesCurrent() == Page::Control, "warning blocks other actions");
  pagesMiddle();
  expect(did("stop 0"), "unconfirmed stop never starts even without running status");
  pagesMiddleDown();
  expect(did("stop 0"), "retry on key down");
  now_ms += state.holdMs + 1;
  pagesUpdate(state);
  expect(did("motor-off 0"), "hold requests motor off during warning");
  pagesMiddleUp();
  expect(!asked[0], "no start on release");
  overlayShowMessage("Panel", "Opened later.");
  page("60j-machine-stop-over-panel");
  overlayHide();
  state = before;
  home(240, 150, 90, 20, "Knot", "60k-older-ossm");
}

// Every text of the first start above its buttons, its title before the battery
static void startPage(const char *name) {
  pagesUpdate(state);
  expect(pagesCurrent() == Page::Setup, "the first start");
  lv_obj_t *screen = lv_screen_active();
  lv_obj_update_layout(screen);
  for (uint32_t i = 0; i < lv_obj_get_child_count(screen); i++) {
    lv_obj_t *label = lv_obj_get_child(screen, i);
    if (!lv_obj_check_type(label, &lv_label_class) || lv_obj_has_flag(label, LV_OBJ_FLAG_HIDDEN)) continue;
    if (lv_obj_get_y(label) < 26) {
      lv_point_t size;
      lv_text_get_size(&size, lv_label_get_text(label), &lv_font_montserrat_16, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
      if (state.ossmFull[0] != 'W') expect(size.x <= 246, "the title fits");
    } else if (lv_obj_get_y(label) < 100) {
      if (lv_obj_get_y2(label) > 112) fprintf(stderr, "\"%s\" ends at %d\n", lv_label_get_text(label), (int)lv_obj_get_y2(label));
      expect(lv_obj_get_y2(label) <= 112, "the text fits");
    }
  }
  page(name);
}

static lv_obj_t *nameKeys() {
  lv_obj_t *screen = lv_screen_active();
  for (uint32_t i = 0; i < lv_obj_get_child_count(screen); i++) {
    lv_obj_t *box = lv_obj_get_child(screen, i);
    for (uint32_t j = 0; j < lv_obj_get_child_count(box); j++)
      if (lv_obj_check_type(lv_obj_get_child(box, j), &lv_buttonmatrix_class)) return lv_obj_get_child(box, j);
  }
  return nullptr;
}

// A finger on this place of the keys
static void tapAt(int x, int y) {
  lv_obj_update_layout(lv_screen_active());
  finger = {x, y};
  touching = true;
  now_ms += 20;
  lv_indev_read(touch);
  touching = false;
  now_ms += 60;
  lv_indev_read(touch);
  pagesUpdate(state);
}

static void typing() {
  asked[0] = '\0';
  pagesOpen(Page::MoreWifi);
  pagesUpdate(state);
  focusOn("Rename OSSM");
  pagesRightHold();
  expect(pagesPopupOpen() && textFits(1), "renaming explains itself");
  pagesRight();
  pagesRight();
  expect(pagesCurrent() == Page::Rename && nameKeys(), "typing a name");
  page("90-name-empty");
  // By touch: q of the first row is a capital, then small letters
  tapAt(18, 92);
  tapAt(18, 92);
  tapAt(160, 182);
  tapAt(18, 92);
  page("90b-name-typed");
  expect(asked[0] == '\0', "nothing until it is saved");
  pagesRight();
  expect(did("rename 'Qq q'"), "saved with the right key");
  state.naming = NameStep::Busy;
  page("90c-name-saving");
  pagesRight();
  expect(asked[0] == '\0', "once");
  for (NameError error : {NameError::NoAnswer, NameError::Locked, NameError::Refused}) {
    lv_point_t size;
    lv_text_get_size(&size, ossmNameErrorText(error), &lv_font_montserrat_14, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (size.x > 304) fprintf(stderr, "%d: %s\n", (int)size.x, ossmNameErrorText(error));
    expect(size.x <= 304, "what went wrong fits");
  }
  state.naming = NameStep::Failed;
  state.nameError = ossmNameErrorText(NameError::Locked);
  page("90d-name-failed");
  expect(pagesCurrent() == Page::Rename, "it stays to try again");
  pagesRight();
  expect(did("rename 'Qq q'"), "again");
  state.naming = NameStep::Done;
  pagesUpdate(state);
  expect(pagesCurrent() == Page::MoreWifi, "back when the OSSM has it");

  // With the knobs only, from the name it has
  state.touch = false;
  state.ownName = state.ossmName = "Bed";
  state.ossmFull = "Bed \u2022 42AB";
  page("91-more-named");
  focusOn("Rename OSSM");
  pagesRight();
  pagesUpdate(state);
  pagesTurn(3);
  page("91b-name-knob");
  pagesRight();       // r
  pagesRightDouble(); // rr
  pagesTurn(-4);      // round, to Save
  page("91c-name-knob-save");
  pagesRight();
  expect(did("rename 'Bedrrr'"), "typed and saved with one knob");
  state.naming = NameStep::Idle;
  pagesUpdate(state);
  // Running: STOP, and what was typed stays
  state.running = true;
  pagesUpdate(state);
  pagesMiddle();
  expect(did("stop 0") && pagesCurrent() == Page::Rename, "STOP while typing");
  state.running = false;
  pagesUpdate(state);
  state.touch = true;
  pagesUpdate(state);
  // Every key of every map types, and at most 20
  for (int i = 0; i < 40; i++) tapAt(300, 92);
  page("91d-name-full");
  tapAt(160, 220);
  expect(pagesCurrent() == Page::Control, "Home");
  pagesOpen(Page::MoreWifi);
  pagesUpdate(state);
  focusOn("Rename OSSM");
  pagesRight();
  pagesUpdate(state);
  tapAt(20, 184);  // 123
  page("91e-name-signs");
  tapAt(18, 92);
  tapAt(300, 155);  // backspace
  tapAt(300, 155);
  tapAt(20, 184);
  pagesRight();
  expect(did("rename 'Be'"), "signs, and taken away");
  state.naming = NameStep::Idle;
  pagesLeft();
  expect(pagesCurrent() == Page::MoreWifi && asked[0] == '\0', "Back keeps the name");
  // Too long for its places: cut off, nothing over another
  state.ownName = state.ossmName = "WWWWWWWWWWWWWWWWWWWW";
  state.ossmFull = "WWWWWWWWWWWWWWWWWWWW \u2022 42AB";
  page("91f-more-long-name");
  pagesOpen(Page::Connection);
  page("91g-status-long-name");
  pagesOpen(Page::Control);
}

static void firstStart() {
  const PagesState before = state;
  state.naming = NameStep::Idle;
  state.ownName = "";
  state.ossmName = state.ossmFull = state.usualName = "OSSM 3BD0";
  state.wifiConfigured = state.homeWifi = state.viewer = state.wifiInUse = false;
  state.streaming = state.running = state.stops = false;
  state.progress = ProgressView();
  state.apps = AppsView();
  state.setupUse = SetupUse::Remote;
  asked[0] = '\0';

  pagesOpen(Page::Settings);
  pagesUpdate(state);
  focusOn("Set up again");
  pagesRightHold();
  expect(pagesPopupOpen() && textFits(1), "it explains itself");
  pagesRight();
  pagesRight();
  expect(did("setup 0 0"), "again");

  state.connected = state.setupFound = false;
  state.setup = SetupStep::Find;
  startPage("92-start-search");
  pagesRight();
  pagesLeft();
  expect(asked[0] == '\0' && pagesCurrent() == Page::Setup, "nothing to choose yet");
  state.connected = state.setupFound = true;
  startPage("92b-start-found");

  state.setup = SetupStep::Name;
  startPage("93-start-name");
  expect(!strcmp(pagesFocusedLabel(), "Keep"), "one press goes on");
  pagesRight();
  expect(did("setup 1 0"), "keep");
  focusOn("Change");
  pagesRight();
  pagesUpdate(state);
  expect(pagesCurrent() == Page::Rename, "typing it");
  pagesLeft();
  expect(pagesCurrent() == Page::Setup, "and back");
  focusOn("Change");
  pagesRight();
  pagesUpdate(state);
  tapAt(18, 92);
  pagesRight();
  expect(did("rename 'Q'"), "the name");
  state.naming = NameStep::Busy;
  pagesUpdate(state);
  state.naming = NameStep::Done;
  pagesUpdate(state);
  expect(did("setup 1 0") && pagesCurrent() == Page::Setup, "on to the next");
  state.otherOssms = true;
  state.ownName = "Bedroom";
  state.ossmFull = "Bedroom \u2022 3BD0";
  startPage("93b-start-name-again");
  focusOn("Another");
  pagesRight();
  pagesUpdate(state);
  expect(pagesCurrent() == Page::Ossms, "another OSSM");
  pagesLeft();
  expect(pagesCurrent() == Page::Setup, "and back");
  state.ossmFull = "WWWWWWWWWWWWWWWWWWWW \u2022 3BD0";
  startPage("93c-start-name-long");

  state.setup = SetupStep::Use;
  state.setupBack = true;
  startPage("94-start-use");
  expect(!strcmp(pagesFocusedLabel(), "Just this remote"), "the easiest first");
  pagesRight();
  expect(did("setup 2 0"), "just this");
  focusOn("Also my phone");
  pagesRight();
  expect(did("setup 2 1"), "the phone");
  focusOn("Also streaming, OST");
  pagesRight();
  expect(did("setup 2 2"), "streaming");
  pagesLeft();
  expect(did("setup 5 0"), "back");
  // Nothing leads out of it but Later
  pagesRightDouble();
  swipe(100, 220, 100);
  swipe(100, 5, 120);
  for (Page to : {Page::Control, Page::Menu, Page::Wifi, Page::MoreWifi, Page::Settings, Page::Apps}) {
    pagesOpen(to);
    expect(pagesCurrent() == Page::Setup, "it comes back");
  }
  expect(asked[0] == '\0', "and nothing happened");
  pagesMiddle();
  expect(did("setup 6 0"), "later");
  state.running = true;
  pagesUpdate(state);
  pagesMiddle();
  expect(did("stop 0"), "STOP comes first");
  pagesRight();
  expect(asked[0] == '\0', "no changes while it moves");
  state.running = false;

  state.setup = SetupStep::Wifi;
  startPage("95-start-wifi");
  pagesRight();
  expect(did("setup 3 0"), "the WiFi");
  focusOn("Use directly");
  pagesRight();
  expect(did("setup 4 0"), "or not");
  state.wifiConfigured = true;
  startPage("95b-start-wifi-known");
  focusOn("Other WiFi");
  pagesRight();
  expect(did("wifi 0"), "another network");
  state.progress.shown = state.progress.active = true;
  strcpy(state.progress.title, "1/3  Checking the WiFi");
  strcpy(state.progress.text, "This remote tries MyNetwork.");
  startPage("95c-start-wifi-busy");
  pagesRight();
  pagesUpdate(state);
  expect(pagesCurrent() == Page::Progress, "what goes on");
  state.progress.active = false;
  state.progress.wifi = state.viewer = state.streaming = true;
  strcpy(state.progress.title, "Connected to OSSM 3BD0");
  page("95d-start-wifi-done");
  expect(!strcmp(pagesFocusedLabel(), "Next"), "only on");
  pagesTurn(9);
  expect(!strcmp(pagesFocusedLabel(), "Next"), "and nothing else");
  pagesRight();
  expect(did("connection 6 0"), "read");
  state.progress = ProgressView();

  state.setup = SetupStep::Phone;
  startPage("96-start-phone");
  pagesRight();
  expect(did("viewer 0"), "the QR code");
  focusOn("Next");
  pagesRight();
  expect(did("setup 1 0"), "next");
  state.viewer = false;
  startPage("96b-start-phone-no-viewer");
  state.viewer = true;

  state.setup = SetupStep::Ost;
  startPage("97-start-ost");
  focusOn("Connect");
  pagesRight();
  expect(did("pair 0"), "older OSSM: with a link");
  state.apps.supported = state.apps.ready = true;
  pagesUpdate(state);
  focusOn("Connect");
  pagesRight();
  expect(did("apps 0 0") && pagesCurrent() == Page::AddApp, "with a code");
  state.apps.step = AppStep::Open;
  state.apps.window = 119;
  state.ossmName = "WWWWWWWWWWWWWWWWWWWW";
  state.ossmAddress = "192.168.100.142";
  page("97b-start-ost-open");
  state.apps.step = AppStep::Done;
  pagesUpdate(state);
  pagesRight();
  expect(pagesCurrent() == Page::Setup, "back to the first start");
  state.apps.step = AppStep::Idle;

  state.setup = SetupStep::Ready;
  state.setupBack = false;
  startPage("98-start-ready");
  pagesRight();
  expect(did("setup 1 0"), "done");
  state.touch = false;
  startPage("98b-start-ready-no-touch");
  state.touch = true;
  state.setup = SetupStep::Off;
  pagesUpdate(state);
  expect(pagesCurrent() == Page::Control, "and the remote works");
  // At switching on: from Control
  state.setup = SetupStep::Use;
  state.setupUse = SetupUse::Streaming;
  pagesUpdate(state);
  expect(pagesCurrent() == Page::Setup && !strcmp(pagesFocusedLabel(), "Also streaming, OST"), "where it was, at what is used now");
  state = before;
  pagesUpdate(state);
  expect(pagesCurrent() == Page::Control, "over");
}

static void physicalButtons() {
  KnobHold knob;
  for (uint32_t t : {0u, 0xfffffff0u}) {
    knob.sample(true, t);
    knob.sample(true, t + 120);
    knob.sample(false, t + 140);
    expect(!knob.visible() && !knob.consumesClick(), "tap keeps shortcut");
    knob.finish(true);
    knob.sample(true, t);
    knob.sample(true, t + 250);
    expect(knob.visible(), "held modifier becomes visible");
    knob.sample(false, t + 270);
    knob.finish(false);
    expect(!knob.visible() && knob.consumesClick(), "delayed click after hold suppressed");
    knob.finish(true);
    expect(!knob.consumesClick(), "next tap works");
    knob.sample(true, t);
    knob.turn();
    knob.sample(false, t + 60);
    expect(knob.consumesClick(), "quick turn consumes click");
    knob.finish(true);
  }
  auto pair = [](uint32_t gap, bool active, uint32_t duration) {
    StopDoubleClick k;
    k.down(10, 4, active);
    k.up(90);
    k.down(90 + gap, 4, false);
    k.up(90 + gap + duration);
    return k;
  };
  StopDoubleClick prompt;
  prompt.down(10,4,true);
  expect(prompt.offer(10) && !prompt.offer(361), "hint during first short press only");
  prompt.up(100);
  expect(prompt.offer(500) && !prompt.offer(501), "hint ends with double click window");
  prompt.down(300,4,false);
  expect(!prompt.offer(300), "hint gone on second press");
  auto k = pair(180, true, 80);
  expect(k.pending() && !k.ready(360,4,true,false), "wait for confirmed stop");
  expect(k.ready(490,4,true,true) && !k.ready(500,4,true,true), "exactly one pull out");
  expect(!pair(401,true,80).pending(), "slow second stop");
  expect(!pair(100,false,80).pending(), "start then stop");
  expect(!pair(100,true,500).pending(), "long second press");
  expect(!pair(100,true,80).ready(1770,4,true,true), "expired confirmation");
  expect(!pair(100,true,80).ready(400,5,true,true), "new session");
  k = pair(100,true,80);
  expect(!k.ready(300,4,false,false) && !k.ready(400,4,true,true), "loss cancels request");
  k = pair(100,true,80);
  k.down(300,4,true);
  k.up(350);
  expect(!k.ready(400,4,true,true), "third press cancels request");
}

int main(int argc, char **argv) {
  physicalButtons();
  if (argc > 1) out_dir = argv[1];
  if (argc > 2) dark_mode = strcmp(argv[2], "light") != 0;
  lv_init();
  lv_tick_set_cb(tick);
  lv_display_t *d = display = lv_display_create(320, 240);
  static uint16_t buf[320 * 240];
  lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(d, flush);
  ui_init();
  lv_obj_t *strokeHome = ui_Home;
  pagesInit(dark_mode, ACTIONS);

  // An OSSM running OSSM-Stroke, or none detected yet: as remote 2.2.0
  expect(!pagesUsed() && lv_group_get_obj_count(ui_g_menue) == 5, "Stroke: menu group");
  lv_roller_set_options(ui_PatternS, T_PATTERN_OPTIONS_STROKE, LV_ROLLER_MODE_NORMAL);
  lv_roller_set_selected(ui_PatternS, 2, LV_ANIM_OFF);
  lv_label_set_text(ui_HomePatternLabel, "RoboStroke");
  shot(d, ui_Start, "00-start");
  shot(d, ui_Menue, "s00b-stroke-menu");
  lv_slider_set_value(ui_homesensationslider, 20, LV_ANIM_OFF);
  shot(d, ui_Home, "s01-stroke-home");
  shot(d, ui_Pattern, "s01c-stroke-patterns");
  expect(!ui_Torqe && !ui_EJECTSettings, "unused legacy screens are deferred");
  lv_obj_send_event(ui_STorqe, LV_EVENT_CLICKED, nullptr);
  expect(ui_Torqe && !ui_EJECTSettings, "first visit builds Torque only");
  shot(d, ui_Torqe, "00c-torque");
  lv_obj_send_event(ui_EJECTSettingButton, LV_EVENT_CLICKED, nullptr);
  expect(ui_EJECTSettings, "first visit builds eject");
  shot(d, ui_EJECTSettings, "00d-eject");
  lv_obj_add_state(ui_darkmode, LV_STATE_CHECKED);
  lv_obj_add_state(ui_vibrate, LV_STATE_CHECKED);
  shot(d, ui_Settings, "s02-stroke-settings");

  // Exercise the real timer as well as the manually rendered frames below.
  for (uint32_t parity : {0u, 1u}) {
    bootAnimationStart("2.7.0");
    now_ms += 26 + ((now_ms ^ parity) & 1);
    lv_timer_handler();
    expect(bootAnimationRuns(), "first timer tick must not skip the boot animation");
    now_ms += 2975;
    lv_timer_handler();
    expect(bootAnimationRuns(), "boot animation still running during fade");
    now_ms += 25;
    lv_timer_handler();
    expect(!bootAnimationRuns(), "boot timer ends at three seconds");
    bootAnimationEnd();
  }

  // The power button held: over everything, and gone when it is let go
  for (uint32_t left : {5750u, 3000u, 2450u, 900u}) {
    powerOffShow(left, 6000, left == 2450 ? "The machine stops too" : nullptr);
    lv_obj_update_layout(lv_layer_sys());
    lv_obj_t *panel = lv_obj_get_child(lv_layer_sys(), -1);
    for (uint32_t i = 0; i < lv_obj_get_child_count(panel); i++)
      expect(lv_obj_get_x(lv_obj_get_child(panel, i)) >= 0 && lv_obj_get_y2(lv_obj_get_child(panel, i)) < 240, "the power screen fits");
    char name[24];
    snprintf(name, sizeof(name), "61-power-off-%u", (unsigned)((left - 1) / 1000 + 1));
    shot(d, ui_Home, name);
  }
  expect(powerOffVisible(), "the power screen is there");
  powerOffHide();
  expect(!powerOffVisible() && lv_obj_get_child_count(lv_layer_sys()) == 0, "the power screen is gone");

  bootAnimationStart("2.7.0", false);
  for (uint32_t ms = 0; bootAnimationShow(ms); ms += 100) {
    char name[24];
    snprintf(name, sizeof(name), "boot-%04u", (unsigned)ms);
    shot(d, ui_Start, name);
  }
  expect(!bootAnimationRuns(), "the boot animation ends");
  lv_timer_handler();

  touch = lv_indev_create();
  lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(touch, readTouch);
  pagesAttach(touch);
  ossmRs();
  swipes();
  resistance();
  themes();
  machine();
  typing();
  firstStart();

  // as the overlay is opened in main.cpp
  overlayShowViewer("http://192.168.1.42/#key=kq3V8xZ0pL2mN7rT4wY9bC1dF6gH5jK8sA2eQ0uI3oP&code=042137");
  shot(d, ui_Home, "11-viewer-qr");
  overlayHideViewer();
  expect(!overlayVisible(), "disconnect hides the viewer QR");
  overlayShowPairing("http://192.168.1.43", "048213");
  overlaySetPairing("Connected to OST");
  overlayHideViewer();
  expect(overlayVisible(), "viewer disconnect leaves pairing alone");
  shot(d, ui_Home, "28-connect");
  overlayShowWeb("192.168.1.43", "048213", "http://192.168.1.43/#code=048213");
  shot(d, ui_Home, "49-web");
  // as startUpdate() and showUpdateProgress() in main.cpp
  overlayShowUpdate("2.7.9", "http://192.168.1.43", "048213", nullptr);
  overlaySetUpdate("", T_UPDATE_CHECK, -1, false);
  shot(d, ui_Home, "15-update");
  overlaySetUpdate("New version: V2.5.2", T_UPDATE_INSTALL, -1, false);
  shot(d, ui_Home, "16-update-available");
  overlaySetUpdate("Installing. Keep the remote on  42%", nullptr, 42, true);
  shot(d, ui_Home, "17-update-installing");
  overlayShowWifiSetup("WIFI:T:WPA;S:OSSM-Remote;P:58203917;;", "OSSM-Remote", "58203917", "http://192.168.4.1");
  shot(d, ui_Home, "12-wifi-setup");
  lv_obj_t *panel = lv_obj_get_child(lv_layer_top(), -1);
  for (uint32_t i = 2; i < lv_obj_get_child_count(panel); i++)
    expect(lv_obj_get_y(lv_obj_get_child(panel, i)) >= lv_obj_get_y2(lv_obj_get_child(panel, i - 1)) && lv_obj_get_y2(lv_obj_get_child(panel, i)) <= 224, "the setup steps do not overlap");
  overlayShowMessage("Improv via BLE", IMPROV_INSTRUCTIONS);
  shot(d, ui_Home, "12b-improv");
  overlayShowMessage("Web settings", "Joining your WiFi for this...");
  shot(d, ui_Home, "13-joining");
  overlayHide();

  // Back to OSSM-Stroke, and again: switching works both ways
  pagesUse(false);
  expect(ui_Home == strokeHome && lv_screen_active() == ui_Start, "back to OSSM-Stroke");
  pagesUse(true);
  expect(ui_Home != strokeHome && pagesCurrent() == Page::Control, "and to ossm-rs");
  printf("%d UI checks failed\n", failed);
  return failed == 0 ? 0 : 1;
}
