#pragma once

#include <stdint.h>

#include "lvgl.h"
#include "app_access.h"
#include "onboarding.h"
#include "ossm_name.h"
#include "ost_state.h"

// The remote's screens for an OSSM running ossm-rs: Control, a menu with
// tiles, and lists for the patterns, Torque, streaming (OST), WiFi and the
// settings. With OSSM-Stroke the screens of src/ui (remote 2.2.0) are used.
//
// Everywhere the same three keys, named at the bottom of the screen:
//   left knob: menu / back   middle key: STOP while running   right knob: OK
// and turning the right knob scrolls or changes the value. Touch works too.
//
// Only LVGL here: main.cpp fills PagesState and carries out PagesActions, and
// tools/render-ui draws the same screens on a computer.

enum class TorquePhase : uint8_t {
  NotPaired,    // no access key of the OSSM yet
  NoWifi,       // needs the home WiFi
  Connecting,
  Ready,
  Busy,         // another app controls the OSSM
  Unsupported,  // firmware or board without Torque
  Failed,
};

// Of a tap, see touch_sounds.h
#define TOUCH_SOUND_NAMES "Off\nTick\nTap\nDrop\nChime"
// What the right knob opens from Control; in the order of SHORTCUTS in pages.cpp
#define SHORTCUT_NAMES "Patterns\nTorque\nWiFi\nSettings\nStreaming"
// What a swipe down from the top does on Control and Streaming, see SWIPES
#define SWIPE_NAMES "Off\nQuick settings\nPatterns\nTorque\nWiFi\nSettings\nStreaming"

// The viewer's profiles, see torqueProfiles() in ossm_ws.cpp; -1 is custom
#define TORQUE_PROFILE_NAMES "Soft\nBalanced\nFirm\nPersistent"

// Where the OSSM is in handling resistance: `tracking.phase` of ossm-rs
enum class TorqueStep : uint8_t { Push, Give, Hold, Retry };

struct TorqueView {
  TorquePhase phase = TorquePhase::NotPaired;
  bool known = false;  // the values below were read from the OSSM
  bool on = false;
  int force = 100;     // 1-100%
  int profile = -1;
  char message[64] = "";
  // Of the OSSM itself, while Ready or Busy
  bool playing = false;  // a pattern, whoever started it
  bool pulling = false;  // on its way out after a double press of STOP
  bool motorOff = false;
  char fault[24] = "";    // only switching the OSSM off and on resolves it
  int resistance = -1;   // 0-100%, see resistance.h; -1 unknown, or Torque off
  TorqueStep step = TorqueStep::Push;
  int attempt = 0, attempts = 0;  // of the retries
  bool shorter = false;  // turns earlier now, before what blocked it
  char version[24] = "", board[24] = "";
  bool updatable = false;
  uint32_t capacity = 0;  // largest firmware image
  int limits[3] = {-1, -1, -1};  // its safety limits: speed, depth and stroke in percent; -1 unknown
};

// Updating the OSSM's firmware, see ossm_update.h
struct OssmUpdateView {
  enum class Phase : uint8_t { Idle, Working, Available, Installing } phase = Phase::Idle;
  int progress = 0;
  char text[96] = "";
  char latest[24] = "";
};

enum class OstPhase : uint8_t { NotPaired, NoWifi, Off, Connecting, Connected, Denied };

struct QuickLayout {
  uint8_t slots[6] = {};  // zero keeps the device default
};

// Changing the connection, see wifi_flow.h
struct ProgressView {
  bool shown = false;
  bool active = false;  // else it ended:
  bool failed = false;
  bool wifi = false;    // it was about the WiFi, which now works
  bool direct = false;  // working directly would be a way out
  char title[48] = "";
  char text[192] = "";
};

enum class ConnectionAction : uint8_t {
  Reconnect,
  SearchOssms,    // also when the page with them opens, see main.cpp
  PairOssm,       // value: which of PagesState::ossms
  ForgetPairing,
  EraseWifi,
  Cancel,         // what is going on
  Close,          // the result was read
  Retry,          // what failed last
};

// Apps on the home WiFi with access of their own, see app_access.h
struct AppsView {
  bool supported = false;  // this OSSM can do it; older ones only take a link
  bool ready = false;      // it is on the home WiFi, where the apps are
  AppStep step = AppStep::Idle;
  AppEnd end = AppEnd::None;
  int window = 0;          // seconds left to ask
  char name[DEVICE_APP_NAME_SIZE] = "";  // who asked last
  AppRequest request = {};
  AppEnd refusal = AppEnd::None;
  bool listed = false;
  int count = 0;
  AppEntry apps[APPS_MAX] = {};
};

enum class AppsAction : uint8_t {
  Open,    // an app may ask now
  Allow,   // number: of the request
  Refuse,
  Forget,  // number: of the app
  NewKey,
};

// The first start, see onboarding.h
enum class SetupAction : uint8_t {
  Start,  // also again
  Next,
  Use,    // value: a SetupUse
  Wifi,
  WithoutWifi,
  Back,
  Leave,
};

struct PagesState {
  QuickLayout quick;
  bool connected = false;  // the OSSM answers
  bool reconnecting = false;  // not now, but it did just before
  bool running = false;    // something moves the OSSM: the middle key stops it
  bool stops = false;      // the middle key stops, also when it is not known whether something moves
  bool stopped = false;    // restart guard after STOP
  bool offerPullOut = false;  // physical STOP shortcut is armed
  bool awaitingPullOut = false;
  bool canPullOut = false;
  int travelMm = 0;  // Full calibrated travel, independent of comfort limits
  bool guarded = false;    // the OSSM stopped by itself just now: the key waits a moment
  // An OSSM that says what it does (docs/device-link.md in the ossm-rs repository)
  const char *machine = "";     // "Ready", "Active"...; "" for others
  const char *fault = "";       // why it is in "Fault"
  const char *operatedBy = "";  // who operates it, unless nobody or this remote does
  bool stopNotConfirmed = false;
  const char *notice = "";      // a line on Control for a moment
  const char *fit = "";         // whether the firmware of the two fits
  bool wifiInUse = false;
  int wifiBars = 0;        // 1-4, 0 while the network is not joined
  bool wifiJoining = false;
  int battery = -1;        // percent, -1 unknown
  bool noBattery = false;  // the board it is on is not connected
  bool charging = false;
  bool full = false;       // charged, and still plugged in
  const char *patterns = "";  // names separated by '\n'
  int pattern = 0;
  bool linked = false;     // depth moves the stroke along
  bool eject = false;      // hold Menu on the touchscreen and let go: pull out
  bool touch = true, vibrate = true, dark = true;
  bool canVibrate = false, canSound = false;  // what this board has
  int sound = 0, volume = 0;  // of taps: one of TOUCH_SOUND_NAMES; low, medium, high
  bool tune = true;        // while switching on
  bool fullSound = true;   // when the battery is full
  int holdMs = 1000;       // the key, for the motor off
  bool web = false;        // the page for a computer is open
  int shortcut = 0;        // one of SHORTCUT_NAMES
  int swipe = 1;           // one of SWIPE_NAMES
  int boost = 2;           // speed changes this much faster with the right knob held; 1 off
  bool boosting = false;   // the right knob is held for that now
  bool forceHeld = false;  // the left knob is held: shows the force
  int brightness = 1;      // 0 low, 1 normal, 2 high
  bool streaming = true;   // the Streaming screen, and connecting to OST
  int chargeMa = 0;
  const char *version = "";
  bool wifiConfigured = false, wifiAvailable = false, homeWifi = false, viewer = false;
  bool wifiFailed = false;  // the OSSM did not take the last choice
  const char *wifiName = "", *wifiStatus = "";
  // Connections
  ProgressView progress;
  AppsView apps;
  const char *ossmName = "";     // of the paired one: "Bedroom", or "OSSM 42AB"
  const char *ossmFull = "";     // "Bedroom • 42AB", to tell which one it is
  const char *ownName = "";      // its user's own; "" without one
  const char *usualName = "";    // "OSSM 42AB"
  bool canName = false;          // this OSSM can have one
  NameStep naming = NameStep::Idle;
  const char *nameError = "";
  SetupStep setup = SetupStep::Off;
  SetupUse setupUse = SetupUse::Remote;  // how it is used now
  bool setupBack = false;
  bool setupFound = false;  // the OSSM answers
  bool otherOssms = false;  // more than one answered
  const char *ossmAddress = "";  // on the home WiFi
  const char *ownAddress = "";
  int channel = 0;
  const char *lastError = "";
  const char *ossms = "";        // names separated by '\n', and the paired one
  int ossm = -1;
  bool searching = false;
  TorqueView torque;
  OstPhase ostPhase = OstPhase::NotPaired;
  OstState ost;
  const char *ostMessage = "";
  OssmUpdateView ossmUpdate;
};

enum class PagesSetting : uint8_t { Vibrate, Touch, Dark, Eject, ChargeMa, HomeWifi, Sound, Streaming, Volume, Shortcut, Swipe, Boost, Brightness, Tune, FullSound };

// The colours: background, cards, tracks, text, quiet text, accent, keys.
// STOP and Start keep theirs.
static const int PAGES_COLORS = 7;
static const int PAGES_CHARGE_MA[] = {100, 500, 1000};
static const int PAGES_BOOT_TEXT = 24;  // characters

struct PagesActions {
  void (*start)();
  void (*stop)();
  void (*pullOut)();
  void (*retract)();  // Confirmed menu action
  void (*motorOff)();      // START/STOP held
  void (*pattern)(int index);
  void (*torque)(bool on);
  void (*force)(int percent);
  void (*profile)(int index);
  void (*ost)(const char *action, const char *name);  // name: for "obs-scene", else null
  void (*limit)(int limit, int percent);              // one of OstLimit
  void (*pair)();
  void (*web)();  // the page with all settings
  void (*viewer)();
  void (*wifiSetup)();
  void (*update)();
  void (*ossmUpdate)(bool install);
  void (*setting)(PagesSetting setting, int value);
  void (*saveQuick)(const QuickLayout &layout);
  void (*improv)();
  void (*connection)(ConnectionAction action, int value);
  void (*apps)(AppsAction action, uint32_t number);
  void (*rename)(const char *name);
  void (*setup)(SetupAction action, int value);
};

// Other colours, also while the screens are shown; null: those of dark or light
void pagesSetTheme(const uint32_t *colors);
void pagesTheme(uint32_t *colors);
// Builds the screens. Call after ui_init().
void pagesInit(bool dark, const PagesActions &actions);
// The swipes on this touch screen: down from the top edge, and up to Control
void pagesAttach(lv_indev_t *indev);
// Uses these screens (or the ones of src/ui): the ui_home... widgets that
// main.cpp's control loop reads and writes point to the shown ones.
void pagesUse(bool on);
bool pagesUsed();
bool pagesStopWarning();

void pagesUpdate(const PagesState &state);
// The fourth value: its name in this pattern and what the value means there
void pagesShowSensation(const char *pattern, int value, bool known = true);

enum class Page : uint8_t { Control, Menu, Patterns, Torque, Streaming, Scenes, Wifi, MoreWifi, Settings, Charge, OssmUpdate, Sound, Shortcut, Limits, Quick, Swipe, Updates, QuickChoice, Progress, Connection, Ossms, Apps, AddApp, Addons, Rename, Setup };
Page pagesCurrent();
void pagesOpen(Page page);

// Asks first; opens the connections when Control is shown
void pagesConfirm(const char *title, const char *question, const char *yes, void (*done)());

// START while `who` operates: asks on Control, and goes back there
void pagesAskTakeOver(const char *who, void (*done)());

// A limit was reached, asked on Control: `raise` makes it higher (null: there
// is only something to read), `keep` leaves it as it is
void pagesAskLimit(const char *title, const char *question, const char *yes, bool danger, void (*raise)(), void (*keep)());
bool pagesAsksLimit();

void pagesTurn(int steps);
// Changes the focused limit, or the number that is asked
void pagesLeftKnob(int steps);
// The right knob, with the left one held: the force of Torque, on every screen.
// False when it is not for that now: a question or number is open.
bool pagesForceKnob(int steps);
void pagesLeft();
void pagesLeftHold();
// The key goes down and up again, also the one on the screen. STOP
// works on the way down, the rest on the way up; kept down, the motor goes
// off after holdMs, counted down in the key.
void pagesMiddleDown();
void pagesMiddleUp();
void pagesMiddle();  // both
void pagesRight();
void pagesRightHold();    // explains the focused row
void pagesRightDouble();  // straight back to Control

// For tests: the focused row, and the value while a number is changed
const char *pagesFocusedLabel();
bool pagesPopupOpen();
