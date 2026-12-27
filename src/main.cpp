#pragma GCC optimize ("Ofast")
#include <M5Unified.h>
#include <ESP32Encoder.h>
#include <esp_now.h>
#include <WiFi.h>
#include <sodium.h>
#include <PatternMath.h>
#include "self_stop.h"
#include "battery_full.h"
#include "boot_animation.h"
#include "OneButton.h"          //For Button Debounce and Longpress
#include "config.h"
#include <Arduino.h>
#include <Wire.h>
#include <lvgl.h>
#include <SPI.h>
#include "ui/ui.h"
#include "main.h"
#include "Preferences.h"      //EEPROM replacement function
#include "home_wifi.h"
#include "improv_ble.h"
#include "language.h"
#include "espnow_link.h"
#include "m5_protocol.h"
#include "limit_tries.h"
#include "machine_settings.h"
#include "machine_view.h"
#include "ossm_firmware.h"
#include "ossm_link.h"
#include "ossm_ws.h"
#include "ost_link.h"
#include "overlay.h"
#include "ossm_update.h"
#include "pages.h"
#include "knob_hold.h"
#include "stop_double_click.h"
#include "pairing.h"
#include "power_hold.h"
#include "power_off.h"
#include "remote_update.h"
#include "touch_sound.h"
#include "web_settings.h"
#include "wifi_flow.h"
#include "wifi_setup.h"
#include "moment.h"

#define LV_CONF_INCLUDE_SIMPLE
#include <lvgl.h>
#include <esp_timer.h>

constexpr int32_t HOR_RES=320;
constexpr int32_t VER_RES=240;

///////////////////////////////////////////
////
////  To Debug or not to Debug
////
///////////////////////////////////////////

// Uncomment the following line if you wish to print DEBUG info
#define DEBUG 

#ifdef DEBUG
#define LogDebug(...) Serial.println(__VA_ARGS__)
#define LogDebugFormatted(...) Serial.printf(__VA_ARGS__)
#else
#define LogDebug(...) ((void)0)
#define LogDebugFormatted(...) ((void)0)
#endif

// Screens 

#define ST_UI_START 0
#define ST_UI_HOME 1

#define ST_UI_MENUE 10
#define ST_UI_PATTERN 11
#define ST_UI_Torqe 12
#define ST_UI_EJECTSETTINGS 13

#define ST_UI_SETTINGS 20

// The lists of pages.h (ossm-rs)
#define ST_UI_PAGES 30

int st_screens = ST_UI_START;



// EEPROM replacement function using Non-volatie memory (NVS)
Preferences m5prf; //initiate an instance of the Preferences library

bool eject_status = false;
bool dark_mode = false;
bool vibrate_mode = true;
bool touch_home = false;
bool home_wifi = false; // connect the OSSM via the home WiFi: homeWifiEnabled()
bool touch_disabled = false;
int charge_ma = BATTERY_CHARGE_CURRENT;

// Commands: see m5_protocol.h

int displaywidth;
int displayheight;
int progheight = 30;
int distheight = 10;
int S1Pos;
int S2Pos;
int S3Pos;
int S4Pos;
bool rstate = false;
int pattern = 0;
char patternstr[32];
bool onoff = false;


long speedenc = 0;
long depthenc = 0;
long strokeenc = 0;
long sensationenc = 0;
long torqe_f_enc = 0;
long torqe_r_enc = 0;
long cum_t_enc = 0;
long cum_si_enc =0;
long cum_s_enc = 0;
long cum_a_enc = 0;
long encoder4_enc = 0;

extern float maxdepthinmm = 400.0;
extern float speedlimit = 300;
int speedscale = -5;

float speed = 0.0;
float depth = 0.0;
float stroke = 0.0;
float sensation = 0.0;
float torqe_f = 100.0;
float torqe_r = -180.0;
float cum_time = 0.0;
float cum_speed = 0.0;
float cum_size = 0.0;
float cum_accel = 0.0;

unsigned long nowMs;
int  rampMs;
bool rampEnabled = true;
int rampValue;
int rampTime = 75;
int maxRamp = 8;
int encId;
int activeEncId;

bool dynamicStroke = false;

ESP32Encoder encoder1;
ESP32Encoder encoder2;
ESP32Encoder encoder3;
ESP32Encoder encoder4;

// Broadcast to all ESP32s until an OSSM answers, see espnow_link.h
static const uint8_t BROADCAST_ADDRESS[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// Bool

bool EJECT_On = false;

// The OSSM's firmware (ossm_firmware.h): ossm-rs, or OSSM-Stroke as in 2.2.0
OssmFirmware firmware = OssmFirmware::Unknown;
static const OssmFirmwareProfile &profile() { return ossmFirmwareProfile(firmware); }
static bool ossmRs() { return firmware == OssmFirmware::OssmRs; }

// An OSSM with the device link (espnow_link.h) has the settings and says what
// it does; the remote follows. Read at the start of every loop().
static EspNowDevice device = {};
static MachineSettings settings(espNowLinkCommand);
static TorqueView ossmView;  // the OSSM itself, over WiFi
static StartStopButton startStop;
static TakeOver takeOver;  // from who operates it, after START and a yes
static bool deviceLink() { return ossmRs() && device.link; }

// Tasks:

TaskHandle_t eRemote_t  = nullptr;  // Esp Now Remote Task

void espNowRemoteTask(void *pvParameters); // Handels the EspNow Remote
bool connectbtn(); //Handels Connectbtn
int64_t touchmenue();

static bool streaming_on = false; // Settings, Add-ons, OSSM Streaming Tools
static int shortcut = 0;          // Settings, Right knob opens
static QuickLayout quickLayout;
static int swipe_down = 1;        // Settings, Swipe down
static bool boot_tune = true;     // Settings, Sounds
static bool full_sound = true;
// Only on the page for a computer
static bool boot_animation = true, own_theme = false;
static char boot_text[PAGES_BOOT_TEXT + 1] = "by kinkyGameIndustry";
static int hold_ms = 1000;
static int speed_cap = 100, depth_cap = 100;  // percent of what the OSSM can do
static int speed_boost = 2;       // Settings, Hold right knob
static int brightness = 1;        // Settings, Brightness

static void showBrightness() {
  static const uint8_t LEVELS[] = {60, 127, 255};
  M5.Display.setBrightness(LEVELS[brightness]);
}

// Core2 has a vibration motor, CoreS3 does not
static bool canVibrate() {
  return M5.Power.getPowerOutputCaps() & m5::Power_Class::cap_set_vibration;
}

// Makes vibration motor go Brrrrr
void vibrate(int vbr_Intensity = 200, int vbr_Length = 100){
    if (!canVibrate()) return;  // and do not wait for nothing
    if(lv_obj_has_state(ui_vibrate, LV_STATE_CHECKED) == 1){
      M5.Power.setVibration(vbr_Intensity);
      vTaskDelay(vbr_Length);
      M5.Power.setVibration(0);
    }
}

static void keyBegin();
static void handleKey();
static void powerKeyBegin();
static void updatePowerKey();
static void playBootAnimation();
bool mxclick_short_waspressed = false;
void click2();
bool click2_short_waspressed = false;
void click3();
bool click3_short_waspressed = false;
void c3long();
void c3released();
bool click3_long_released = false;
bool click3_long_waspressed = false;
void c3double();
bool click3_double_waspressed = false;


lv_display_t *display;
lv_indev_t *indev;

static lv_draw_buf_t *draw_buf1;
static lv_draw_buf_t *draw_buf2;

// Display flushing
void my_display_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
  uint32_t w = (area->x2 - area->x1 + 1);
  uint32_t h = (area->y2 - area->y1 + 1);

  lv_draw_sw_rgb565_swap(px_map, w*h);
  M5.Display.pushImageDMA<uint16_t>(area->x1, area->y1, w, h, (uint16_t *)px_map);
  lv_disp_flush_ready(disp);
}

uint32_t my_tick_function() {
  return (esp_timer_get_time() / 1000LL);
}

void my_touchpad_read(lv_indev_t * drv, lv_indev_data_t * data) {
  M5.update();
  auto count = M5.Touch.getCount();

  if(touch_disabled == true){
    data->state = LV_INDEV_STATE_RELEASED;
  } else {
    if ( count == 0 ) {
      data->state = LV_INDEV_STATE_RELEASED;
    } else {
      auto touch = M5.Touch.getDetail(0);
      data->state = LV_INDEV_STATE_PRESSED; 
      data->point.x = touch.x;
      data->point.y = touch.y;
    }
}
}

static void event_cb(lv_event_t *e)
{
  lv_event_code_t code = lv_event_get_code(e);
  lv_obj_t *label = reinterpret_cast<lv_obj_t *>(lv_event_get_user_data(e));

  switch (code)
  {
  case LV_EVENT_PRESSED:
    lv_label_set_text(label, "The last button event:\nLV_EVENT_PRESSED");
    break;
  case LV_EVENT_CLICKED:
    lv_label_set_text(label, "The last button event:\nLV_EVENT_CLICKED");
    break;
  case LV_EVENT_LONG_PRESSED:
    lv_label_set_text(label, "The last button event:\nLV_EVENT_LONG_PRESSED");
    break;
  case LV_EVENT_LONG_PRESSED_REPEAT:
    lv_label_set_text(label, "The last button event:\nLV_EVENT_LONG_PRESSED_REPEAT");
    break;
  default:
    break;
  }
}



// ESP-NOW for espnow_link.cpp
static bool espNowSend(const uint8_t mac[6], const uint8_t *data, size_t len) {
  return esp_now_send(mac, data, len) == ESP_OK;
}

static bool espNowReplacePeer(const uint8_t from[6], const uint8_t to[6]) {
  // The broadcast address always stays: it finds every OSSM
  if (memcmp(from, BROADCAST_ADDRESS, 6) != 0 && memcmp(from, to, 6) != 0 && esp_now_is_peer_exist(from)) esp_now_del_peer(from);
  if (esp_now_is_peer_exist(to)) return true;
  esp_now_peer_info_t peer = {};
  peer.channel = 0;  // the current channel, which follows the OSSM
  peer.encrypt = false;
  memcpy(peer.peer_addr, to, 6);
  if (esp_now_add_peer(&peer) != ESP_OK) {
    LogDebug("Failed to add new peer");
    return false;
  }
  LogDebugFormatted("New peer added successfully, OSSM address: %02X:%02X:%02X:%02X:%02X:%02X\n", to[0], to[1],
                    to[2], to[3], to[4], to[5]);
  return true;
}

// Proves that this remote knows the OSSM's access key (docs/device-link.md)
static bool espNowProve(const uint8_t *data, size_t len, uint8_t out[DEVICE_PROOF_SIZE]) {
  uint8_t key[crypto_auth_hmacsha256_KEYBYTES], proof[crypto_auth_hmacsha256_BYTES];
  static_assert(sizeof(key) == 32, "ossm_link.h");
  if (!ossmLinkKey(key)) return false;
  crypto_auth_hmacsha256(proof, data, len, key);
  memcpy(out, proof, DEVICE_PROOF_SIZE);
  memset(key, 0, sizeof(key));
  return true;
}

// WiFi task: only hands the packet over, the UI is updated in loop()
void OnDataRecv(const uint8_t *mac, const uint8_t *incomingData, int len) {
  espNowLinkReceive(mac, incomingData, len, millis());
}

// ossm-rs: whether the OSSM has this remote's values. After switching the
// remote on it keeps its own until something is changed or started here, as
// another app (OST, the viewer) may be running it.
static bool settingsSent = false;
static void sendAllSettings();

// Pulled out from the menu: this remote keeps showing its depth
// and stroke, but the OSSM gets 0 for both, whatever sends them, until START
static bool pulledOut = false;

// With the device link: a setting goes in the session, and Off until the OSSM
// confirms it. Starting: pagesStart().
static bool sendDevice(int command, float value) {
  uint32_t now = millis();
  switch (command) {
    case CMD_OFF: espNowLinkStop(now); return true;
    case CMD_SPEED: return settings.set(MachineSetting::Speed, (int)value, now);
    case CMD_DEPTH: return settings.set(MachineSetting::Depth, (int)value, now);
    case CMD_STROKE: return settings.set(MachineSetting::Stroke, (int)value, now);
    case CMD_SENSATION: return settings.set(MachineSetting::Sensation, (int)value, now);
    case CMD_PATTERN_ENGINE: return settings.set(MachineSetting::Pattern, (int)value, now);
    default: return false;
  }
}

// Sends a command to the OSSM; false if not connected or not sent
bool SendCommand(int Command, float Value) {
  if (deviceLink()) return sendDevice(Command, Value);
  // Until its first heartbeat it may have the device link: then the remote
  // must not send its own settings
  if (ossmRs() && espNowLinkHeartbeatKind() == EspNowHeartbeat::None && Command != CMD_OFF) return false;
  if (!settingsSent && profile().resyncOnConnect && Command != CMD_OFF && espNowLinkPaired()) sendAllSettings();
  if (pulledOut && (Command == CMD_DEPTH || Command == CMD_STROKE)) Value = 0;
  return espNowLinkSend(Command, Value);
}

// What the knobs did before says nothing now
static void clearEncoders()
{
  for (ESP32Encoder *encoder : {&encoder1, &encoder2, &encoder3, &encoder4}) encoder->setCount(0);
  encoder4_enc = 0;
}

void connectbutton(lv_event_t * e)
{
  if (!espNowLinkConnected(millis())) homeWifiSearch();
  espNowLinkSearch();
}

// Without a network only a "WiFi setup" button, else the WiFi checkbox,
// its status and a small "Setup" button to change the network
void showWifiOption(bool configured)
{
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

// The WiFi option in the settings screen:
// - no src/wifi_secrets.h: hidden
// - checking or not reachable: greyed out, direct only
// - reachable: home WiFi (ticked) or direct (unticked)
static bool improvPanel = false;
static ImprovCredentials improvNetwork;
static bool resyncWifi = false;

// Older firmware only learns over Bluetooth whether to use the WiFi. With the
// WiFi commands of the device link wifi_flow.h does it.
static bool wifiByBluetooth() {
  if (!pagesUsed()) return true;
  if (!espNowLinkConnected(millis()) || espNowLinkHeartbeatKind() == EspNowHeartbeat::None) return false;
  return !device.link || (device.known && !(device.status.features & DEVICE_FEATURE_WIFI));
}
static bool flowActive();
static bool flowBlocksStart();

void updateWifiStatus()
{
  if (improvPanel) return;
  static HomeWifiAvailability previous = HomeWifiAvailability::NotConfigured;
  static bool first = true;
  HomeWifiAvailability availability = homeWifiAvailability();

  if (first || availability != previous) {
    bool configured = availability != HomeWifiAvailability::NotConfigured;
    showWifiOption(configured);
    if (availability == HomeWifiAvailability::Available) {
      lv_obj_clear_state(ui_homewifi, LV_STATE_DISABLED);
    } else {
      lv_obj_add_state(ui_homewifi, LV_STATE_DISABLED);
    }
    // Sync with the OSSM once the home WiFi is known: send the choice, and
    // read its patterns, address and control code
    // (with home WiFi in use it syncs below, when the connection comes up)
    if (availability == HomeWifiAvailability::Unavailable && home_wifi && !pagesUsed()) {
      ossmLinkSync(OssmLinkMode::Keep);
    }
    previous = availability;
    first = false;
  }
  // Home WiFi chosen: sync when the connection comes up (also after a check)
  static bool synced = false;
  if (!homeWifiInUse() || resyncWifi) synced = resyncWifi = false;
  if (homeWifiInUse() && !synced && home_wifi && !homeWifiInsisted() && !flowActive() && wifiByBluetooth()) {
    synced = true;
    ossmLinkSync(OssmLinkMode::Home);
  }

  const char *status;
  switch (availability) {
    case HomeWifiAvailability::Checking: status = "Checking WiFi..."; break;
    case HomeWifiAvailability::Unavailable: status = "WiFi not found: direct"; break;
    case HomeWifiAvailability::Available:
      status = ossmLinkStatus();
      if (status[0] == '\0') status = home_wifi ? "Home WiFi" : "Tick to use WiFi";
      break;
    default: status = ""; break;
  }

  static char shown[48] = "";
  if (strcmp(status, shown) != 0) {
    strlcpy(shown, status, sizeof(shown));
    lv_label_set_text(ui_wifistatus, shown);
  }
}

void savesettings(lv_event_t * e)
{

  m5prf.begin("m5-ctnr", false); //open NVS-storage container/session. False means that it's used it in read+write mode. Set true to open or create the namespace in read-only mode.

  if(lv_obj_has_state(ui_vibrate, LV_STATE_CHECKED) == 1){
    m5prf.putBool("Vibrate", true); //NSV-storage write true to key "Vibrate"
	}else if(lv_obj_has_state(ui_vibrate, LV_STATE_CHECKED) == 0){
    m5prf.putBool("Vibrate", false);
	}

  if(lv_obj_has_state(ui_lefty, LV_STATE_CHECKED) == 1){
    m5prf.putBool("Lefty", true); // ui_lefty in SL-Studio code is actually Touch-enable toggle
	}else if(lv_obj_has_state(ui_lefty, LV_STATE_CHECKED) == 0){
    m5prf.putBool("Lefty", false);
	}

  // Home WiFi or direct: switch this remote and tell the OSSM
  bool home_wifi_new = lv_obj_has_state(ui_homewifi, LV_STATE_CHECKED);
  // Only when the home WiFi is reachable; the checkbox is greyed out otherwise.
  // Also retried when the OSSM did not take it last time (e.g. it was on too long).
  // The screens of pages.h change it under Connections instead.
  bool wifi_choice = !pagesUsed() && homeWifiAvailability() == HomeWifiAvailability::Available;
  if(wifi_choice && (home_wifi_new != home_wifi || !ossmLinkSucceeded())){
    home_wifi = home_wifi_new;
    homeWifiSetEnabled(home_wifi);  // stores it too
    // Home WiFi: sent once the remote joined the network (updateWifiStatus)
    if (!home_wifi) ossmLinkSync(OssmLinkMode::Direct);
    else if (homeWifiInUse()) ossmLinkSync(OssmLinkMode::Home);
  }

	if(lv_obj_has_state(ui_ejectaddon, LV_STATE_CHECKED) == 1){
    m5prf.putBool("ejectAddon", true);  
	}else if(lv_obj_has_state(ui_ejectaddon, LV_STATE_CHECKED) == 0){
    m5prf.putBool("ejectAddon", false);
	}

  //read darkmode saved setting to force reboot for theme change
  bool theme_Change_Previous = false;
  bool theme_Change_New = false;
  theme_Change_Previous = m5prf.getBool("Darkmode", true);

  if(lv_obj_has_state(ui_darkmode, LV_STATE_CHECKED) == 1){
    theme_Change_New = true;
    m5prf.putBool("Darkmode", true);
	}else if(lv_obj_has_state(ui_darkmode, LV_STATE_CHECKED) == 0){
    theme_Change_New = false;
    m5prf.putBool("Darkmode", false);
	}

  m5prf.end(); //close storage container/session.
  delay(100);

  if(theme_Change_Previous != theme_Change_New){
    vibrate(225,75);
    ESP.restart(); //reboot is only required to change themes, you don't need to restart for settings to save with NVS.
  }else{
    vibrate(225,75);
  }
}

void screenmachine(lv_event_t * e)
{
  if (lv_scr_act() == ui_Start){
    st_screens = ST_UI_START;
  } else if (pagesUsed() && pagesCurrent() != Page::Control){
    st_screens = ST_UI_PAGES;
  } else if (lv_scr_act() == ui_Home){
    st_screens = ST_UI_HOME;
    // Turns made in a menu do not count here
    if (pagesUsed()) for (ESP32Encoder *encoder : {&encoder1, &encoder2, &encoder3, &encoder4}) encoder->setCount(0);
    // With the device link the slider may be older than the OSSM's speed
    if (!deviceLink()) speed = lv_slider_get_value(ui_homespeedslider);
    LogDebug(speedenc);
    LogDebug(speed);

    lv_slider_set_range(ui_homedepthslider, 0, maxdepthinmm);
    lv_slider_set_range(ui_homestrokeslider, 0, maxdepthinmm);

            
  } else if (lv_scr_act() == ui_Menue){
    st_screens = ST_UI_MENUE;
  } else if (lv_scr_act() == ui_Pattern){
    st_screens = ST_UI_PATTERN;
  } else if (lv_scr_act() == ui_Torqe){
    st_screens = ST_UI_Torqe;
    torqe_f = lv_slider_get_value(ui_outtroqeslider);
    torqe_f_enc = fscale(50, 200, 0, Encoder_MAP, torqe_f, 0);
    encoder1.setCount(torqe_f_enc);

    torqe_r = lv_slider_get_value(ui_introqeslider);
    torqe_r_enc = fscale(20, 200, 0, Encoder_MAP, torqe_r, 0);
    encoder4.setCount(torqe_r_enc);

  } else if (lv_scr_act() == ui_EJECTSettings){
    st_screens = ST_UI_EJECTSETTINGS;
  } else if (lv_scr_act() == ui_Settings){
    st_screens = ST_UI_SETTINGS;
  }
}

void ejectcreampie(lv_event_t * e){
  if(EJECT_On == true){
    lv_obj_clear_state(ui_HomeButtonL, LV_STATE_CHECKED);
    EJECT_On = false;
  } else if(EJECT_On == false){
    lv_obj_clear_state(ui_HomeButtonL, LV_STATE_CHECKED);
    depth = 0;
    speed = 0;
    stroke = 0;
    SendCommand(CMD_SETUP_D_I, 0.0);
    SendCommand(CMD_DEPTH, depth);
    screenmachine(e);
    EJECT_On = true;
  } 
}

void savepattern(lv_event_t * e){
  if (deviceLink()) {
    // Shown by followDevice()
    SendCommand(CMD_PATTERN_ENGINE, lv_roller_get_selected(ui_PatternS));
    return;
  }
  pattern = lv_roller_get_selected(ui_PatternS);
  lv_roller_get_selected_str(ui_PatternS, patternstr, sizeof(patternstr));
  lv_label_set_text(ui_HomePatternLabel,patternstr);
  LogDebug(pattern);
  // ossm-rs: its own list by index (CMD_PATTERN_ENGINE); OSSM-Stroke: CMD_PATTERN
  SendCommand(profile().patternCommand, (float)pattern);
}

// Index of `name` among the '\n' separated `names`, or -1
static int patternIndex(const char *names, const char *name)
{
  size_t len = strlen(name);
  int index = 0;
  for (const char *line = names; ; index++) {
    const char *end = strchr(line, '\n');
    size_t lineLen = end ? (size_t)(end - line) : strlen(line);
    if (len > 0 && lineLen == len && strncmp(line, name, len) == 0) return index;
    if (!end) return -1;
    line = end + 1;
  }
}

// ossm-rs: every pattern of the OSSM (read over Bluetooth), or else the
// remote's copy of the same list. OSSM-Stroke: its own list, as in 2.2.0.
// Keeps the selected pattern if the new list has it.
void applyPatterns()
{
  static char applied[512] = "";
  char names[512];
  if (!ossmRs() || !ossmLinkPatterns(names, sizeof(names))) strlcpy(names, profile().patterns, sizeof(names));
  if (strcmp(names, applied) == 0) return;
  strlcpy(applied, names, sizeof(applied));

  if (deviceLink()) {
    // The OSSM says which one: followDevice() selects it in the new list
    lv_roller_set_options(ui_PatternS, names, LV_ROLLER_MODE_NORMAL);
    patternstr[0] = '\0';
    return;
  }

  // The pattern chosen last (not what the roller may show unsaved)
  char selected[sizeof(patternstr)];
  strlcpy(selected, patternstr, sizeof(selected));
  lv_roller_set_options(ui_PatternS, names, LV_ROLLER_MODE_NORMAL);

  int index = patternIndex(names, selected);
  lv_roller_set_selected(ui_PatternS, index < 0 ? profile().initialPattern : index, LV_ANIM_OFF);
  int previous = pattern;
  pattern = lv_roller_get_selected(ui_PatternS);
  lv_roller_get_selected_str(ui_PatternS, patternstr, sizeof(patternstr));
  lv_label_set_text(ui_HomePatternLabel, patternstr);
  // ossm-rs: the same pattern may now have another index
  if (ossmRs() && settingsSent && pattern != previous) SendCommand(CMD_PATTERN_ENGINE, (float)pattern);
}

// After the OSSM was found, or came back (it may have restarted): it gets the
// remote's pattern and values, so both show the same (ossm-rs)
static void sendAllSettings()
{
  settingsSent = true;
  SendCommand(profile().patternCommand, (float)pattern);
  SendCommand(CMD_DEPTH, depth);
  SendCommand(CMD_STROKE, stroke);
  SendCommand(CMD_SENSATION, sensation);
  SendCommand(CMD_SPEED, speed);
}

// The OSSM's limits: ossm-rs from every heartbeat (max speed, travel measured
// when homing); OSSM-Stroke from the pairing packet as in 2.2.0
static void applyLimits()
{
  if (deviceLink()) return;  // from the status, see followDevice()
  float maxSpeed = espNowLinkMaxSpeed();
  float travel = espNowLinkTravel();
  if (!profile().limitsFromHeartbeat) {
    if (!espNowLinkPaired()) return;
    maxSpeed = ossmStrokeSpeedLimit(speedlimit, espNowLinkPairingSpeed());
    travel = espNowLinkPairingTravel();
  } else {
    // The user's own limits on this remote
    maxSpeed = floorf(maxSpeed * speed_cap / 100);
    travel = floorf(travel * depth_cap / 100);
  }
  if (maxSpeed > 0 && maxSpeed != speedlimit) {
    speedlimit = maxSpeed;
    lv_slider_set_range(ui_homespeedslider, 0, speedlimit);
    if (speed > speedlimit) speed = speedlimit;
  }
  if (travel > 0 && travel != maxdepthinmm) {
    maxdepthinmm = travel;
    lv_slider_set_range(ui_homedepthslider, 0, maxdepthinmm);
    lv_slider_set_range(ui_homestrokeslider, 0, maxdepthinmm);
    if (depth > maxdepthinmm) depth = maxdepthinmm;
    if (stroke > maxdepthinmm) stroke = maxdepthinmm;
  }
}

// Shows pattern `index` of the OSSM's list
static void showPattern(int index)
{
  bool listed = index < (int)lv_roller_get_option_count(ui_PatternS);
  if (index != pattern || patternstr[0] == '\0') {
    pattern = index;
    if (listed) {
      lv_roller_set_selected(ui_PatternS, index, LV_ANIM_OFF);
      lv_roller_get_selected_str(ui_PatternS, patternstr, sizeof(patternstr));
    } else {
      // The list of a newer OSSM is not read yet
      snprintf(patternstr, sizeof(patternstr), "Pattern %d", index + 1);
    }
    lv_label_set_text(ui_HomePatternLabel, patternstr);
  }
  if (listed && (int)lv_roller_get_selected(ui_PatternS) != index) lv_roller_set_selected(ui_PatternS, index, LV_ANIM_OFF);
}

// `pulling`: the OSSM is being pulled out, with a speed for just that.
// Reads the machine's status and shows its settings. Sends nothing.
static void followDevice(bool pulling)
{
  uint32_t now = millis();
  device = espNowLinkDevice(now);
  startStop.update(device, now);

  uint32_t dragged = 0;
  if (lv_slider_is_dragged(ui_homespeedslider) || pulling) dragged |= MACHINE_SETTING_BIT(MachineSetting::Speed);
  if (lv_slider_is_dragged(ui_homedepthslider)) dragged |= MACHINE_SETTING_BIT(MachineSetting::Depth);
  if (lv_slider_is_dragged(ui_homestrokeslider)) {
    // Its two ends
    dragged |= MACHINE_SETTING_BIT(MachineSetting::Depth) | MACHINE_SETTING_BIT(MachineSetting::Stroke);
  }
  if (lv_slider_is_dragged(ui_homesensationslider)) dragged |= MACHINE_SETTING_BIT(MachineSetting::Sensation);

  settings.setCaps(speed_cap, depth_cap);
  settings.setOssmLimits(ossmView.limits[0], ossmView.limits[1], ossmView.limits[2]);
  settings.lock(machineHeldByOther(device));
  if (settings.follow(device, dragged, now)) {
    clearEncoders();
    pulledOut = false;
  }
  if (!deviceLink() || !settings.known()) return;

  int highestSpeed = settings.limit(MachineSetting::Speed), deepest = settings.limit(MachineSetting::Depth);
  if (highestSpeed > 0 && highestSpeed != speedlimit) {
    speedlimit = highestSpeed;
    lv_slider_set_range(ui_homespeedslider, 0, speedlimit);
  }
  if (deepest > 0 && deepest != maxdepthinmm) {
    maxdepthinmm = deepest;
    lv_slider_set_range(ui_homedepthslider, 0, maxdepthinmm);
    lv_slider_set_range(ui_homestrokeslider, 0, maxdepthinmm);
  }
  speed = settings.value(MachineSetting::Speed);
  depth = settings.value(MachineSetting::Depth);
  stroke = settings.value(MachineSetting::Stroke);
  sensation = settings.value(MachineSetting::Sensation);
  showPattern(settings.value(MachineSetting::Pattern));
}

// Follows the detected firmware: menu, fourth value, pattern list and command
static bool onboardingActive();
static void applyFirmware(bool force)
{
  char names[8];
  OssmFirmware detected = ossmDetectFirmware(espNowLinkHeartbeatKind(), ossmLinkPatterns(names, sizeof(names)), firmware);
  if (detected == firmware && !force) return;
  if (detected != firmware && detected != OssmFirmware::Unknown) {
    m5prf.begin("m5-ctnr", false);
    m5prf.putUChar("Firmware", (uint8_t)detected);
    m5prf.end();
    LogDebugFormatted("OSSM firmware: %s\n", detected == OssmFirmware::OssmRs ? "ossm-rs" : "OSSM-Stroke");
  }
  firmware = detected;
  // The first start uses them before it is known what the OSSM runs
  pagesUse(ossmRs() || (firmware == OssmFirmware::Unknown && onboardingActive()));
  applyPatterns();
}

static bool liveViewer(char *url, size_t size) {
  return pagesUsed() && home_wifi && espNowLinkConnected(millis()) && ossmWsViewerUrl(url, size);
}

static void showViewerQr(lv_event_t *) {
  char url[OSSM_LINK_URL_SIZE];
  if (liveViewer(url, sizeof(url))) overlayShowViewer(url);
}

// Whether the WiFi setup panel is shown
static bool setupPanel = false;

static void startWifiSetup(lv_event_t * e)
{
  // They share the address
  webSettingsClose();
  pairingClose();
  remoteUpdateClose();
  homeWifiInsist(false);
  wifiSetupStart();
  overlayShowWifiSetup(wifiSetupJoinQr(), wifiSetupApSsid(), wifiSetupApPassword(), WIFI_SETUP_ADDRESS);
  setupPanel = true;
}

// Whether the update panel is shown
static bool updatePanel = false;

static void updateButtonPressed()
{
  if (remoteUpdateState() == RemoteUpdateState::Available) remoteUpdateInstall();
  else remoteUpdateCheck();
}

static void showUpdateProgress()
{
  char text[96];
  remoteUpdateText(text, sizeof(text));
  RemoteUpdateState state = remoteUpdateState();
  if (remoteUpdateBusy()) {
    size_t len = strlen(text);
    snprintf(text + len, sizeof(text) - len, "  %d%%", remoteUpdateProgress());
  }
  const char *button = nullptr;
  if (state == RemoteUpdateState::Available) button = T_UPDATE_INSTALL;
  else if (state != RemoteUpdateState::Checking && !remoteUpdateBusy()) button = T_UPDATE_CHECK;
  overlaySetUpdate(text, button, remoteUpdateBusy() ? remoteUpdateProgress() : -1, remoteUpdateBusy());
}

// During an upload, which holds up loop(): only draws, handles no touches
static void drawUpdateProgress()
{
  showUpdateProgress();
  lv_refr_now(NULL);
}

static bool needWifi(const char *title, void (*then)());

static void startUpdate(lv_event_t * e)
{
  webSettingsClose();  // they share the address
  if (!needWifi("Update", []() { startUpdate(nullptr); })) return;
  if (!remoteUpdateOpen()) {
    overlayShowMessage("Update", "The update page could not open. Try again in a moment.");
    return;
  }
  char address[40];
  snprintf(address, sizeof(address), "http://%s", WiFi.localIP().toString().c_str());
  overlayShowUpdate(APP_VERSION, address, remoteUpdateCode(), updateButtonPressed);
  updatePanel = true;
  showUpdateProgress();
}

static void clearButtonPresses()
{
  mxclick_short_waspressed = false;
  click2_short_waspressed = false;
  click3_short_waspressed = false;
  click3_long_waspressed = false;
  click3_long_released = false;
  click3_double_waspressed = false;
}

// Closing the WiFi setup panel ends the setup, closing the update panel its page
static void cancelImprov() {
  if (!improvPanel) return;
  // The network works: updateImprov() goes on with it
  if (improvState() == ImprovState::Saved || improvState() == ImprovState::Done) return;
  improvCancel();
  homeWifiTestEnd();
  memset(&improvNetwork, 0, sizeof(improvNetwork));
  improvPanel = false;
  resyncWifi = true;
}

static void overlayClosed()
{
  cancelImprov();
  // Opened only for this, and the OSSM may be on another channel
  if (homeWifiInsisted()) webSettingsClose();
  updatePanel = false;
  remoteUpdateClose();
  pairingClose();
  setupPanel = false;
  if (wifiSetupActive()) wifiSetupStop();
}

// The connection status at the top of the Home screen; tap it for the viewer QR code
void updateHomeStatus()
{
  if (pagesUsed()) return;  // pages.cpp shows it
  bool connected = espNowLinkConnected(millis());
  char text[40];
  snprintf(text, sizeof(text), "%s%s", homeWifiInUse() ? LV_SYMBOL_WIFI " " : "", connected ? "OSSM" : "No OSSM");
  static char shown[40] = "";
  if (strcmp(text, shown) != 0) {
    strlcpy(shown, text, sizeof(shown));
    lv_label_set_text(ui_connect, shown);
    lv_obj_set_style_text_color(ui_connect, connected ? lv_color_hex(0x5fd38d) : lv_color_hex(0x9a9a9a), 0);
  }
}

void homebuttonmevent(lv_event_t * e){
  LogDebug("HomeButton");
  // The OSSM's state from its last ack
  if (!espNowLinkOssmOn()) {
    SendCommand(CMD_ON, 0.0);
  } else {
    SendCommand(CMD_OFF, 0.0);
  }
}

// ---- The screens of pages.h (ossm-rs) ----

// The M5 without the board with the knobs, keys and battery: its pins then
// float, and a key would seem to be held. That board pulls the keys down and
// the lines of the knobs up, each with 10k. With only the M5's own weak
// pull-down on those lines, all of them low means that there is no board.
// Not the third knob: its pins are the M5's red port, for I2C.
static const int BOARD_LINES[] = {ENC_1_CLK, ENC_1_DT, ENC_2_CLK, ENC_2_DT, ENC_4_CLK, ENC_4_DT};
static volatile bool boardThere = false;

static bool boardLines() {
  for (int pin : BOARD_LINES)
    if (digitalRead(pin) == HIGH) return true;
  return false;
}

// `testing`: only the pull-down. Else also the pull-up, as ESP32Encoder leaves them.
static void boardPulls(bool testing) {
  for (int pin : BOARD_LINES) gpio_set_pull_mode((gpio_num_t)pin, testing ? GPIO_PULLDOWN_ONLY : GPIO_PULLUP_PULLDOWN);
}

static void boardTest() {
  boardPulls(true);
  delay(1);
  boardThere = boardLines();
  // Without a board they stay ready to see one
  if (boardThere) boardPulls(false);
}

// It can come and go while the M5 is on USB. With the battery that is on it
// there is nothing to test, so the knobs in use are left alone.
static void boardUpdate(int battery) {
  static unsigned long testedAt = 0;
  if (!boardThere) {
    if (!boardLines()) return;
    boardThere = true;
    boardPulls(false);
    log_i("Remote PCB: connected");
  } else if (battery <= 0 && millis() - testedAt > 3000) {
    testedAt = millis();
    boardTest();
    if (!boardThere) log_i("Remote PCB: gone");
  }
}

#ifdef ARDUINO_M5STACK_CORES3
static void keyPins() {
  for (OneButton *key : {&Button1, &Button2, &Button3}) pinMode(key->pin(), INPUT_PULLDOWN);
}
static bool controlsThere() { return true; }
#else
// The Core2's key pins have no pull-down. Once seen the board counts as there,
// so STOP is never ignored after that.
static void keyPins() {}
static bool controlsThere() {
  static volatile bool seen = false;
  if (boardThere) seen = true;
  return seen;
}
#endif
static bool keyDown(OneButton &key) { return digitalRead(key.pin()) == HIGH && controlsThere(); }

static int batteryLevel = -1;
static bool batteryCharging = false;
static BatteryFull batteryFull;
// The battery is on that board; an M5 with one of its own still shows it
static bool batteryMissing() { return batteryLevel <= 0 && !boardThere; }

// The show in OST moves the OSSM, as far as known: while the connection is
// lost it may still do so, and the middle key stays STOP
static OstState ost;
static bool showActive = false;


static SelfStop selfStop;

// The menu requested retraction, once the OSSM stands still; 0 no
static unsigned long pullOutAsked = 0;

// START was sent, and its status still says that the machine stands still
static bool startPending() {
  const MachineState now = machineState(device);
  return deviceLink() && !startStop.saysStart() && (now == MachineState::Ready || now == MachineState::Paused);
}

// After an error with the motor off nothing moves, whatever its pattern thinks
static bool somethingRuns() {
  return espNowLinkRunning(millis()) || startPending() || pullOutAsked || showActive || (ossmView.playing && !(ossmView.motorOff && ossmView.fault[0])) || ossmView.pulling;
}

// The middle key stops: also while an OSSM that is still heard does not say
// what it does
static bool middleStops() {
  return somethingRuns() || (deviceLink() && !startStop.saysStart() && espNowLinkConnected(millis()));
}

static unsigned long improvOpened;
static bool waitingForImprov;
static void useNewWifi(const char *ssid, const char *password, bool tested);

static void startImprovSetup() {
  if (somethingRuns() || improvPanel || flowActive()) return;
  if (improvState() != ImprovState::Idle && improvState() != ImprovState::Done && improvState() != ImprovState::Error) {
    overlayShowMessage("Bluetooth busy", "Closing the previous session. Try again in a moment.");
    return;
  }
  waitingForImprov = true;
  improvPanel = true;
  improvOpened = millis();
  ossmLinkStartImprov();
  overlayShowMessage("Improv via BLE", "Starting Bluetooth... Keep the OSSM stopped during setup.");
}

static void updateImprov() {
  if (!improvPanel) return;
  ImprovState state = improvState();
  if (state == ImprovState::Done || state == ImprovState::Error) {
    improvPanel = false;
    if (state == ImprovState::Done && improvNetwork.ssid[0]) {
      overlayHide();
      useNewWifi(improvNetwork.ssid, improvNetwork.password, true);
    }
    memset(&improvNetwork, 0, sizeof(improvNetwork));
    if (state != ImprovState::Done) overlayShowMessage("Improv", "Bluetooth could not start. Try again or use the QR code.");
    return;
  }
  if (somethingRuns() || millis() - improvOpened >= 120000) {
    cancelImprov();
    overlayHide();
    return;
  }
  if (improvTake(improvNetwork)) {
    waitingForImprov = false;
    homeWifiTest(improvNetwork.ssid, improvNetwork.password);
    overlayShowMessage("Improv via BLE", "Checking the new WiFi network...");
  } else if (state == ImprovState::Joining) {
    const WifiTest result = homeWifiTested();
    if (result == WifiTest::Works) {
      // Now the OSSM, once this Bluetooth session is over
      homeWifiTestEnd();
      improvResult(true);
    } else if (result != WifiTest::Running) {
      homeWifiTestEnd();
      memset(&improvNetwork, 0, sizeof(improvNetwork));
      improvResult(false);
      improvOpened = millis();
      overlayShowMessage("WiFi failed", "Nothing was changed. Check the name and password and try again via Improv.");
    }
  } else if (state == ImprovState::Ready && waitingForImprov) {
    waitingForImprov = false;
    improvOpened = millis();
    overlayShowMessage("Improv via BLE", IMPROV_INSTRUCTIONS);
  }
}

// With the device link from its status, else over WiFi
static MachineFault currentFault() {
  if (deviceLink()) return machineState(device) == MachineState::Fault ? device.status.fault : MachineFault::None;
  const char *fault = ossmView.fault;
  return !fault[0] ? MachineFault::None
         : !strcmp(fault, "tracking") ? MachineFault::Tracking
         : !strcmp(fault, "motor_unresponsive") ? MachineFault::MotorUnresponsive
         : !strcmp(fault, "motor_power_cycle") ? MachineFault::MotorPowerCycle
                                               : MachineFault::BoardSetup;
}

static void showFault() {
  const MachineFault fault = currentFault();
  if (fault == MachineFault::HomingFailed) {
    overlayShowMessage("Calibration failed", "The OSSM could not find the ends of its rail. Check that the rod moves freely, then press START to try again.");
    return;
  }
  overlayShowMessage("OSSM error", fault == MachineFault::Tracking ? "The OSSM lost track of the rod and switched the motor off. Check the motor and the rod, then switch the OSSM off and on."
                                   : fault == MachineFault::MotorUnresponsive ? "The motor does not answer. Check its power and cable, then switch the OSSM off and on."
                                   : fault == MachineFault::MotorPowerCycle ? "Switch the power of the motor and the OSSM off and on."
                                                                         : "The OSSM cannot move until it is switched off and on.");
}

// Stopped, but not by this remote: START comes back by itself
static void checkSelfStop() {
  bool known = ossmView.known && (ossmView.phase == TorquePhase::Ready || ossmView.phase == TorquePhase::Busy);
  // With the device link the OSSM says itself that it stopped. Only a pattern
  // that goes on with the motor off still needs a STOP, and only this remote's.
  bool on = !deviceLink() ? espNowLinkOssmOn()
                          : ossmView.playing && ossmView.motorOff && machineState(device) == MachineState::Active &&
                                (device.status.flags & DEVICE_FLAG_YOU);
  if (selfStop.add(on && !ossmView.pulling, known, ossmView.playing, ossmView.motorOff, ossmView.fault[0], millis())) {
    // As STOP does, in case its pattern still thinks it plays
    SendCommand(CMD_OFF, 0.0);
    espNowLinkOssmStopped();
  }
  static bool told = false;
  if (deviceLink()) known = device.known;
  const bool fault = currentFault() != MachineFault::None;
  if (known && fault && !told && !overlayVisible() && !updatePanel) {
    told = true;
    showFault();
  } else if (known && !fault) {
    told = false;
  }
}

static constexpr unsigned long stopped_ms = 2500;  // Prevent an accidental restart
static unsigned long stoppedAt = 0;
static bool stoppedShow = false;
static bool justStopped() { return stoppedAt != 0 && millis() - stoppedAt < (unsigned long)stopped_ms; }

// A line on Control for a moment
static char notice[48] = "";
static unsigned long noticeAt = 0;
static void showNotice(const char *text) {
  strlcpy(notice, text, sizeof(notice));
  noticeAt = momentNow();
}

static void saveInt(const char *key, int value) {
  m5prf.begin("m5-ctnr", false);
  m5prf.putInt(key, value);
  m5prf.end();
}

// ---- Limits: which one holds a setting, and raising it ----

static LimitTries limitTries;
enum LimitBy : uint8_t { LIMIT_OWN, LIMIT_OSSM, LIMIT_MACHINE, LIMIT_FORCE };
static int limitAsked = 0;  // its setting and LimitBy, for limitTries
static int limitTo = 0;     // percent
// Raising one in the OSSM: until it says so
static int raisingLimit = -1;
static unsigned long raisingAt = 0;

static const char *const LIMIT_SETTINGS[] = {"Speed", "Depth", "Stroke"};

static void keepLimit() { limitTries.kept(limitAsked, millis()); }

static void raiseLimit() {
  const int which = limitAsked >> 2;
  if ((limitAsked & 3) == LIMIT_OSSM) {
    if (somethingRuns()) return showNotice("Not raised: press STOP first");
    raisingLimit = which;
    raisingAt = millis();
    ossmWsRaiseLimit(which, limitTo);
    return showNotice("Raising the limit...");
  }
  if (which == 0) saveInt("SpeedCap", speed_cap = limitTo);
  else saveInt("DepthCap", depth_cap = limitTo);
  // Only the limit: what is set now stays
  if (deviceLink()) settings.setCaps(speed_cap, depth_cap);
  else applyLimits();
  char text[sizeof(notice)];
  snprintf(text, sizeof(text), "%s limit is now %d%%", LIMIT_SETTINGS[which], limitTo);
  showNotice(text);
}

// `by` holds speed, depth or stroke at `percent` (-1 unknown)
static void limitReached(MachineSetting setting, LimitBy by, int percent) {
  const int which = (int)setting;
  if (which > 2 || !pagesUsed()) return;
  const int what = which << 2 | by;
  const LimitTry action = limitTries.push(what, millis());
  if (action == LimitTry::None) return;
  const char *name = LIMIT_SETTINGS[which];
  char text[sizeof(notice)];
  if (by == LIMIT_MACHINE) snprintf(text, sizeof(text), "%s: the most this OSSM can do", name);
  else if (by == LIMIT_FORCE) snprintf(text, sizeof(text), "Torque force %d%% limits the speed", ossmView.force);
  else if (percent < 0) snprintf(text, sizeof(text), "%s: a limit set in the OSSM", name);
  else snprintf(text, sizeof(text), by == LIMIT_OWN ? "%s limit of this remote: %d%%" : "%s limit of the OSSM: %d%%", name, percent);
  showNotice(text);
  vibrate(225, 75);
  if (action != LimitTry::Ask || by == LIMIT_MACHINE) return;

  limitAsked = what;
  limitTo = limitRaised(percent);
  char title[32], question[224], yes[16];
  snprintf(yes, sizeof(yes), "Set %d%%", limitTo);
  if (percent < 0) snprintf(title, sizeof(title), "%s limit", name);
  else snprintf(title, sizeof(title), "%s limit: %d%%", name, percent);
  if (by == LIMIT_FORCE) {
    snprintf(question, sizeof(question), "With Torque on, a force of %d%% allows at most %d%% of the speed. Raise Force for more speed: it then also pushes harder.",
             ossmView.force, percent);
    return pagesAskLimit(title, question, "Torque", false, []() { pagesOpen(Page::Torque); }, keepLimit);
  }
  if (by == LIMIT_OWN) {
    snprintf(question, sizeof(question), "Set on this remote%s. Keep this limit, or raise it to %d%%? Nothing goes faster or deeper until you turn the knob again.",
             which == 0 ? "" : ", for depth and stroke", limitTo);
    return pagesAskLimit(title, question, yes, true, raiseLimit, keepLimit);
  }
  if (percent < 0) {
    return pagesAskLimit(title, "The OSSM itself has this limit, for every app and remote. Change it in its live view: Options, Safety limits. "
                                "With the home WiFi on you can also raise it here.", nullptr, false, nullptr, keepLimit);
  }
  if (somethingRuns()) {
    snprintf(question, sizeof(question), "The OSSM itself has this limit, for every app and remote. To raise it, press STOP first and turn the knob again.");
    return pagesAskLimit(title, question, nullptr, false, nullptr, keepLimit);
  }
  snprintf(question, sizeof(question), "Set in the OSSM, for every app and remote. Keep this limit, or raise it to %d%% for all of them?", limitTo);
  pagesAskLimit(title, question, yes, true, raiseLimit, keepLimit);
}

static void updateRaisingLimit() {
  if (raisingLimit < 0) return;
  char text[sizeof(notice)];
  if (ossmView.limits[raisingLimit] >= limitTo) {
    snprintf(text, sizeof(text), "%s limit of the OSSM is now %d%%", LIMIT_SETTINGS[raisingLimit], limitTo);
    showNotice(text);
  } else if (ossmView.message[0]) {
    showNotice(ossmView.message);
  } else if (millis() - raisingAt > 6000) {
    showNotice("No answer: the limit is not raised");
  } else {
    noticeAt = momentNow();
    return;
  }
  raisingLimit = -1;
}

static void updateHeldLimit() {
  MachineSetting setting;
  SettingLimit by;
  if (!settings.takeHeld(&setting, &by)) return;
  // By its answer only, or known from its own limits
  const bool said = by == SettingLimit::Ossm && settings.limitedBy(setting) == SettingLimit::Ossm;
  limitReached(setting, by == SettingLimit::Own ? LIMIT_OWN : by == SettingLimit::Ossm ? LIMIT_OSSM : LIMIT_MACHINE,
               by == SettingLimit::Ossm && !said ? -1 : settings.limitPercent(setting));
}

static void sendTakeOver() {
  const uint32_t now = millis();
  // Meanwhile it may have let go, or something moves again
  if (!deviceLink() || !startStop.saysStart()) return;
  if (!machineHeldByOther(device)) return showNotice("Press START");
  takeOver.sent(espNowLinkCommand(DEVICE_CMD_TAKE_OVER, 0, device.generation, now), device.generation, now);
  showNotice("Taking over...");
}

static void updateTakeOver() {
  updateHeldLimit();
  updateRaisingLimit();
  if (settings.takeRefused()) {
    char text[sizeof(notice)];
    snprintf(text, sizeof(text), startStop.saysStart() ? "%s controls: START to take over" : "%s controls: press STOP first",
             machineOperatorText(device));
    showNotice(text);
  }
  switch (takeOver.update(device, millis())) {
    case TakeOver::Result::None: break;
    case TakeOver::Result::Done:
      vibrate(200, 200);
      showNotice("You control it. Press START");
      break;
    case TakeOver::Result::Refused:
      noticeAt = 0;
      overlayShowMessage("Not taken over", "The OSSM was stopped, but did not stand still in time. Try again when it does.");
      break;
    case TakeOver::Result::NoAnswer:
      noticeAt = 0;
      overlayShowMessage("Not taken over", "The OSSM did not answer. Nothing was started. Try again.");
      break;
  }
  if (noticeAt != 0 && millis() - noticeAt > (takeOver.waiting() ? TAKE_OVER_WAIT_MS : 3000)) noticeAt = 0;
}

static void pagesStart() {
  if (ossmUpdateBusy() || takeOver.waiting()) return;
  if (flowBlocksStart()) {
    overlayShowMessage("Busy connecting", "Wait until the connection is ready, or cancel it under Menu, Connections, In progress.");
    return;
  }
  if (deviceLink()) {
    const uint32_t now = millis();
    // What the key says may have changed since it went down: then it stops
    if (!startStop.pressStarts(now)) espNowLinkStop(now);
    else if (machineHeldByOther(device)) pagesAskTakeOver(machineOperatorText(device), sendTakeOver);
    else if (settings.lowerToLimits(now) && settings.restoreRange(now)) {
      pulledOut = false;
      startStop.started(espNowLinkCommand(CMD_ON, 0.0, device.generation, now), now);
    }
    return;
  }
  if (ossmView.fault[0]) return showFault();  // the OSSM would refuse
  if (pulledOut) {
    pulledOut = false;
    SendCommand(CMD_DEPTH, depth);
    SendCommand(CMD_STROKE, stroke);
  }
  SendCommand(CMD_ON, 0.0);
}

static StopDoubleClick stopClicks;
static bool physicalStop = false, stopSent = false;
static void pagesRetract();
// This press of the key closed a panel: it does not open the next one
static bool panelClosed = false;

static void pagesStop() {
  if (!physicalStop) stopClicks.cancel();
  else stopSent = true;
  // Straight to the OSSM first, which pauses it whoever started it
  SendCommand(CMD_OFF, 0.0);
  takeOver.cancel();
  pullOutAsked = 0;
  ossmWsCancelPullOut();
  stoppedAt = momentNow();
  stoppedShow = showActive || (stoppedShow && ossmView.motorOff);
  if (deviceLink() && currentFault() != MachineFault::None && !panelClosed) showFault();
  if (!showActive) return;
  ostSend("stop", nullptr);
  if (ostPhase() != OstPhase::Connected) showActive = false;
}

// Out as far as it goes, and it stays there: the speed is kept, as it moves with it
static void pagesPullOut() {
  depth = 0;
  stroke = 0;
  SendCommand(CMD_DEPTH, depth);
  SendCommand(CMD_STROKE, stroke);
  vibrate(200, 200);
}

// Only once the OSSM confirmed the STOP: the Off is repeated until then, and
// would end the pulling out too
static void checkPullOut() {
  if (pullOutAsked == 0) return;
  if (deviceLink()) {
    const EspNowDevice now = espNowLinkDevice(millis());
    if (now.stopping || !now.known) {
      if (millis() - pullOutAsked < 2000) return;
      pullOutAsked = 0;
      pulledOut = false;
      settings.dropRange();
      overlayShowMessage("Pull out", "Not pulled out: the OSSM did not confirm that it stopped.");
      return;
    }
  }
  pullOutAsked = 0;
  ossmWsPullOut();
  ossmWsView(&ossmView);
}

static bool appsSupported = false;  // the OSSM lets apps in from here; its key comes with the WiFi setup

// Menu confirmation or a physical STOP double-click: all the way out, and it stays there
static void pagesRetract() {
  if (!somethingRuns() && !showActive && espNowLinkConnected(millis()) && ossmWsCanPullOut() && !ossmView.motorOff && !stoppedShow) {
    pulledOut = true;  // depth and stroke stay, for the next START
    if (deviceLink()) settings.keepRange();
    stoppedAt = 0;
    pullOutAsked = momentNow();
    checkPullOut();
    vibrate(200, 200);
    return;
  }
  overlayShowMessage("Pull out", "Unavailable. Check connection, control and motor status.");
}

static unsigned long motorOffAt = 0;
static bool pullOutContext() {
  return pagesUsed() && pagesCurrent() == Page::Control && !pagesPopupOpen() &&
         !overlayVisible() && !remoteUpdateBusy() && !ossmUpdateBusy() &&
         deviceLink() && !showActive && !stoppedShow && !pullOutAsked &&
         !ossmView.motorOff && !motorOffAt && !ossmView.pulling &&
         !ossmView.fault[0] && ossmWsCanPullOut();
}

static void checkStopClicks() {
  if (!stopClicks.tracking()) return;
  const uint32_t now = millis();
  const auto d = espNowLinkDevice(now);
  const bool allowed = d.known && !d.stopNotConfirmed && d.status.fault == MachineFault::None &&
      (d.status.op == MachineOperator::Free || (d.status.flags & DEVICE_FLAG_YOU)) &&
      pullOutContext();
  const bool still = d.known && !d.stopping && !(d.status.flags & DEVICE_FLAG_MOVING) &&
      (d.status.state == MachineState::Paused || d.status.state == MachineState::Ready) &&
      startStop.saysStart() && !somethingRuns();
  const bool waiting = stopClicks.pending();
  if (stopClicks.ready(now, d.generation, allowed, still)) pagesRetract();
  else if (waiting && !stopClicks.pending()) showNotice("Pull out cancelled");
}

// START/STOP held: stops, and switches the motor off, so the rod moves by hand
static void pagesMotorOff() {
  stopClicks.cancel();
  if (ossmUpdateBusy()) return;
  SendCommand(CMD_OFF, 0.0);  // pauses it at once, also without WiFi
  // A real stop: the next START begins from nothing
  pulledOut = false;
  settings.dropRange();
  pullOutAsked = 0;
  depth = 0;
  stroke = 0;
  SendCommand(CMD_DEPTH, depth);
  SendCommand(CMD_STROKE, stroke);
  if (showActive) {
    ostSend("stop", nullptr);
    if (ostPhase() != OstPhase::Connected) showActive = false;
  }
  stoppedAt = 0;  // no pulling out: that needs the motor
  if (ossmWsMotorOff()) {
    motorOffAt = momentNow();
    return;
  }
  overlayShowMessage("Motor still on", ossmView.phase == TorquePhase::NotPaired
                                           ? (appsSupported ? "Stopped. To switch the motor off from here, set up the WiFi again once: Menu, Connections."
                                                      : "Stopped. To switch the motor off from here, connect the OSSM once: Menu, Connections, Connect OST or OSSM.")
                                           : "Stopped, but switching the motor off needs a WiFi connection with the OSSM.");
}

static void checkMotorOff() {
  if (motorOffAt == 0) return;
  if (ossmView.motorOff) {
    motorOffAt = 0;
    // The OSSM sets its speed to 0 with this: show that, so START begins still
    speed = 0;
    SendCommand(CMD_SPEED, speed);
  } else if (millis() - motorOffAt > 4000) {
    motorOffAt = 0;
    overlayShowMessage("Motor off?", "The OSSM did not confirm that its motor is off. Check the OSSM.");
  }
}

// While it pulls out the knobs and sliders must not send it in again
static void holdKnobs() {
  static bool pulled = false;
  if (ossmView.pulling || pullOutAsked || pulled) {
    for (ESP32Encoder *encoder : {&encoder1, &encoder2, &encoder3}) encoder->setCount(0);
    lv_bar_set_start_value(ui_homestrokeslider, depth - stroke, LV_ANIM_OFF);
    lv_slider_set_value(ui_homestrokeslider, depth, LV_ANIM_OFF);
    lv_slider_set_value(ui_homedepthslider, depth, LV_ANIM_OFF);
  }
  // Started from elsewhere since: the knobs count again. Not at once, as the
  // OSSM's last answer may still be from the pulling out itself.
  static unsigned long quietAt = 0;
  if (ossmView.pulling || pullOutAsked || !espNowLinkRunning(millis())) quietAt = millis();
  else if (pulledOut && millis() - quietAt > 3000) {
    pulledOut = false;
    settings.dropRange();
  }
  // The result, or why it did not
  if (pulled && !ossmView.pulling && ossmView.message[0] && strcmp(ossmView.message, "Pulled out") != 0 &&
      strcmp(ossmView.message, "Stopped") != 0) {
    overlayShowMessage("Pull out", ossmView.message);
  }
  pulled = ossmView.pulling;
}

static void pagesPattern(int index) {
  lv_roller_set_selected(ui_PatternS, index, LV_ANIM_OFF);
  savepattern(nullptr);
}

static bool pairingPanel = false, webPanel = false;

static void pagesWeb() {
  if (!needWifi("Web settings", pagesWeb)) return;
  if (!webSettingsOpen()) {
    overlayShowMessage("Web settings", "The page could not open. Try again in a moment.");
    return;
  }
  char address[40], link[64];
  snprintf(address, sizeof(address), "http://%s", WiFi.localIP().toString().c_str());
  snprintf(link, sizeof(link), "%s/#code=%s", address, webSettingsCode());
  overlayShowWeb(address + 7, webSettingsCode(), link);
  webPanel = true;
}

static void pagesPair() {
  webSettingsClose();  // they share the address
  if (!needWifi("Connect", pagesPair)) return;
  if (!pairingOpen()) {
    overlayShowMessage("Connect", "The page could not open. Try again in a moment.");
    return;
  }
  char address[40];
  snprintf(address, sizeof(address), "http://%s", WiFi.localIP().toString().c_str());
  overlayShowPairing(address, pairingCode());
  pairingPanel = true;
}

// ---- Connections: wifi_flow.h carried out ----

static_assert((int)FlowTest::Failed + (int)WifiTest::Running == (int)WifiTest::Failed && (int)FlowTest::Works + (int)WifiTest::Running == (int)WifiTest::Works, "the same order");

class FlowHost : public WifiFlowHost {
 public:
  void test(const char *ssid, const char *password) override { homeWifiTest(ssid, password); }
  FlowTest tested() override {
    switch (homeWifiTested()) {
      case WifiTest::Running: return FlowTest::Running;
      case WifiTest::Works: return FlowTest::Works;
      case WifiTest::WrongPassword: return FlowTest::WrongPassword;
      case WifiTest::NotFound: return FlowTest::NotFound;
      default: return FlowTest::Failed;
    }
  }
  void testEnd() override { homeWifiTestEnd(); }
  void search() override { homeWifiSearch(); }
  void pin(uint8_t channel) override { homeWifiPin(channel); }
  void release() override { homeWifiRelease(); }
  void newKey() override { ossmLinkReadAgain(); }
  uint32_t command(int32_t command) override { return espNowLinkCommand(command, 0, device.generation, millis()); }
  void send(const uint8_t mac[6], const char *ssid, const char *password, uint32_t searchMs) override {
    ossmLinkSend(mac, ssid, password, searchMs);
  }
  FlowSend sent() override {
    switch (ossmLinkSent()) {
      case OssmSend::Searching: return FlowSend::Searching;
      case OssmSend::Connecting: return FlowSend::Connecting;
      case OssmSend::Joining: return FlowSend::Joining;
      case OssmSend::Online: return FlowSend::Online;
      case OssmSend::Unavailable: return FlowSend::Unavailable;
      case OssmSend::Refused: return FlowSend::Refused;
      case OssmSend::NotFound: return FlowSend::NotFound;
      case OssmSend::OtherKey: return FlowSend::OtherKey;
      case OssmSend::Lost: return FlowSend::Lost;
      default: return FlowSend::NoConnection;
    }
  }
  void sendCancel() override { ossmLinkSendCancel(); }
  void saveNext(const char *ssid, const char *password, const uint8_t mac[6]) override { homeWifiSaveNext(ssid, password, mac); }
  void useNext() override { homeWifiUseNext(); }
  void commitNext() override { homeWifiCommitNext(); }
  void dropNext() override { homeWifiDropNext(); }
  void enable(bool homeWifi) override { homeWifiSetEnabled(homeWifi); }
  void forget() override { homeWifiForget(); }
  void sendDirect() override { ossmLinkSync(OssmLinkMode::Direct); }
  void pair(const uint8_t *mac) override { espNowLinkPair(mac); }
  void paired(bool other) override {
    if (other) ossmLinkForget();
    ossmLinkReadAgain();
  }
};
static FlowHost flowHost;
static WifiFlow flow(flowHost);
static bool flowActive() { return flow.active(); }
static bool flowBlocksStart() { return flow.active() && flow.kind() != FlowKind::Reconnect && flow.step() != FlowStep::Viewer; }

static FlowInput flowInput() {
  FlowInput in;
  char url[OSSM_LINK_URL_SIZE];
  in.connected = espNowLinkConnected(millis());
  in.messages = espNowLinkMessages();
  in.device = device;
  in.identity = espNowLinkIdentity(in.mac);
  in.running = somethingRuns();
  in.joined = homeWifiInUse();
  in.noAccessPoint = homeWifiNoAccessPoint();
  in.viewer = in.joined && liveViewer(url, sizeof(url));
  return in;
}

// Of the OSSM it is paired with: what its user calls it, "" without a name; as
// it is shown; and with its last four characters
static char ownName[DEVICE_OWN_NAME_SIZE] = "";
static char usualName[DEVICE_NAME_SIZE] = "", ossmName[DEVICE_OWN_NAME_SIZE] = "", ossmFull[DEVICE_FULL_NAME_SIZE] = "";
static bool canName = false;
static OssmName naming(espNowLinkRename);

// What went wrong last, for Connection status, and which kind it was
static char lastError[40] = "";
static FlowKind lastKind = FlowKind::None;

// A flow the user started: follow it on its page
static void showFlow() {
  if (pagesUsed()) pagesOpen(Page::Progress);
}

static void useNewWifi(const char *ssid, const char *password, bool tested) {
  if (pagesUsed()) {
    flow.setup(ssid, password, tested, millis());
    showFlow();
    return;
  }
  // The screens of 2.2.0: used once WiFi is ticked and saved
  homeWifiSetCredentials(ssid, password);
  if (tested) {
    homeWifiSetEnabled(true);
    resyncWifi = true;
    overlayShowMessage("WiFi connected", "The remote now uses your home WiFi.");
    return;
  }
  char text[128];
  snprintf(text, sizeof(text), "The remote now uses %s. Tick WiFi and press Save to use it.", homeWifiSsid());
  overlayShowMessage("WiFi saved", text);
}

static void useHomeWifi(bool on) {
  if (on) flow.home(homeWifiSsid(), homeWifiPassword(), millis());
  else flow.direct(millis());
  showFlow();
}

static void updateFlow() {
  static FlowStep before = FlowStep::Idle;
  static bool read = false;
  homeWifiFlowBusy(flow.active());
  flow.update(flowInput(), millis());
  const FlowStep step = flow.step();
  if (step != before) {
    before = step;
    read = false;
    log_i("Connection: kind %d step %d error %d note %d", (int)flow.kind(), (int)step, (int)flow.error(), (int)flow.note());
    if (step == FlowStep::Failed) {
      strlcpy(lastError, wifiFlowErrorTitle(flow.error()), sizeof(lastError));
      lastKind = flow.kind();
    } else if (step == FlowStep::Done) {
      lastError[0] = '\0';
    }
  }
  if (!flow.finished() || !pagesUsed()) return;
  if (pagesCurrent() == Page::Progress) read = true;
  else if (read) flow.cancel(millis());  // left it: only closes it
  // It ended in the background: tell, but not over something else
  else if (!somethingRuns() && !overlayVisible() && !pagesPopupOpen()) pagesOpen(Page::Progress);
}

// ---- Apps with access of their own: app_access.h carried out ----

class AppsHost : public AppHost {
 public:
  uint32_t command(int32_t command, float value) override { return espNowLinkCommand(command, value, device.generation, millis()); }
  bool prove(const uint8_t *data, size_t len, uint8_t out[DEVICE_PROOF_SIZE]) override { return espNowProve(data, len, out); }
};
static AppsHost appsHost;
static AppAccess apps(appsHost);

static void pagesApps(AppsAction action, uint32_t number) {
  const uint32_t now = millis();
  switch (action) {
    case AppsAction::Open: apps.open(now); break;
    case AppsAction::Allow: apps.answer(number, true, now); break;
    case AppsAction::Refuse: apps.answer(number, false, now); break;
    case AppsAction::Forget: apps.forget(number, now); break;
    case AppsAction::NewKey:
      flow.newKey(homeWifiSsid(), homeWifiPassword(), now);
      showFlow();
      break;
  }
}

static void updateApps() {
  const uint32_t now = millis();
  // The notes after `device`: an older note must not end what it just confirmed
  uint8_t note[DEVICE_NOTE_SIZE];
  while (espNowLinkTakeNote(note)) apps.receive(note, device, now);
  apps.show(pagesUsed() && pagesCurrent() == Page::Apps);
  // Only open while its page is shown
  if (apps.step() != AppStep::Idle && !(pagesUsed() && pagesCurrent() == Page::AddApp)) apps.close(now);
  apps.update(device, now);
  // The last status decides, so the rows do not come and go
  if (device.known) appsSupported = AppAccess::supported(device);
  else if (!device.link) appsSupported = false;
  static uint32_t noticed = 0;
  const uint32_t number = apps.request().number;
  if (number != 0 && number != noticed) vibrate(225, 75);
  noticed = number;
}

static void showApps(AppsView &v) {
  v.supported = appsSupported;
  v.ready = device.known && (device.status.flags & DEVICE_FLAG_HOME_WIFI);
  v.step = apps.step();
  v.end = apps.end();
  v.window = apps.windowSeconds();
  strlcpy(v.name, apps.lastName(), sizeof(v.name));
  v.request = apps.request();
  // Under a panel nobody can read it: it waits until that is closed
  if (overlayVisible()) v.request.number = 0;
  v.refusal = apps.refusal();
  v.listed = apps.listed();
  v.count = apps.count();
  for (int i = 0; i < v.count; i++) v.apps[i] = apps.app(i);
}

// ---- Which OSSM ----

// The names on the page Choose OSSM. Only added to while it is open: a name must
// not move under a finger.
static uint8_t foundOssms[8][6];
static int foundCount = 0;
static char foundNames[8 * DEVICE_FULL_NAME_SIZE] = "";
static int pairChannel = 0;  // looking on this one, 0: not looking
static unsigned long pairTunedAt = 0;

static void addOssm(const uint8_t mac[6]) {
  for (int i = 0; i < foundCount; i++) if (memcmp(foundOssms[i], mac, 6) == 0) return;
  if (foundCount >= 8) return;
  memcpy(foundOssms[foundCount], mac, 6);
  // Only the one it is paired with says what it is called
  uint8_t paired[6];
  const bool own = espNowLinkIdentity(paired) && memcmp(paired, mac, 6) == 0;
  char name[DEVICE_FULL_NAME_SIZE];
  deviceLinkFullName(mac, own ? ownName : "", name);
  if (foundCount++) strlcat(foundNames, "\n", sizeof(foundNames));
  strlcat(foundNames, name, sizeof(foundNames));
}

static void searchOssms() {
  if (flow.active()) return;
  foundCount = 0;
  foundNames[0] = '\0';
  uint8_t mac[6];
  if (espNowLinkIdentity(mac) && espNowLinkConnected(millis())) addOssm(mac);
  // Not away from a machine that moves
  if (somethingRuns()) {
    espNowLinkSearchAll();
    return;
  }
  pairChannel = 1;
  pairTunedAt = millis();
  homeWifiPin(1);
}

static void updateOssms() {
  static bool open = false;
  const bool now = pagesUsed() && pagesCurrent() == Page::Ossms;
  if (now && !open) searchOssms();
  open = now;
  if (pairChannel) {
    static bool asked = false;
    const unsigned long tuned = millis() - pairTunedAt;
    if (!open || somethingRuns()) {
      pairChannel = 0;
      asked = false;
      homeWifiRelease();
    } else if (!asked && tuned >= 40) {
      asked = true;
      espNowLinkSearchAll();
    } else if (tuned >= 300) {
      asked = false;
      if (++pairChannel > 13) {
        pairChannel = 0;
        homeWifiRelease();
      } else {
        pairTunedAt = millis();
        homeWifiPin(pairChannel);
      }
    }
  }
  if (!open) return;
  EspNowCandidate candidates[ESPNOW_CANDIDATES];
  const int count = espNowLinkCandidates(candidates, millis());
  for (int i = 0; i < count; i++) addOssm(candidates[i].mac);
}

// Remembers the OSSM it is paired with, so a restart does not end at another
static uint8_t storedOssm[6] = {};
static char storedName[DEVICE_OWN_NAME_SIZE] = "";
static void rememberOssm() {
  uint8_t mac[6];
  if (!espNowLinkIdentity(mac)) {
    ownName[0] = usualName[0] = ossmName[0] = ossmFull[0] = '\0';
    canName = false;
    return;
  }
  const bool stored = memcmp(mac, storedOssm, 6) == 0;
  // What it said last, also while it is switched off
  static uint8_t namedMac[6] = {};
  if (memcmp(mac, namedMac, 6) != 0) {
    memcpy(namedMac, mac, 6);
    strlcpy(ownName, stored ? storedName : "", sizeof(ownName));
    canName = false;
  }
  if (device.known) {
    canName = OssmName::supported(device);
    strlcpy(ownName, device.status.name, sizeof(ownName));
  }
  deviceLinkName(mac, usualName);
  strlcpy(ossmName, ownName[0] ? ownName : usualName, sizeof(ossmName));
  deviceLinkFullName(mac, ownName, ossmFull);
  if (device.known && stored && strcmp(storedName, ownName) != 0) {
    strlcpy(storedName, ownName, sizeof(storedName));
    m5prf.begin("m5-ctnr", false);
    m5prf.putString("OssmName", storedName);
    m5prf.end();
  }
  // Not while the new one still has to answer
  if (!device.known || flow.active() || stored) return;
  memcpy(storedOssm, mac, 6);
  strlcpy(storedName, ownName, sizeof(storedName));
  m5prf.begin("m5-ctnr", false);
  m5prf.putBytes("OssmMac", storedOssm, 6);
  m5prf.putString("OssmName", storedName);
  m5prf.end();
}

static void forgetPairing() {
  memset(storedOssm, 0, sizeof(storedOssm));
  storedName[0] = '\0';
  m5prf.begin("m5-ctnr", false);
  m5prf.remove("OssmMac");
  m5prf.remove("OssmName");
  m5prf.end();
  ossmLinkForget();
  espNowLinkPair(nullptr);
  homeWifiSearch();
}

// The key and the patterns, over Bluetooth: only when the OSSM has it on, and
// not again and again
static void updateLinkSync() {
  static unsigned long triedAt = 0;
  static uint32_t triedFor = 0;
  static bool refreshed = false;  // once after switching on: the patterns may be others
  if (!pagesUsed() || (refreshed && !ossmLinkIncomplete())) return;
  // Older firmware does not say it, but has Bluetooth on without WiFi
  if (wifiByBluetooth() ? home_wifi : !device.known || !(device.status.flags & DEVICE_FLAG_BLUETOOTH)) return;
  if (flow.active() || somethingRuns() || improvPanel || setupPanel || homeWifiHasNext() || pairChannel || ossmLinkBusy()) return;
  if (triedFor == device.generation && triedAt != 0 && millis() - triedAt < 120000) return;
  triedFor = device.generation;
  triedAt = momentNow();
  refreshed = true;
  ossmLinkSync(OssmLinkMode::Keep);
}

// ---- What needs the home WiFi ----

static void (*afterJoin)() = nullptr;
static const char *joinTitle = "";
static unsigned long joinAsked = 0;

// True when the remote is on the WiFi. Else it says what is needed, or joins it
// and then does `then`.
static bool needWifi(const char *title, void (*then)()) {
  if (homeWifiInUse()) return true;
  if (!pagesUsed()) {
    overlayShowMessage(title, "This needs your home WiFi. Tick WiFi and press Save, and wait until it is connected.");
  } else if (flow.active()) {
    overlayShowMessage(title, "The connection is being changed. Try again when that is done.");
  } else if (somethingRuns()) {
    overlayShowMessage(title, "This needs your home WiFi. Stop the machine first, then the remote can join it.");
  } else if (!homeWifiConfigured()) {
    pagesConfirm("Add your WiFi first?", "This needs your home WiFi. Setting it up takes about a minute, with your phone.", "Add WiFi", []() { startWifiSetup(nullptr); });
  } else {
    afterJoin = then;
    joinTitle = title;
    joinAsked = millis();
    homeWifiInsist(true);
    overlayShowMessage(title, "Joining your WiFi for this...");
  }
  return false;
}

static void updateJoin() {
  if (afterJoin) {
    if (homeWifiInUse()) {
      void (*then)() = afterJoin;
      afterJoin = nullptr;
      overlayHide();
      then();
    } else if (!overlayVisible() || somethingRuns()) {
      afterJoin = nullptr;
    } else if (millis() - joinAsked > 25000) {
      afterJoin = nullptr;
      overlayShowMessage(joinTitle, "Your WiFi does not answer here. Come closer to it, or check it under Menu, Connections.");
    }
  }
  // Back to the OSSM when it is not needed any more
  if (homeWifiInsisted() && !afterJoin && !webSettingsIsOpen() && !pairingIsOpen() && !remoteUpdateIsOpen() && !remoteUpdateBusy()) homeWifiInsist(false);
}

static HomeWifiNeeds wifiNeeds() {
  HomeWifiNeeds needs;
  needs.stroke = firmware == OssmFirmware::Stroke;
  needs.moving = somethingRuns();
  needs.stay = webSettingsIsOpen() || pairingIsOpen() || remoteUpdateIsOpen() || remoteUpdateBusy() || ossmUpdateBusy() ||
               ostPhase() == OstPhase::Connected;
  return needs;
}

static void pagesConnection(ConnectionAction action, int value) {
  const uint32_t now = millis();
  switch (action) {
    case ConnectionAction::Reconnect:
      flow.reconnect(now);
      showFlow();
      break;
    case ConnectionAction::SearchOssms: searchOssms(); break;
    case ConnectionAction::PairOssm:
      if (value < 0 || value >= foundCount) break;
      flow.pair(foundOssms[value], now);
      showFlow();
      break;
    case ConnectionAction::ForgetPairing: forgetPairing(); break;
    case ConnectionAction::EraseWifi:
      flow.forget(now);
      showFlow();
      break;
    case ConnectionAction::Cancel:
      flow.cancel(now);
      pagesOpen(Page::Wifi);
      break;
    case ConnectionAction::Close: {
      const bool works = flow.step() == FlowStep::Done;
      flow.cancel(now);
      pagesOpen(works ? Page::Control : Page::Wifi);
      break;
    }
    case ConnectionAction::Retry:
      if (flow.retry(now)) {
        showFlow();
        break;
      }
      // Another name or password, or it was closed in the meantime
      flow.cancel(now);
      if (lastKind == FlowKind::Setup) startWifiSetup(nullptr);
      else if (lastKind == FlowKind::Direct || lastKind == FlowKind::Home) useHomeWifi(lastKind == FlowKind::Home);
      else if (lastKind == FlowKind::Forget) pagesConnection(ConnectionAction::EraseWifi, 0);
      else if (lastKind == FlowKind::Pair) pagesOpen(Page::Ossms);
      else if (lastKind == FlowKind::NewKey) pagesOpen(Page::Apps);
      else pagesConnection(ConnectionAction::Reconnect, 0);
      break;
  }
}

// ---- The first start: onboarding.h carried out ----

static void pagesSetting(PagesSetting setting, int value);
static bool setupWifiWorks = false;  // the last change of the WiFi, in this step

class SetupHost : public OnboardingHost {
 public:
  void store(SetupStep step, SetupUse use) override {
    log_i("First start: step %d, use %d", (int)step, (int)use);
    m5prf.begin("m5-ctnr", false);
    m5prf.putUChar("SetupStep", (uint8_t)step);
    m5prf.putUChar("SetupUse", (uint8_t)use);
    m5prf.end();
  }
  void wifi() override {
    setupWifiWorks = false;
    if (home_wifi && homeWifiInUse()) return;
    if (homeWifiConfigured()) useHomeWifi(true);
    else startWifiSetup(nullptr);
  }
  void direct() override {
    if (home_wifi) useHomeWifi(false);
    else if (flow.finished()) flow.cancel(millis());  // the one that failed
  }
  void streaming(bool on) override {
    if (on != streaming_on) pagesSetting(PagesSetting::Streaming, on);
  }
  void connectOst() override {
    if (!appsSupported || somethingRuns()) return;
    pagesOpen(Page::AddApp);
    apps.open(millis());
  }
};
static SetupHost setupHost;
static Onboarding onboarding(setupHost);
static bool onboardingActive() { return onboarding.active(); }

// The OSSM answers, and what it can do is known. Older firmware says nothing
// about that: then it takes a moment to be sure.
static bool ossmFound() {
  static unsigned long since = 0;
  const bool older = ossmRs() && !device.link && espNowLinkConnected(millis()) && espNowLinkHeartbeatKind() != EspNowHeartbeat::None;
  if (!older) since = 0;
  else if (since == 0) since = momentNow();
  return ossmRs() && (device.known || (older && millis() - since > 1000));
}

static OnboardingInput onboardingInput() {
  OnboardingInput in;
  in.original = firmware == OssmFirmware::Stroke;
  in.found = ossmFound();
  in.canName = OssmName::supported(device);
  if (flow.step() == FlowStep::Done && (flow.kind() == FlowKind::Setup || flow.kind() == FlowKind::Home)) setupWifiWorks = true;
  in.onWifi = !flow.shown() && !setupPanel && home_wifi && (homeWifiInUse() || setupWifiWorks);
  // Told on its page first
  static bool added = false;
  const bool open = pagesCurrent() == Page::AddApp;
  if (open && apps.step() == AppStep::Done) added = true;
  static bool paired = false;
  if (ostPaired() && !paired && onboarding.step() == SetupStep::Ost) added = true;
  paired = ostPaired();
  in.ostAdded = added && !open && !overlayVisible();
  if (in.ostAdded || onboarding.step() != SetupStep::Ost) added = false;
  return in;
}

static void updateOnboarding() {
  static bool before = false;
  if (onboarding.active()) onboarding.update(onboardingInput(), millis());
  if (before && !onboarding.active() && !ossmRs()) {
    // No OSSM yet, or one with the original firmware: the screens of 2.2.0
    applyFirmware(true);
    if (espNowLinkConnected(millis())) lv_screen_load(ui_Home);
  }
  before = onboarding.active();
}

static void pagesSetup(SetupAction action, int value) {
  switch (action) {
    case SetupAction::Start: onboarding.start(millis()); break;
    case SetupAction::Next: onboarding.next(); break;
    case SetupAction::Use: onboarding.use((SetupUse)value); break;
    case SetupAction::Wifi: setupHost.wifi(); break;
    case SetupAction::WithoutWifi: onboarding.withoutWifi(); break;
    case SetupAction::Back: onboarding.back(); break;
    case SetupAction::Leave: onboarding.leave(); break;
  }
}

// Only a remote that was never used: nothing it remembers of an OSSM or a WiFi
static void beginOnboarding() {
  m5prf.begin("m5-ctnr", true);
  const bool known = m5prf.isKey("SetupStep");
  const SetupStep step = (SetupStep)m5prf.getUChar("SetupStep", 0);
  const SetupUse use = (SetupUse)m5prf.getUChar("SetupUse", 0);
  const bool usedBefore = m5prf.isKey("OssmMac") || m5prf.isKey("Firmware") || m5prf.isKey("Vibrate");
  m5prf.end();
  if (known) onboarding.resume(step, use, millis());
  else if (usedBefore || homeWifiConfigured()) onboarding.leave();
  else onboarding.start(millis());
}

static void check(lv_obj_t *box, bool on) {
  if (on) lv_obj_add_state(box, LV_STATE_CHECKED);
  else lv_obj_remove_state(box, LV_STATE_CHECKED);
}

// Stored right away, through the checkboxes savesettings() reads
static void pagesSetting(PagesSetting setting, int value) {
  switch (setting) {
    case PagesSetting::Vibrate: check(ui_vibrate, value); break;
    case PagesSetting::Touch: check(ui_lefty, !value); touch_disabled = !value; break;
    case PagesSetting::Dark:
      check(ui_darkmode, value);
      // Instead of own colours
      m5prf.begin("m5-ctnr", false);
      m5prf.remove("Theme");
      m5prf.end();
      break;
    case PagesSetting::Eject: check(ui_ejectaddon, value); eject_status = value; break;
    case PagesSetting::HomeWifi:
      // "Use directly" after a WiFi that did not work
      if (!value && onboarding.step() == SetupStep::Wifi) onboarding.withoutWifi();
      else useHomeWifi(value);
      return;
    case PagesSetting::ChargeMa:
      charge_ma = value;
      M5.Power.setChargeCurrent(charge_ma);
      m5prf.begin("m5-ctnr", false);
      m5prf.putInt("ChargeMa", charge_ma);
      m5prf.end();
      vibrate(225, 75);
      return;
    case PagesSetting::Streaming:
      streaming_on = value;
      m5prf.begin("m5-ctnr", false);
      m5prf.putBool("Streaming", streaming_on);
      m5prf.end();
      vibrate(225, 75);
      return;
    case PagesSetting::Swipe:
    case PagesSetting::Boost:
    case PagesSetting::Brightness:
      (setting == PagesSetting::Swipe ? swipe_down : setting == PagesSetting::Boost ? speed_boost : brightness) = value;
      showBrightness();
      m5prf.begin("m5-ctnr", false);
      m5prf.putUChar(setting == PagesSetting::Swipe ? "SwipeDown" : setting == PagesSetting::Boost ? "SpeedBoost" : "Brightness", value);
      m5prf.end();
      vibrate(225, 75);
      return;
    case PagesSetting::Shortcut:
      shortcut = value;
      m5prf.begin("m5-ctnr", false);
      m5prf.putUChar("Shortcut", shortcut);
      m5prf.end();
      vibrate(225, 75);
      return;
    case PagesSetting::Tune:
      boot_tune = value;
      if (value) touchSoundTune();
      else touchSoundTuneStop();
      m5prf.begin("m5-ctnr", false);
      m5prf.putBool("BootTune", value);
      m5prf.end();
      return;
    case PagesSetting::FullSound:
      full_sound = value;
      if (value) touchSoundFull();
      else touchSoundTuneStop();
      m5prf.begin("m5-ctnr", false);
      m5prf.putBool("FullSound", value);
      m5prf.end();
      return;
    case PagesSetting::Sound:
    case PagesSetting::Volume:
      if (setting == PagesSetting::Sound) touchSoundSet(value, touchSoundVolume());
      else touchSoundSet(touchSoundGet(), value);
      touchSoundPlay();  // how it sounds now, also when set with the knob
      m5prf.begin("m5-ctnr", false);
      m5prf.putUChar("TapSound", touchSoundGet());
      m5prf.putUChar("TapVolume", touchSoundVolume());
      m5prf.end();
      vibrate(225, 75);
      return;
  }
  savesettings(nullptr);
}

// Turning the speed with the right knob held: faster, and then the press does
// nothing else
static KnobHold torqueHold, boostHold;
static bool boosted = false;
static bool rightHeld() { return keyDown(Button3); }

static int speedBoost() {
  if (!pagesUsed() || speed_boost < 2 || !rightHeld()) return 1;
  boostHold.turn();
  boosted = true;
  return speed_boost;
}

// Steps of a knob since the last loop, faster when it turns quickly
static int knobSteps(ESP32Encoder &encoder, int id) {
  long count = encoder.getCount();
  if (count > -2 && count < 2) return 0;
  encoder.setCount(0);
  rampMs = millis();
  encId = id;
  return count > 0 ? rampValue : -rampValue;
}

static void showValue(lv_obj_t *label, float value) {
  char text[8] = "--";
  if (settings.known()) snprintf(text, sizeof(text), "%d", (int)value);
  if (strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
}

// A slider ends at the limit: letting go there after it was there already, or
// where a limit that was set is in the way, is a try to go above it
struct SliderEnd {
  bool down = false, atEnd = false, was = false;
  bool letGo(bool dragged, bool end, bool limited) {
    if (dragged) {
      if (!down) was = end;
      down = true;
      atEnd = end;
      return false;
    }
    const bool tried = down && atEnd && (was || limited);
    down = false;
    return tried;
  }
};

static bool limitWasSet(MachineSetting setting) {
  const SettingLimit by = settings.limitedBy(setting);
  return by == SettingLimit::Own || by == SettingLimit::Ossm;
}

// Force keeps every pattern slower than the speed that is set here
static void checkForce(int before) {
  if (!ossmView.known || !ossmView.on || settings.maxSpeed() <= 0) return;
  const int percent = forceSpeedPercent(ossmView.force);
  if (percent < settings.limitPercent(MachineSetting::Speed) && before >= settings.maxSpeed() * percent / 100)
    limitReached(MachineSetting::Speed, LIMIT_FORCE, percent);
}

// The knobs and sliders of Control with the device link. While the machine's
// state is unknown they change nothing.
static void homeDeviceControls() {
  using S = MachineSetting;
  if (!settings.known()) clearEncoders();
  uint32_t now = millis();

  if (lv_slider_is_dragged(ui_homespeedslider)) {
    settings.set(S::Speed, lv_slider_get_value(ui_homespeedslider), now);
  } else if (int steps = knobSteps(encoder1, 1)) {
    const int before = settings.value(S::Speed);
    if (settings.turn(S::Speed, steps * speedBoost(), now) && steps > 0) checkForce(before);
  }
  static SliderEnd speedEnd, depthEnd, strokeEnd;
  if (speedEnd.letGo(lv_slider_is_dragged(ui_homespeedslider), lv_slider_get_value(ui_homespeedslider) >= settings.limit(S::Speed), limitWasSet(S::Speed)))
    settings.hold(S::Speed);

  if (dynamicStroke) settings.turnDepthAndStroke(knobSteps(encoder2, 2), now);
  else settings.turn(S::Depth, knobSteps(encoder2, 2), now);

  if (lv_slider_is_dragged(ui_homestrokeslider)) {
    // The end that was moved: its lower end is depth minus stroke. The slider
    // ends at the user's limit, where another app may be above.
    int low = lv_slider_get_left_value(ui_homestrokeslider), high = lv_slider_get_value(ui_homestrokeslider);
    int shownDepth = settings.value(S::Depth);
    int shownLow = constrain(shownDepth - settings.value(S::Stroke), 0, (int)maxdepthinmm);
    const int longest = settings.limit(S::Stroke);
    strokeEnd.letGo(true, shownDepth - low > longest, true);
    depthEnd.letGo(true, high >= settings.limit(S::Depth), limitWasSet(S::Depth));
    if (low != shownLow && min(shownDepth - low, longest) != settings.value(S::Stroke)) settings.set(S::Stroke, shownDepth - low, now);
    else if (high != min(shownDepth, (int)maxdepthinmm)) settings.set(S::Depth, high, now);
  } else {
    if (depthEnd.letGo(false, false, limitWasSet(S::Depth))) settings.hold(S::Depth);
    if (strokeEnd.letGo(false, false, true)) settings.hold(S::Stroke);
    settings.turn(S::Stroke, -knobSteps(encoder3, 3), now);
  }

  if (lv_slider_is_dragged(ui_homesensationslider)) {
    settings.set(S::Sensation, lv_slider_get_value(ui_homesensationslider), now);
  } else {
    int steps = knobSteps(encoder4, 4);
    settings.turn(S::Sensation, steps > 0 ? 2 : steps < 0 ? -2 : 0, now);
  }

  if (settings.known()) {
    speed = settings.value(S::Speed);
    depth = settings.value(S::Depth);
    stroke = settings.value(S::Stroke);
    sensation = settings.value(S::Sensation);
  }
  if (!lv_slider_is_dragged(ui_homespeedslider)) lv_slider_set_value(ui_homespeedslider, speed, LV_ANIM_OFF);
  if (!lv_slider_is_dragged(ui_homestrokeslider)) {
    lv_slider_set_value(ui_homestrokeslider, depth, LV_ANIM_OFF);
    lv_bar_set_start_value(ui_homestrokeslider, depth - stroke, LV_ANIM_OFF);
  }
  if (!lv_slider_is_dragged(ui_homesensationslider)) lv_slider_set_value(ui_homesensationslider, sensation, LV_ANIM_OFF);
  showValue(ui_homespeedvalue, speed);
  showValue(ui_homedepthvalue, depth);
  showValue(ui_homestrokevalue, stroke);
}

// Without the device link only this remote's own limits are known
static void holdLegacy(MachineSetting setting) {
  const int cap = !profile().limitsFromHeartbeat ? 100 : setting == MachineSetting::Speed ? speed_cap : depth_cap;
  limitReached(setting, cap < 100 ? LIMIT_OWN : LIMIT_MACHINE, cap);
}

static void dropBoostedPress() {
  if (!boosted) return;
  click3_short_waspressed = click3_long_waspressed = click3_long_released = click3_double_waspressed = false;
  if (!rightHeld() && Button3.isIdle()) boosted = false;
}

static void sampleKnobs() {
  const uint32_t now = millis();
  torqueHold.sample(pagesUsed() && keyDown(Button2), now);
  const bool boostPage = st_screens == ST_UI_HOME || pagesCurrent() == Page::Limits;
  boostHold.sample(pagesUsed() && boostPage && speed_boost > 1 && rightHeld(), now);
}

static void turnForce() {
  if (!pagesUsed() || !keyDown(Button2)) return;
  if (st_screens != ST_UI_HOME && st_screens != ST_UI_PAGES) return;
  int count = encoder4.getCount();
  if (abs(count) >= 2 && pagesForceKnob(count / 2)) {
    encoder4.setCount(0);
    torqueHold.turn();
  }
}

static const PagesActions PAGES_ACTIONS = {
    pagesStart, pagesStop, pagesPullOut, pagesRetract, pagesMotorOff, pagesPattern, ossmWsTorque, ossmWsForce, ossmWsProfile, ostSend, ostSendLimit, pagesPair, pagesWeb,
    []() { showViewerQr(nullptr); }, []() { startWifiSetup(nullptr); }, []() { startUpdate(nullptr); },
    [](bool install) { install ? ossmUpdateInstall() : ossmUpdateCheck(); }, pagesSetting,
    [](const QuickLayout &layout) {
      quickLayout = layout;
      m5prf.begin("m5-ctnr", false);
      if (m5prf.putBytes("QuickTiles", &layout, sizeof(layout)) != sizeof(layout)) log_e("Cannot save Quick settings");
      m5prf.end();
    }, startImprovSetup, pagesConnection, pagesApps,
    [](const char *name) { naming.start(name, millis()); }, pagesSetup};

// ---- The page for a computer, web_settings.h ----

// A lower own limit also counts for what is set now
static void limitsChanged() {
  if (deviceLink()) {
    settings.setCaps(speed_cap, depth_cap);
    settings.lowerToLimits(millis());
    return;
  }
  float speedBefore = speed, depthBefore = depth, strokeBefore = stroke;
  applyLimits();
  if (speed != speedBefore) SendCommand(CMD_SPEED, speed);
  if (depth != depthBefore) SendCommand(CMD_DEPTH, depth);
  if (stroke != strokeBefore) SendCommand(CMD_STROKE, stroke);
}

static const WebSetting WEB_SETTINGS[] = {
    {"brightness", 0, 2, false, []() { return brightness; }, [](int v) { pagesSetting(PagesSetting::Brightness, v); }, nullptr},
    {"touch", 0, 1, false, []() { return (int)!touch_disabled; }, [](int v) { pagesSetting(PagesSetting::Touch, v); }, nullptr},
    {"swipe", 0, 6, false, []() { return swipe_down; }, [](int v) { pagesSetting(PagesSetting::Swipe, v); }, nullptr},
    {"shortcut", 0, 4, false, []() { return shortcut; }, [](int v) { pagesSetting(PagesSetting::Shortcut, v); }, nullptr},
    {"boost", 1, 3, false, []() { return speed_boost; }, [](int v) { pagesSetting(PagesSetting::Boost, v); }, nullptr},
    {"vibrate", 0, 1, false, []() { return (int)lv_obj_has_state(ui_vibrate, LV_STATE_CHECKED); }, [](int v) { pagesSetting(PagesSetting::Vibrate, v); }, canVibrate},
    {"holdMs", 500, 3000, false, []() { return hold_ms; }, [](int v) { saveInt("HoldMs", hold_ms = v); }, nullptr},
    {"speedCap", 10, 100, true, []() { return speed_cap; }, [](int v) { saveInt("SpeedCap", speed_cap = v); limitsChanged(); }, nullptr},
    {"depthCap", 10, 100, true, []() { return depth_cap; }, [](int v) { saveInt("DepthCap", depth_cap = v); limitsChanged(); }, nullptr},
    {"sound", 0, 4, false, touchSoundGet, [](int v) { pagesSetting(PagesSetting::Sound, v); }, touchSoundAvailable},
    {"volume", 0, 2, false, touchSoundVolume, [](int v) { pagesSetting(PagesSetting::Volume, v); }, touchSoundAvailable},
    {"tune", 0, 1, false, []() { return (int)boot_tune; }, [](int v) { pagesSetting(PagesSetting::Tune, v); }, touchSoundAvailable},
    {"fullSound", 0, 1, false, []() { return (int)full_sound; }, [](int v) { pagesSetting(PagesSetting::FullSound, v); }, touchSoundAvailable},
    {"animation", 0, 1, false, []() { return (int)boot_animation; },
     [](int v) {
       boot_animation = v;
       m5prf.begin("m5-ctnr", false);
       m5prf.putBool("BootAnim", v);
       m5prf.end();
     }, nullptr},
    {"streaming", 0, 1, true, []() { return (int)streaming_on; }, [](int v) { pagesSetting(PagesSetting::Streaming, v); }, nullptr},
    {"eject", 0, 1, false, []() { return (int)eject_status; }, [](int v) { pagesSetting(PagesSetting::Eject, v); }, nullptr},
    {"chargeMa", 100, 1000, false, []() { return charge_ma; }, [](int v) { pagesSetting(PagesSetting::ChargeMa, v); }, nullptr},
};

static void webTheme(const uint32_t *colors) {
  own_theme = colors != nullptr;
  m5prf.begin("m5-ctnr", false);
  if (colors) m5prf.putBytes("Theme", colors, PAGES_COLORS * sizeof(uint32_t));
  else m5prf.remove("Theme");
  m5prf.end();
  pagesSetTheme(colors);
}

static void webBootText(const char *text) {
  strlcpy(boot_text, text, sizeof(boot_text));
  m5prf.begin("m5-ctnr", false);
  m5prf.putString("BootText", boot_text);
  m5prf.end();
}

static const WebSettingsActions WEB_ACTIONS = {
    WEB_SETTINGS, sizeof(WEB_SETTINGS) / sizeof(WEB_SETTINGS[0]), somethingRuns, webTheme, []() { return own_theme; },
    webBootText, []() -> const char * { return boot_text; },
    []() -> const char * { return canName && device.known ? ownName : nullptr; }, []() -> const char * { return usualName; },
    [](const char *name) { naming.start(name, millis()); }, []() { return naming.step() == NameStep::Busy; },
    []() { return ossmNameErrorText(naming.error()); }};

static void updatePages() {
  ossmWsWant(pagesUsed());
  ossmWsView(&ossmView);
  checkMotorOff();
  checkPullOut();
  checkStopClicks();
  char url[OSSM_LINK_URL_SIZE];
  bool viewer = liveViewer(url, sizeof(url));
  if (!viewer) overlayHideViewer();
  if (!pagesUsed()) return;
  checkSelfStop();
  static PagesState s;
  holdKnobs();
  Page page = pagesCurrent();
  // OST stays connected for a while after leaving its screen or losing it, so
  // the middle key can stop the show from everywhere
  static unsigned long ostUsedAt = 0;
  static bool ostUsed = false;
  if (page == Page::Streaming || page == Page::Scenes || page == Page::Limits || ostPhase() == OstPhase::Connected) {
    ostUsedAt = millis();
    ostUsed = true;
  }
  if (ostUsed && millis() - ostUsedAt > 120000) ostUsed = false;
  // Linked just now: then it is wanted as well
  static bool linked = ostPaired();
  if (ostPaired() && !linked && !streaming_on) pagesSetting(PagesSetting::Streaming, true);
  linked = ostPaired();
  if (!streaming_on) ostUsed = false;
  ostWant(ostUsed);
  if (ostTake(&s.ost) && s.ost.valid) showActive = !s.ost.held || s.ost.homing;
  if (!ostUsed || ostPhase() == OstPhase::Denied || ostPhase() == OstPhase::NotPaired) showActive = false;

  static char patterns[512], wifiStatus[96];
  strlcpy(patterns, lv_roller_get_options(ui_PatternS), sizeof(patterns));
  s.connected = espNowLinkConnected(millis());
  // The first seconds after a loss, or after switching on
  static unsigned long answered = 0;
  if (s.connected) answered = millis();
  s.reconnecting = !s.connected && millis() - answered < 15000;
  s.running = somethingRuns();
  s.stops = false;
  s.stopped = justStopped();
  s.offerPullOut = stopClicks.offer(millis());
  s.awaitingPullOut = stopClicks.pending();
  s.guarded = !s.running && !s.stopped && selfStop.guards(millis());
  s.machine = s.fault = s.operatedBy = "";
  s.stopNotConfirmed = false;
  updateTakeOver();
  s.notice = noticeAt ? notice : "";
  s.fit = machineFitText(device);
  if (deviceLink()) {
    const Connection connection = machineConnection(device, s.connected, homeWifiInUse());
    s.reconnecting = connection == Connection::Reconnecting || (connection == Connection::Offline && s.reconnecting);
    s.connected = connection == Connection::Direct || connection == Connection::HomeWifi;
    s.stops = !startStop.saysStart();
    // It says Start only when a press starts
    s.guarded = !s.running && !s.stopped && !s.stops && !startStop.pressStarts(millis());
    s.machine = machineState(device) == MachineState::Homing ? "Calibrating" : machineStateText(machineState(device));
    if (!s.notice[0] && device.known && !s.running && !s.stops && !s.guarded && !s.stopped &&
        currentFault() == MachineFault::None && !(device.status.flags & DEVICE_FLAG_HOMED))
      s.notice = "Start may move to calibrate first";
    s.fault = currentFault() == MachineFault::HomingFailed ? "Calibration failed" : machineFaultText(currentFault());
    const bool mine = device.known && (device.status.op == MachineOperator::Free || (device.status.flags & DEVICE_FLAG_YOU));
    if (!mine && !ossmView.pulling) s.operatedBy = machineOperatorText(device);
    s.stopNotConfirmed = device.stopNotConfirmed;
  }
  s.canPullOut = s.connected && !s.running && !s.stops && !showActive && !stoppedShow && !ossmView.motorOff && ossmWsCanPullOut();
  s.travelMm = deviceLink() && device.known ? device.status.travel / 10 : 0;
  s.wifiInUse = homeWifiInUse();
  s.wifiBars = homeWifiBars();
  s.wifiJoining = homeWifiJoining();
  ossmUpdateView(&s.ossmUpdate);
  s.battery = batteryLevel;
  s.noBattery = batteryMissing();
  s.charging = batteryCharging;
  s.full = batteryFull.full();
  s.patterns = patterns;
  s.pattern = pattern;
  s.linked = dynamicStroke;
  s.eject = eject_status;
  s.touch = !touch_disabled;
  s.vibrate = lv_obj_has_state(ui_vibrate, LV_STATE_CHECKED);
  s.canVibrate = canVibrate();
  s.canSound = touchSoundAvailable();
  s.sound = touchSoundGet();
  s.volume = touchSoundVolume();
  s.tune = boot_tune;
  s.fullSound = full_sound;
  s.holdMs = hold_ms;
  s.web = webSettingsIsOpen();
  s.shortcut = shortcut;
  s.quick = quickLayout;
  s.swipe = swipe_down;
  s.boost = speed_boost;
  s.boosting = boostHold.visible();
  s.forceHeld = torqueHold.visible();
  s.brightness = brightness;
  s.dark = dark_mode;
  s.streaming = streaming_on;
  s.chargeMa = charge_ma;
  s.version = APP_VERSION;
  s.wifiConfigured = homeWifiAvailability() != HomeWifiAvailability::NotConfigured;
  s.wifiAvailable = homeWifiAvailability() == HomeWifiAvailability::Available;
  s.homeWifi = home_wifi;
  s.wifiName = homeWifiSsid();
  // Only what is confirmed: an answer of the OSSM
  const char *name = ossmName[0] ? ossmName : "The OSSM";
  const bool byBluetooth = home_wifi && wifiByBluetooth();
  s.wifiFailed = byBluetooth && !viewer && ossmLinkFailed();
  if (s.wifiFailed) snprintf(wifiStatus, sizeof(wifiStatus), "Switch the OSSM off and on, try again.");
  else if (!s.connected) snprintf(wifiStatus, sizeof(wifiStatus), "%s does not answer yet.", name);
  else if (viewer) snprintf(wifiStatus, sizeof(wifiStatus), "%s: on the home WiFi.", name);
  else if (s.wifiInUse) snprintf(wifiStatus, sizeof(wifiStatus), "%s: on the WiFi, no live view.", name);
  else if (home_wifi && homeWifiNoAccessPoint()) snprintf(wifiStatus, sizeof(wifiStatus), "%s: direct, WiFi too weak here.", name);
  else if (home_wifi && s.wifiConfigured) snprintf(wifiStatus, sizeof(wifiStatus), "%s: direct, joining the WiFi.", name);
  else snprintf(wifiStatus, sizeof(wifiStatus), "%s: connected directly.", name);
  s.wifiStatus = wifiStatus;
  static char ossmAddress[16], ownAddress[16];
  ossmAddress[0] = ownAddress[0] = '\0';
  if (viewer) {
    // The verified socket address
    const char *host = url + strlen("http://");
    snprintf(ossmAddress, sizeof(ossmAddress), "%.*s", (int)strcspn(host, "/"), host);
    if (homeWifiForwardPending()) homeWifiForwarded();
  }
  if (homeWifiInUse()) strlcpy(ownAddress, WiFi.localIP().toString().c_str(), sizeof(ownAddress));
  s.ossmName = ossmName;
  s.ossmFull = ossmFull;
  s.ownName = ownName;
  s.usualName = usualName;
  s.canName = canName;
  s.naming = naming.step();
  s.nameError = ossmNameErrorText(naming.error());
  s.setup = onboarding.step();
  s.setupUse = home_wifi ? streaming_on ? SetupUse::Streaming : SetupUse::Phone : SetupUse::Remote;
  s.setupBack = onboarding.canGoBack();
  s.setupFound = ossmFound();
  EspNowCandidate near[ESPNOW_CANDIDATES];
  s.otherOssms = espNowLinkCandidates(near, millis()) > 1;
  s.ossmAddress = ossmAddress;
  s.ownAddress = ownAddress;
  s.channel = homeWifiChannel();
  s.lastError = lastError;
  s.ossms = foundNames;
  s.ossm = -1;
  uint8_t mac[6];
  if (espNowLinkIdentity(mac)) {
    for (int i = 0; i < foundCount; i++) if (memcmp(foundOssms[i], mac, 6) == 0) s.ossm = i;
  }
  s.searching = pairChannel != 0;
  s.progress.shown = flow.shown();
  s.progress.active = flow.active();
  s.progress.failed = flow.step() == FlowStep::Failed;
  s.progress.wifi = flow.step() == FlowStep::Done && (flow.kind() == FlowKind::Setup || flow.kind() == FlowKind::Home);
  s.progress.direct = flow.kind() == FlowKind::Setup || flow.kind() == FlowKind::Home;
  flow.text(ossmName, flowInput(), millis(), s.progress.title, sizeof(s.progress.title), s.progress.text, sizeof(s.progress.text));
  showApps(s.apps);
  s.viewer = viewer;
  s.torque = ossmView;
  s.ostPhase = ostPhase();
  s.ostMessage = ostMessage();
  pagesUpdate(s);
}

// The battery changes slowly, and reading it takes time on the I2C bus
static void updateBattery() {
  static unsigned long readAt = 0;
  if (readAt != 0 && millis() - readAt < 2000) return;
  readAt = momentNow();
  batteryLevel = M5.Power.getBatteryLevel();
  batteryCharging = M5.Power.isCharging();
  int volts = M5.Power.getVBUSVoltage();
  static int logged = -1;
  if (logged != batteryLevel * 2 + batteryCharging) {
    logged = batteryLevel * 2 + batteryCharging;
    log_i("Battery: %d%%, charging %d, USB %d mV", batteryLevel, batteryCharging, volts);
  }
  if (batteryFull.add(batteryLevel, batteryCharging, volts > 4000)) {
    log_i("Battery full");
    if (full_sound) touchSoundFull();
  }
  char text[8];
  if (batteryMissing()) strlcpy(text, "-", sizeof(text));
  else snprintf(text, sizeof(text), "%d%%", batteryLevel);
  lv_obj_t *const titles[] = {ui_Batt, ui_Batt1, ui_Batt2, ui_Batt3, ui_Batt4, ui_Batt5};
  lv_obj_t *const bars[] = {ui_Battery, ui_Battery1, ui_Battery2, ui_Battery3, ui_Battery4, ui_Battery5};
  lv_obj_t *const values[] = {ui_BattValue, ui_BattValue1, ui_BattValue2, ui_BattValue3, ui_BattValue4, ui_BattValue5};
  for (int i = 0; i < 6; i++) {
    lv_label_set_text(titles[i], batteryCharging ? LV_SYMBOL_CHARGE " " T_BATT : T_BATT);
    lv_bar_set_value(bars[i], batteryLevel, LV_ANIM_OFF);
    lv_label_set_text(values[i], text);
  }
}

void setupDepthInter(lv_event_t * e){
    SendCommand(CMD_SETUP_D_I, 0.0);
}

void setupdepthF(lv_event_t * e){
    SendCommand(CMD_SETUP_D_I_F, 0.0);
}

void setup(){
  auto cfg = M5.config();
  M5.begin(cfg);

  m5prf.begin("m5-ctnr", false); 
    // Loads these settings at boot
    eject_status = m5prf.getBool("ejectAddon", false); //boolean here is used if key does not exist yet
    dark_mode = m5prf.getBool("Darkmode", true);       // ^ (basically first boot defaults, saving settings surives a re-flash!)
    vibrate_mode = m5prf.getBool("Vibrate", true);
    touch_home= m5prf.getBool("Lefty", false);       // = touchcreen. There apears to be no actual lefthanded mode anywhere
    home_wifi = m5prf.getBool("HomeWifi", false);    // Connect the OSSM via the home WiFi, see ossm_link.h
    charge_ma = m5prf.getInt("ChargeMa", BATTERY_CHARGE_CURRENT);
    streaming_on = m5prf.getBool("Streaming", false);
    // An add-on since 2.7.5: it stays on where it was in use
    const bool streamingChosen = m5prf.isKey("Streaming");
    shortcut = m5prf.getUChar("Shortcut", 0);
    if (m5prf.getBytesLength("QuickTiles") == sizeof(quickLayout))
      m5prf.getBytes("QuickTiles", &quickLayout, sizeof(quickLayout));
    swipe_down = m5prf.getUChar("SwipeDown", 1);
    boot_tune = m5prf.getBool("BootTune", true);
    full_sound = m5prf.getBool("FullSound", true);
    boot_animation = m5prf.getBool("BootAnim", true);
    if (m5prf.isKey("BootText")) m5prf.getString("BootText", boot_text, sizeof(boot_text));
    hold_ms = constrain(m5prf.getInt("HoldMs", 1000), 500, 3000);
    speed_cap = constrain(m5prf.getInt("SpeedCap", 100), 10, 100);
    depth_cap = constrain(m5prf.getInt("DepthCap", 100), 10, 100);
    uint32_t colors[PAGES_COLORS];
    own_theme = m5prf.isKey("Theme") && m5prf.getBytes("Theme", colors, sizeof(colors)) == sizeof(colors);
    if (own_theme) pagesSetTheme(colors);
    speed_boost = constrain(m5prf.getUChar("SpeedBoost", 2), 1, 3);
    brightness = constrain(m5prf.getUChar("Brightness", 1), 0, 2);
    touchSoundSet(m5prf.getUChar("TapSound", 2), m5prf.getUChar("TapVolume", 0));  // Tap, low
  m5prf.end();

  M5.Power.setChargeCurrent(charge_ma);
  powerKeyBegin();
  LogDebug("\n Starting");      // Start LogDebug

  WiFi.persistent(false);  // only persist credentials we have accepted
  WiFi.mode(WIFI_STA);
  LogDebug(WiFi.macAddress());
  // Looks for the OSSM, and joins the home WiFi where the OSSM is
  homeWifiBegin(home_wifi);

  // Init ESP-NOW
  if (esp_now_init() != ESP_OK) {
    Serial.println("Error initializing ESP-NOW");
  }

  // Search by broadcast until an OSSM answers (espnow_link.h)
  esp_now_peer_info_t peerInfo = {};
  peerInfo.channel = 0;  // the current channel
  peerInfo.encrypt = false;
  memcpy(peerInfo.peer_addr, BROADCAST_ADDRESS, 6);
  if (esp_now_add_peer(&peerInfo) != ESP_OK){
    Serial.println("Failed to add peer");
  }
  EspNowRadio espNow;
  espNow.send = espNowSend;
  espNow.replacePeer = espNowReplacePeer;
  espNow.random = esp_random;
  espNow.prove = espNowProve;
  espNowLinkBegin(espNow);
  // Only the OSSM it is paired with
  m5prf.begin("m5-ctnr", true);
  if (m5prf.getBytesLength("OssmMac") == 6 && m5prf.getBytes("OssmMac", storedOssm, 6) == 6) espNowLinkExpect(storedOssm);
  if (m5prf.isKey("OssmName")) m5prf.getString("OssmName", storedName, sizeof(storedName));
  m5prf.end();
  // Register for a callback function that will be called when data is received
  esp_now_register_recv_cb(OnDataRecv);

  xTaskCreatePinnedToCore(espNowRemoteTask,      /* Task function. */
                            "espNowRemoteTask",  /* name of task. */
                            4096,               /* Stack size of task */
                            NULL,               /* parameter of the task */
                            5,                  /* priority of the task */
                            &eRemote_t,         /* Task handle to keep track of created task */
                            0);                 /* pin task to core 0 */
  delay(200);
  
  encoder1.attachHalfQuad(ENC_1_CLK, ENC_1_DT);
  encoder2.attachHalfQuad(ENC_2_CLK, ENC_2_DT);
  encoder3.attachHalfQuad(ENC_3_CLK, ENC_3_DT);
  encoder4.attachHalfQuad(ENC_4_CLK, ENC_4_DT);
  boardTest();
  keyPins();
  keyBegin();
  Button2.attachClick(click2);
  Button2.setPressMs(800);
  Button3.attachClick(click3);
  Button3.attachLongPressStart(c3long);
  Button3.attachDoubleClick(c3double);
  Button3.attachLongPressStop(c3released);

  // Initialize `disp_buf` display buffer with the buffer(s).
  // lv_draw_buf_init(&draw_buf, LV_HOR_RES_MAX, LV_VER_RES_MAX);
  showBrightness();
  M5.Display.setEpdMode(epd_mode_t::epd_fastest); // fastest but very-low quality.
  if (M5.Display.width() < M5.Display.height())
  { /// Landscape mode.
  M5.Display.setRotation(M5.Display.getRotation() ^ 1);
  }
  
  lv_init();
  lv_tick_set_cb(my_tick_function);

  display = lv_display_create(HOR_RES, VER_RES);
  lv_display_set_flush_cb(display, my_display_flush);

  static lv_color_t buf1[HOR_RES * 15]; 
  lv_display_set_buffers(display, buf1, nullptr, sizeof(buf1), LV_DISPLAY_RENDER_MODE_PARTIAL);

  indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, my_touchpad_read);
  touchSoundAttach(indev);
  pagesAttach(indev);
  ui_init();
  pagesInit(dark_mode, PAGES_ACTIONS);

  if(eject_status == true){
  lv_obj_add_state(ui_ejectaddon, LV_STATE_CHECKED);
  lv_obj_clear_state(ui_EJECTSettingButton, LV_STATE_DISABLED);
  lv_obj_clear_state(ui_HomeButtonL, LV_STATE_DISABLED);
  }
  if(dark_mode == true){
  lv_obj_add_state(ui_darkmode, LV_STATE_CHECKED);
  }
  if (!canVibrate()) lv_obj_add_flag(ui_vibrate, LV_OBJ_FLAG_HIDDEN);
  if(vibrate_mode == true){
  lv_obj_add_state(ui_vibrate, LV_STATE_CHECKED);
  }
  if(touch_home == true){
  lv_obj_add_state(ui_lefty, LV_STATE_CHECKED);
  }
  if(home_wifi == true){
  lv_obj_add_state(ui_homewifi, LV_STATE_CHECKED);
  }
  // The OSSM's pattern list from an earlier sync, and the firmware detected last
  ossmLinkBegin();
  ossmWsBegin();
  webSettingsBegin(WEB_ACTIONS);
  ostBegin();
  if (!streamingChosen && ostPaired()) streaming_on = true;
  m5prf.begin("m5-ctnr", true);
  firmware = (OssmFirmware)m5prf.getUChar("Firmware", (uint8_t)OssmFirmware::Unknown);
  m5prf.end();
  beginOnboarding();
  // The pattern the OSSM starts with: ossm-rs its first; as 2.2.0 otherwise
  lv_roller_set_options(ui_PatternS, profile().patterns, LV_ROLLER_MODE_NORMAL);
  lv_roller_set_selected(ui_PatternS, profile().initialPattern, LV_ANIM_OFF);
  pattern = profile().initialPattern;
  lv_roller_get_selected_str(ui_PatternS, patternstr, sizeof(patternstr));
  lv_label_set_text(ui_HomePatternLabel,patternstr);
  applyFirmware(true);
  // Direct: read the OSSM's patterns once at start (home WiFi syncs when it is
  // joined). An OSSM with the device link says when that is possible.
  if (!home_wifi && !pagesUsed()) ossmLinkSync(OssmLinkMode::Keep);

  // Tap the status for the viewer QR code
  lv_obj_add_flag(ui_connect, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(ui_connect, showViewerQr, LV_EVENT_CLICKED, NULL);
  lv_obj_add_flag(ui_wifistatus, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(ui_wifistatus, showViewerQr, LV_EVENT_CLICKED, NULL);
  lv_obj_add_event_cb(ui_wifisetup, startWifiSetup, LV_EVENT_CLICKED, NULL);
  lv_obj_add_event_cb(ui_update, startUpdate, LV_EVENT_CLICKED, NULL);
  overlayOnClose(overlayClosed);

  remoteUpdateBegin(BATTERY_CHARGE_CURRENT, drawUpdateProgress);
  if (!remoteUpdateTakeRolledBack()) {
    playBootAnimation();
    boardUpdate(batteryLevel);
    log_i("Remote PCB: %s", boardThere ? "found" : "not found");
    if (!boardThere) {
      overlayShowMessage("No remote PCB found", "This firmware is meant for an M5 on the OSSM M5 Remote PCB, with its knobs, "
                                                "START/STOP key and battery. Switch the M5 off before you connect it.");
    }
  } else {
    overlayShowMessage("Update undone", "The new firmware did not start properly. The remote went back to " APP_VERSION ".");
  }
}

void loop()
{
     bool changed=false;
     updateBattery();
     boardUpdate(batteryLevel);

     M5.update();
     homeWifiUpdate(wifiNeeds());
     updateImprov();
     wifiSetupUpdate();
     updateJoin();
     if (home_wifi != homeWifiEnabled()) {
       home_wifi = homeWifiEnabled();
       check(ui_homewifi, home_wifi);
     }
     remoteUpdateLoop();
     pairingLoop();
     webSettingsLoop();
     updateWifiStatus();
     updateHomeStatus();
     followDevice(ossmView.pulling);
     updateFlow();
     naming.update(device, millis());
     rememberOssm();
     updateOssms();
     updateApps();
     updateOnboarding();
     updateLinkSync();
     handleKey();

     static uint32_t linkGeneration = 0;
     if (ossmLinkGeneration() != linkGeneration) {
       linkGeneration = ossmLinkGeneration();
       applyFirmware(false);
       applyPatterns();
     }
     applyFirmware(false);
     // The OSSM was found, or came back
     if (espNowLinkTakeConnected(millis())) {
       applyLimits();
       if (lv_scr_act() == ui_Start) lv_scr_load_anim(ui_Home, LV_SCR_LOAD_ANIM_FADE_ON, 20, 0, false);
     }
     if (profile().limitsFromHeartbeat) applyLimits();
     // Never with the device link: then the remote follows the OSSM
     if (espNowLinkTakeResync()) {
       applyFirmware(false);
       if (profile().resyncOnConnect && settingsSent) sendAllSettings();
     }
     if (profile().namedSensation) pagesShowSensation(patternstr, (int)sensation, !deviceLink() || settings.known());
     sampleKnobs();
     updatePages();
     // The setup closed: after saving, or after it timed out
     if (setupPanel && !wifiSetupActive()) {
       setupPanel = false;
       overlayHide();
       char ssid[33], password[65];
       if (wifiSetupTake(ssid, password)) {
         useNewWifi(ssid, password, false);
         memset(password, 0, sizeof(password));
       }
     }
     if (webPanel) {
       if (!overlayVisible()) webPanel = false;
       else if (webSettingsIsOpen()) overlaySetWeb(webSettingsUsed());
       else {
         webPanel = false;
         overlayHide();
       }
     }
     // An update from the page for a computer
     if (remoteUpdateBusy() && !updatePanel) {
       overlayShowUpdate(APP_VERSION, nullptr, nullptr, updateButtonPressed);
       updatePanel = true;
       webPanel = pairingPanel = false;
     }
     if (updatePanel) {
       if (remoteUpdateIsOpen() || remoteUpdateBusy()) showUpdateProgress();
       else {
         // Closed by itself: too long open, or too many wrong codes
         updatePanel = false;
         overlayHide();
       }
     }
     if (pairingPanel) {
       if (!overlayVisible()) pairingPanel = false;
       else if (pairingIsOpen()) overlaySetPairing(pairingResult());
       else {
         // Closed by itself: too long open, or too many wrong codes
         pairingPanel = false;
         overlayHide();
       }
     }
     updatePowerKey();
     lv_task_handler();
     // Not on the 2.2.0 screens, which have no setting for it, nor where the
     // sounds are chosen: those play themselves
     touchSoundLoop(pagesUsed() && pagesCurrent() != Page::Sound);
     Button2.tick(keyDown(Button2));
     Button3.tick(keyDown(Button3));
     torqueHold.finish(Button2.isIdle());
     boostHold.finish(Button3.isIdle());
     dropBoostedPress();
     // The stop warning owns the input. Discard turns rather than replaying
     // them after acknowledgement. The middle key is handled by handleKey().
     if (pagesStopWarning()) {
       clearButtonPresses();
       encoder1.setCount(0);
       encoder2.setCount(0);
       encoder3.setCount(0);
       encoder4.setCount(0);
       delay(5);
       return;
     }
     // A button closes a panel and does nothing else, so the machine cannot be
     // started from behind it. While installing nothing does. With ossm-rs the
     // middle key still stops, and the right knob presses the update button.
     if (updatePanel || (pagesUsed() && overlayVisible())) {
       bool middle = mxclick_short_waspressed;  // with pages.h: handleKey()
       bool right = click3_short_waspressed;
       bool other = click2_short_waspressed || click3_long_waspressed || click3_double_waspressed;
       clearButtonPresses();
       if (!remoteUpdateBusy()) {
         if (right && updatePanel && pagesUsed()) updateButtonPressed();
         else if (middle || right || other) {
           overlayHide();
           overlayClosed();
         }
       }
       delay(5);
       return;
     }

     turnForce();
     switch(st_screens){
      
     case ST_UI_START: //Menu With logo after boot
      {
        if(lv_obj_has_state(ui_lefty, LV_STATE_CHECKED) == 1){
          touch_disabled = true;
        }

        if(click2_short_waspressed == true){
         lv_obj_send_event(ui_StartButtonL, LV_EVENT_CLICKED, NULL);
        } else if(mxclick_short_waspressed == true){
         lv_obj_send_event(ui_StartButtonM, LV_EVENT_CLICKED, NULL);
        } else if(click3_short_waspressed == true){
         lv_obj_send_event(ui_StartButtonR, LV_EVENT_CLICKED, NULL);
        }
      }
      break;

      case ST_UI_HOME: //Menu with OSSM control sliders
      {
        if(lv_obj_has_state(ui_lefty, LV_STATE_CHECKED) == 1){
          touch_disabled = true;
        }

          //RampHelper
          nowMs = millis();
          if (nowMs - rampMs <= rampTime && rampEnabled == true){ 
              if (rampValue <= maxRamp && encId == activeEncId){
            				++rampValue;
              }
          }else{
          rampValue = 1;
          activeEncId = encId;
          }

        if (deviceLink()) {
          homeDeviceControls();
        } else {
        //
        // Encoder 1 Speed 
        //
        if(lv_slider_is_dragged(ui_homespeedslider) == false){ //if knob gets rotated
          changed = false;
          lv_slider_set_value(ui_homespeedslider, speed, LV_ANIM_OFF);

          if (encoder1.getCount() >= 2){      //speed up
            changed = true;
            speed += rampValue * speedBoost();
            encoder1.setCount(0);
            rampMs = millis();
            encId = 1;
		      }else if (encoder1.getCount() <= -2){      //speed down
            changed = true;
            speed -= rampValue * speedBoost();
            encoder1.setCount(0);
            rampMs = millis();
            encId = 1;
          }

          //speed min-max bounds
          if (speed < 0){
            changed = true;
            speed = 0;
          }
          if (speed > speedlimit){
            holdLegacy(MachineSetting::Speed);
            changed = true;
            speed = speedlimit;
          }
          
          //send speed
          if (changed) {
            SendCommand(CMD_SPEED, speed);
          }
        
        
        }else if (lv_slider_get_value(ui_homespeedslider) != speed){ //if slider moved
            speed = lv_slider_get_value(ui_homespeedslider);
            SendCommand(CMD_SPEED, speed);
        }
        const int valueWidth = pagesUsed() ? 1 : 6;
        char speed_v[7];
        dtostrf(speed, valueWidth, 0, speed_v);
        lv_label_set_text(ui_homespeedvalue, speed_v);

        //
        // Encoder 2 Depth 
        //
        if(lv_slider_is_dragged(ui_homedepthslider) == false){ //if knob gets rotated
          changed = false;
          lv_slider_set_value(ui_homedepthslider, depth, LV_ANIM_OFF);

		      if (encoder2.getCount() >= 2){      //depth up
            changed = true;
            depth += rampValue;
            if (dynamicStroke == true){
              stroke += rampValue;
            }
            encoder2.setCount(0);
            rampMs = millis();
            encId = 2;
		      }else if (encoder2.getCount() <= -2){      //depth down
            changed = true;
            depth -=rampValue;
            if (dynamicStroke == true){
              stroke -= rampValue;
              if(stroke >= depth){
                stroke = depth;
              }
            }
            encoder2.setCount(0);
            rampMs = millis();
            encId = 2;
          }

          //depth min-max bounds
          if (depth < 0){
            changed = true;
            depth = 0;
          }
          if (depth > maxdepthinmm){
            holdLegacy(MachineSetting::Depth);
            changed = true;
            depth = maxdepthinmm;
          }
          
          //send depth
          if (changed) {
            SendCommand(CMD_DEPTH, depth);
            SendCommand(CMD_STROKE, stroke);
          }
        }else if(lv_slider_get_value(ui_homedepthslider) != depth){
            depth = lv_slider_get_value(ui_homedepthslider);
            SendCommand(CMD_DEPTH, depth);
            SendCommand(CMD_STROKE, stroke);
        }
        char depth_v[7];
        dtostrf(depth, valueWidth, 0, depth_v);
        lv_label_set_text(ui_homedepthvalue, depth_v);
        
        //
        // Encoder 3 Stroke 
        //
        if(lv_slider_is_dragged(ui_homestrokeslider) == false){ //if knob gets rotated
          changed = false;
          lv_bar_set_start_value(ui_homestrokeslider, depth - stroke, LV_ANIM_OFF);
          lv_slider_set_value(ui_homestrokeslider, depth, LV_ANIM_OFF);


		      if (encoder3.getCount() >= 2){      //Stroke up
            changed = true;
            stroke -= rampValue;
            encoder3.setCount(0);
            rampMs = millis();
            encId = 3;
		      }else if (encoder3.getCount() <= -2){      //Stroke down
            changed = true;
            stroke += rampValue;
            encoder3.setCount(0);
            rampMs = millis();
            encId = 3;
          }

          //Stoke min-max bounds
          if (stroke < 0){
            changed = true;
            stroke = 0;
          }
          if (stroke > maxdepthinmm){
            holdLegacy(MachineSetting::Stroke);
            changed = true;
            stroke = maxdepthinmm;
          }
          
          //send stroke
          if (changed) {
            SendCommand(CMD_STROKE, stroke);
            SendCommand(CMD_DEPTH, depth);
          }

        } else if(lv_slider_get_left_value(ui_homestrokeslider) != depth - stroke){
            stroke = depth - lv_slider_get_left_value(ui_homestrokeslider);
            SendCommand(CMD_STROKE, stroke);
        } else if(lv_slider_get_value(ui_homestrokeslider) != depth){
            depth = lv_slider_get_value(ui_homestrokeslider);
            SendCommand(CMD_DEPTH, depth);
        }

        char stroke_v[7];
        dtostrf(stroke, valueWidth, 0, stroke_v);
        lv_label_set_text(ui_homestrokevalue, stroke_v);  //was lv_label_set_text(ui_homestrokevalue, stroke_v);

        //
        // Encoder4 Sensation
        //
        if(lv_slider_is_dragged(ui_homesensationslider) == false){
          changed = false;
          lv_slider_set_value(ui_homesensationslider, sensation, LV_ANIM_OFF);

		      if (encoder4.getCount() >= 2){      //Stroke up
            changed = true;
            sensation += 2;
            encoder4.setCount(0);
            rampMs = millis();
            encId = 4;
		      }else if (encoder4.getCount() <= -2){      //Stroke down
            changed = true;
            sensation -= 2;
            encoder4.setCount(0);
            rampMs = millis();
            encId = 4;
            
          }

          //Stoke min-max bounds
          if (sensation < -100){
            changed = true;
            sensation = -100;
          }
          if (sensation > 100){
            changed = true;
            sensation = 100;
          }

          if (changed) {
            SendCommand(CMD_SENSATION, sensation);
          }          
        } else if(lv_slider_get_value(ui_homesensationslider) != sensation){
            sensation = lv_slider_get_value(ui_homesensationslider);
            SendCommand(CMD_SENSATION, sensation);
        }
        } // without the device link

        if(pagesUsed() && (click2_short_waspressed || click3_short_waspressed)){
          if (click2_short_waspressed) pagesLeft();
          else pagesRight();
        } else if(click2_short_waspressed == true){
         lv_obj_send_event(ui_HomeButtonL, LV_EVENT_CLICKED, NULL);
        } else if(mxclick_short_waspressed == true){
         lv_obj_send_event(ui_HomeButtonM, LV_EVENT_CLICKED, NULL);
        } else if(click3_short_waspressed == true){
         lv_obj_send_event(ui_HomeButtonR, LV_EVENT_CLICKED, NULL);
        } else if(pagesUsed() ? click3_long_released : click3_long_waspressed){
          sensation = 0;        //reset sensation to zero
          SendCommand(CMD_SENSATION, sensation);
        }else if(click3_double_waspressed == true){
          if (dynamicStroke == false){
            dynamicStroke = true;;            /// dynamicStroke = !dynamicStroke; crashes M5 for some reason
          }else{
            dynamicStroke = false;;
          }
          if (stroke >= depth && !deviceLink()){
            stroke = depth;
          }
        }
      }
      break;

      case ST_UI_PAGES: // The menu and lists of pages.h
      {
        int turned = encoder4.getCount();
        if (abs(turned) >= 2) {
          encoder4.setCount(0);
          pagesTurn(turned / 2);
        }
        int left = encoder1.getCount();
        if (abs(left) >= 2) {
          encoder1.setCount(0);
          pagesLeftKnob(left / 2);
        }
        // Turning down while a limit is asked about: at once, back on Control
        if (pagesAsksLimit() && (left <= -2 || encoder2.getCount() <= -2 || encoder3.getCount() >= 2)) {
          pagesLeft();
          if (left <= -2) encoder1.setCount(left);
          break;
        }
        // Turns made here do not count later
        encoder2.setCount(0);
        encoder3.setCount(0);
        if (click2_short_waspressed) pagesLeft();
        else if (click3_short_waspressed) pagesRight();
        // On the limits holding it is also for turning the speed faster
        else if (pagesCurrent() == Page::Limits ? click3_long_released : click3_long_waspressed) pagesRightHold();
        else if (click3_double_waspressed) pagesRightDouble();
      }
      break;

      case ST_UI_MENUE:
      {
        if(lv_obj_has_state(ui_lefty, LV_STATE_CHECKED) == 1){
          touch_disabled = true;
        }
        if(encoder4.getCount() > encoder4_enc + 2){
          LogDebug("next");
          lv_group_focus_next(ui_g_menue);
          encoder4_enc = encoder4.getCount();
        } else if(encoder4.getCount() < encoder4_enc -2){
          lv_group_focus_prev(ui_g_menue);
          LogDebug("Preview");
          encoder4_enc = encoder4.getCount();
        }

        if(click2_short_waspressed == true){
         lv_obj_send_event(ui_MenueButtonL, LV_EVENT_CLICKED, NULL);
        } else if(mxclick_short_waspressed == true){
         lv_obj_send_event(ui_MenueButtonM, LV_EVENT_CLICKED, NULL);
        } else if(click3_short_waspressed == true){
         lv_obj_send_event(lv_group_get_focused(ui_g_menue), LV_EVENT_CLICKED, NULL);
        } else if(click3_long_waspressed == true && profile().reboot){
         SendCommand(CMD_REBOOT, 0);
        }
      }
      break;

      case ST_UI_PATTERN:
      {
        if(lv_obj_has_state(ui_lefty, LV_STATE_CHECKED) == 1){
          touch_disabled = true;
        }
        if(encoder4.getCount() > encoder4_enc + 2){
          LogDebug("next");
          uint32_t t = LV_KEY_DOWN;
          lv_obj_send_event(ui_PatternS, LV_EVENT_KEY, &t);
          encoder4_enc = encoder4.getCount();
        } else if(encoder4.getCount() < encoder4_enc -2){
          uint32_t t = LV_KEY_UP;
          lv_obj_send_event(ui_PatternS, LV_EVENT_KEY, &t);
          LogDebug("Preview");
          encoder4_enc = encoder4.getCount();
        }
         if(click2_short_waspressed == true){
         lv_obj_send_event(ui_PatternButtonL, LV_EVENT_CLICKED, NULL);
        } else if(mxclick_short_waspressed == true){
         lv_obj_send_event(ui_PatternButtonM, LV_EVENT_CLICKED, NULL);
        } else if(click3_short_waspressed == true){
         lv_obj_send_event(ui_PatternButtonR, LV_EVENT_CLICKED, NULL);
        }
      }
      break;

      case ST_UI_Torqe: // OSSM-Stroke only (the menu hides it with ossm-rs)
      {
        if(lv_obj_has_state(ui_lefty, LV_STATE_CHECKED) == 1){
          touch_disabled = true;
        }
        // Encoder 1 Torqe Out
        if(lv_slider_is_dragged(ui_outtroqeslider) == false){
          if (encoder1.getCount() != torqe_f_enc){
            lv_slider_set_value(ui_outtroqeslider, torqe_f, LV_ANIM_OFF);
            if(encoder1.getCount() <= 0){
              encoder1.setCount(0);
            } else if (encoder1.getCount() >= Encoder_MAP){
              encoder1.setCount(Encoder_MAP);
            } 
            torqe_f_enc = encoder1.getCount();
            torqe_f = fscale(0, Encoder_MAP, 50, 200, torqe_f_enc, 0);
            SendCommand(CMD_TORQUE_F, torqe_f);
          }
        } else if(lv_slider_get_value(ui_outtroqeslider) != torqe_f){
            torqe_f_enc = fscale(50, 200, 0, Encoder_MAP, torqe_f, 0);
            encoder1.setCount(torqe_f_enc);
            torqe_f = lv_slider_get_value(ui_outtroqeslider);
            SendCommand(CMD_TORQUE_F, torqe_f);
        }
        char torqe_f_v[7];
        dtostrf((torqe_f*-1), 6, 0, torqe_f_v);
        lv_label_set_text(ui_outtroqevalue, torqe_f_v);

        // Encoder 4 Torqe IN
        if(lv_slider_is_dragged(ui_introqeslider) == false){
          if (encoder4.getCount() != torqe_r_enc){
            lv_slider_set_value(ui_introqeslider, torqe_r, LV_ANIM_OFF);
            if(encoder4.getCount() <= 0){
              encoder4.setCount(0);
            } else if (encoder4.getCount() >= Encoder_MAP){
              encoder4.setCount(Encoder_MAP);
            } 
            torqe_r_enc = encoder4.getCount();
            torqe_r = fscale(0, Encoder_MAP, 20, 200, torqe_r_enc, 0);
            SendCommand(CMD_TORQUE_R, torqe_r);
          }
        } else if(lv_slider_get_value(ui_introqeslider) != torqe_r){
            torqe_r_enc = fscale(20, 200, 0, Encoder_MAP, torqe_r, 0);
            encoder4.setCount(torqe_r_enc);
            torqe_r = lv_slider_get_value(ui_introqeslider);
            SendCommand(CMD_TORQUE_R, torqe_r);
        }
        char torqe_r_v[7];
        dtostrf(torqe_r, 6, 0, torqe_r_v);
        lv_label_set_text(ui_introqevalue, torqe_r_v);

         if(click2_short_waspressed == true){
         lv_obj_send_event(ui_TorqeButtonL, LV_EVENT_CLICKED, NULL);
        } else if(mxclick_short_waspressed == true){
         lv_obj_send_event(ui_TorqeButtonM, LV_EVENT_CLICKED, NULL);
        } else if(click3_short_waspressed == true){
         lv_obj_send_event(ui_TorqeButtonR, LV_EVENT_CLICKED, NULL);
        }
      }
      break;

      case ST_UI_EJECTSETTINGS:
      {
        if(lv_obj_has_state(ui_lefty, LV_STATE_CHECKED) == 1){
          touch_disabled = true;
        }
        
         if(click2_short_waspressed == true){
         lv_obj_send_event(ui_EJECTButtonL, LV_EVENT_CLICKED, NULL);
        } else if(mxclick_short_waspressed == true){
         lv_obj_send_event(ui_EJECTButtonM, LV_EVENT_CLICKED, NULL);
        } else if(click3_short_waspressed == true){
         
        }
      }
      break;

      case ST_UI_SETTINGS: //Settings Menu
      {
        touch_disabled = false;

        if(encoder4.getCount() > encoder4_enc + 2){
          LogDebug("next");
          lv_group_focus_next(ui_g_settings);
          encoder4_enc = encoder4.getCount();
        } else if(encoder4.getCount() < encoder4_enc -2){
          lv_group_focus_prev(ui_g_settings);
          LogDebug("Preview");
          encoder4_enc = encoder4.getCount();
        }

        // The buttons under Save, Home and Menu
        if(click2_short_waspressed == true){
         lv_obj_send_event(ui_SettingsButtonL, LV_EVENT_CLICKED, NULL);
        } else if(mxclick_short_waspressed == true){
         lv_obj_send_event(ui_SettingsButtonM, LV_EVENT_CLICKED, NULL);
        } else if(click3_short_waspressed == true){
         lv_obj_send_event(ui_SettingsButtonR, LV_EVENT_CLICKED, NULL);
        }
      }
      break;

     }
     clearButtonPresses();

  delay(5);
}

void espNowRemoteTask(void *pvParameters)
{
  uint32_t heartbeatAt = millis() - ESPNOW_HEARTBEAT_INTERVAL_MS;
  for(;;){
    uint32_t now = millis();
    // To the OSSM, or a broadcast that finds one
    if (now - heartbeatAt >= ESPNOW_HEARTBEAT_INTERVAL_MS) {
      heartbeatAt = now;
      espNowLinkHeartbeat();
    }
    espNowLinkTick(now);
    vTaskDelay(ESPNOW_TICK_MS / portTICK_PERIOD_MS);
  }
}

/*
void cumscreentask(void *pvParameters)
{
  for(;;)
  {
    M5.Lcd.setTextColor(FrontColor);
    if(encoder1.getCount() != cum_s_enc)
    {
    cum_s_enc = encoder1.getCount();
    cum_speed = map(constrain(cum_s_enc,0,Encoder_MAP),0,Encoder_MAP,1000,30000);
    M5.Lcd.fillRect(199,S1Pos,85,30,BgColor);
    M5.Lcd.setCursor(200,S1Pos+progheight-5);
    M5.Lcd.print(cum_speed);
    SendCommand(CUMSPEED, cum_speed, CUM);
    }

  if(encoder2.getCount() != cum_t_enc)
    {
    cum_t_enc = encoder2.getCount();
    cum_time = map(constrain(cum_t_enc,0,Encoder_MAP),0,Encoder_MAP,0,60);
    M5.Lcd.fillRect(199,S2Pos,85,30,BgColor);
    M5.Lcd.setCursor(200,S2Pos+progheight-5);
    M5.Lcd.print(cum_time);
    SendCommand(CUMTIME, cum_time, CUM);
    }

   if(encoder3.getCount() != cum_si_enc)
    {
    cum_si_enc = encoder3.getCount();
    cum_size = map(constrain(cum_si_enc,0,Encoder_MAP),0,Encoder_MAP,0,40);
    M5.Lcd.fillRect(199,S3Pos,85,30,BgColor);
    M5.Lcd.setCursor(200,S3Pos+progheight-5);
    M5.Lcd.print(cum_size);
    SendCommand(CUMSIZE, cum_size, CUM);
    }

   if(encoder4.getCount() != cum_a_enc)
    {
    cum_a_enc = encoder4.getCount();
    cum_accel = map(constrain(cum_a_enc,0,Encoder_MAP),0,Encoder_MAP,0,20);
    M5.Lcd.fillRect(199,S4Pos,85,30,BgColor);
    M5.Lcd.setCursor(200,S4Pos+progheight-5);
    M5.Lcd.print(cum_accel);
    SendCommand(CUMACCEL, cum_accel, CUM);
    }
  vTaskDelay(100);
  }
}
*/


// START/STOP is read by a task of its own, every 2 ms: between drawing the
// screen a quick second press would be missed.
struct KeyEvent {
  bool down;
  uint32_t at;
};
static QueueHandle_t keyEvents = nullptr;

static void keyTask(void *) {
  bool shown = false, last = false;
  uint32_t since = 0;
  for (;;) {
    bool level = keyDown(Button1);
    uint32_t now = millis();
    if (level != last) {
      last = level;
      since = now;
    }
    // The contacts bounce for a few ms
    if (level != shown && now - since >= 10) {
      shown = level;
      KeyEvent event = {level, now};
      xQueueSend(keyEvents, &event, 0);
    }
    vTaskDelay(pdMS_TO_TICKS(2));
  }
}

static void keyBegin() {
  keyEvents = xQueueCreate(16, sizeof(KeyEvent));
  xTaskCreatePinnedToCore(keyTask, "key", 2048, nullptr, 3, nullptr, 1);
}

// One event per round of loop(): the next press must see what this one did
static void handleKey() {
  static uint32_t downAt = 0;
  static bool swallow = false;
  KeyEvent event;
  if (xQueueReceive(keyEvents, &event, 0) != pdTRUE) return;
  if (event.down) {
    downAt = event.at;
    swallow = panelClosed = false;
    if (!pagesUsed()) return;
    if (remoteUpdateBusy()) {
      // Nothing but STOP
      swallow = true;
      if (middleStops()) pagesStop();
      return;
    }
    if (pagesStopWarning()) {
      pagesMiddleDown();
      return;
    }
    if (overlayVisible()) {
      // Closes the panel, and stops what runs
      overlayHide();
      overlayClosed();
      panelClosed = true;
      if (!middleStops()) {
        swallow = true;
        return;
      }
    }
    // The first press must actually stop motion. Never turn a pair of
    // START/STOP presses, a screen tap or a panel dismissal into retraction.
    const bool running = machineState(device) == MachineState::Active && !device.stopping;
    stopSent = false;
    physicalStop = true;
    pagesMiddleDown();
    physicalStop = false;
    if (stopSent && !panelClosed && pullOutContext())
      stopClicks.down(event.at, device.generation, running);
    else stopClicks.cancel();
    vibrate();  // waits: after STOP
  } else if (swallow) {
    swallow = false;
  } else if (pagesUsed()) {
    pagesMiddleUp();
    stopClicks.up(event.at);
  } else if (event.at - downAt < 800) {
    mxclick_short_waspressed = true;
  }
}

// ---- The power button ----

// The power chip does not tell whether the button is down, only that it went
// down or up. The AXP2101 (CoreS3, Core2 v1.1) does; the AXP192 of the older
// Core2 cannot tell when it is let go, so that one switches off by itself.
static const uint8_t AXP_IRQ_ENABLE = 0x41, AXP_IRQ_STATUS = 0x49, AXP_KEY_LEVELS = 0x27;
static const uint8_t AXP_KEY_UP = 0x01, AXP_KEY_DOWN = 0x02, AXP_KEY_ALL = 0x0F;
static PowerHold powerHold;
static bool powerKeyTells = false;

static void powerKeyBegin() {
  if (M5.Power.getType() == m5::Power_Class::pmic_axp2101) {
    auto &axp = M5.Power.Axp2101;
    // The chip itself after 8 s instead of 4: for when the firmware hangs
    axp.writeRegister8(AXP_KEY_LEVELS, (axp.readRegister8(AXP_KEY_LEVELS) & ~0x0C) | 0x08);
    axp.writeRegister8(AXP_IRQ_STATUS, AXP_KEY_UP | AXP_KEY_DOWN);  // from switching on
    powerKeyTells = axp.bitOn(AXP_IRQ_ENABLE, AXP_KEY_UP | AXP_KEY_DOWN);
  }
#ifdef CONFIG_IDF_TARGET_ESP32
  else if (M5.Power.getType() == m5::Power_Class::pmic_axp192) {
    M5.Power.Axp192.writeRegister8(0x36, (M5.Power.Axp192.readRegister8(0x36) & ~0x03) | 0x01);  // 6 s
  }
#endif
}

static uint8_t powerKeyEvents() {
  const uint8_t events = M5.Power.Axp2101.readRegister8(AXP_IRQ_STATUS) & (AXP_KEY_UP | AXP_KEY_DOWN);
  if (events) M5.Power.Axp2101.writeRegister8(AXP_IRQ_STATUS, events);
  return events;
}

static void switchOff(bool released) {
  // The STOP is repeated by the ESP-NOW task until the OSSM confirms it
  if (middleStops()) SendCommand(CMD_OFF, 0.0);
  if (showActive) ostSend("stop", nullptr);
  for (int level = M5.Display.getBrightness(); level > 0; level -= 8) {
    M5.Display.setBrightness(level);
    delay(12);
  }
  M5.Display.setBrightness(0);
  // Only when it is let go: a button that is down switches it on again
  const unsigned long since = millis();
  while (!released && millis() - since < 3000) {
    released = powerKeyEvents() & AXP_KEY_UP;
    delay(10);
  }
  // The chip's interrupt line must be free, that can switch it on too
  M5.Power.Axp2101.bitOff(AXP_IRQ_ENABLE, AXP_KEY_UP | AXP_KEY_DOWN);
  M5.Power.Axp2101.writeRegister8(AXP_IRQ_STATUS, AXP_KEY_ALL);
  // Not M5.Power.powerOff(): that brings the code for sleeping, which does not
  // fit in the Core2's fast memory
  M5.Power.Axp2101.powerOff();
  delay(1000);
  ESP.restart();  // it did not: better on than dark
}

static void updatePowerKey() {
  if (!powerKeyTells) return;
  const uint8_t events = powerKeyEvents();
  const uint32_t now = millis();
  const bool off = powerHold.update(events & AXP_KEY_DOWN, events & AXP_KEY_UP, now);
  if (off || powerHold.shown(now)) {
    if (!powerOffVisible() && pagesUsed()) {
      uint32_t colors[PAGES_COLORS];
      pagesTheme(colors);
      powerOffTheme(colors);
    }
    powerOffShow(off ? 0 : powerHold.left(now), PowerHold::HOLD_MS,
                 remoteUpdateBusy() || ossmUpdateBusy() ? "An update is being installed!" : middleStops() ? "The machine stops too" : nullptr);
  } else {
    powerOffHide();
  }
  if (off) {
    lv_refr_now(NULL);
    switchOff(false);
  }
}

// Not in loop(), which has pauses while it connects just after switching on
static void playBootAnimation() {
  if (boot_tune) touchSoundTune();
  if (!boot_animation) return;
  if (own_theme) {
    uint32_t colors[PAGES_COLORS];
    pagesTheme(colors);
    bootAnimationTheme(colors);
  }
  bootAnimationText(boot_text);
  bootAnimationStart(APP_VERSION);
  bool skipped = false;
  OneButton *const keys[] = {&Button1, &Button2, &Button3};
  bool idle[3] = {};
  while (bootAnimationRuns()) {
    updatePowerKey();
    lv_timer_handler();
    // Any press skips it; not a key that is down, or not connected, from the start
    for (int i = 0; i < 3; i++) {
      bool pressed = keyDown(*keys[i]);
      if (!pressed) idle[i] = true;
      else if (idle[i]) {
        delay(10);
        if (keyDown(*keys[i])) {
          bootAnimationEnd();
          skipped = true;
        }
      }
    }
    delay(5);
  }
  lv_timer_handler();
  if (skipped) touchSoundTuneStop();  // an own sound may be longer
  while (keyDown(Button1) && idle[0]) delay(5);
  delay(20);
  xQueueReset(keyEvents);
}
 

void click2() {
  if (torqueHold.consumesClick()) return;
  vibrate();
  click2_short_waspressed = true;
} // click2

void click3() {
  if (boostHold.consumesClick()) return;
  vibrate();
  click3_short_waspressed = true;
} // click3

void c3long() {
    vibrate();
  click3_long_waspressed = true;
}

void c3released() { click3_long_released = true; }

void c3double() {
  if (boostHold.consumesClick()) return;
    vibrate();
  click3_double_waspressed = true;
}