#pragma GCC optimize ("Ofast")
#include <M5Unified.h>
#include <ESP32Encoder.h>
#include <esp_now.h>
#include <WiFi.h>
#include <PatternMath.h>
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
#include "language.h"
#include "espnow_link.h"
#include "m5_protocol.h"
#include "ossm_firmware.h"
#include "ossm_link.h"
#include "overlay.h"
#include "ui_ossm.h"
#include "wifi_setup.h"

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

int st_screens = ST_UI_START;



// EEPROM replacement function using Non-volatie memory (NVS)
Preferences m5prf; //initiate an instance of the Preferences library

bool eject_status = false;
bool dark_mode = false;
bool vibrate_mode = true;
bool touch_home = false;
bool home_wifi = false; // connect the OSSM via the home WiFi, see ossm_link.h
bool touch_disabled = false;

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

// Tasks:

TaskHandle_t eRemote_t  = nullptr;  // Esp Now Remote Task

void espNowRemoteTask(void *pvParameters); // Handels the EspNow Remote
bool connectbtn(); //Handels Connectbtn
int64_t touchmenue();

// Makes vibration motor go Brrrrr
void vibrate(int vbr_Intensity = 200, int vbr_Length = 100){
    if(lv_obj_has_state(ui_vibrate, LV_STATE_CHECKED) == 1){
      M5.Power.setVibration(vbr_Intensity);
      vTaskDelay(vbr_Length);
      M5.Power.setVibration(0);
    }
}

void mxclick();
bool mxclick_short_waspressed = false;
void mxlong();
bool mxclick_long_waspressed = false;
void click2();
bool click2_short_waspressed = false;
void click3();
bool click3_short_waspressed = false;
void c3long();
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

  if(touch_disabled != true){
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
  esp_now_peer_info_t peer = {};
  peer.channel = 0;  // the current channel, which follows the home WiFi
  peer.encrypt = false;
  memcpy(peer.peer_addr, to, 6);
  if (esp_now_del_peer(from) != ESP_OK) {
    LogDebug("Failed to remove peer");
    return false;
  }
  if (esp_now_add_peer(&peer) != ESP_OK) {
    LogDebug("Failed to add new peer");
    return false;
  }
  LogDebugFormatted("New peer added successfully, OSSM address: %02X:%02X:%02X:%02X:%02X:%02X\n", to[0], to[1],
                    to[2], to[3], to[4], to[5]);
  return true;
}

// WiFi task: only hands the packet over, the UI is updated in loop()
void OnDataRecv(const uint8_t *mac, const uint8_t *incomingData, int len) {
  espNowLinkReceive(mac, incomingData, len, millis());
}

// Sends a command to the OSSM; false if not connected or not sent
bool SendCommand(int Command, float Value) {
  return espNowLinkSend(Command, Value);
}

void connectbutton(lv_event_t * e)
{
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
void updateWifiStatus()
{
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
    if (availability == HomeWifiAvailability::Unavailable && home_wifi) {
      ossmLinkSync(OssmLinkMode::Keep);
    }
    previous = availability;
    first = false;
  }
  // Home WiFi chosen: sync when the connection comes up (also after a check)
  static bool wasInUse = false;
  if (homeWifiInUse() && !wasInUse && home_wifi && !first) ossmLinkSync(OssmLinkMode::Home);
  wasInUse = homeWifiInUse();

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
  bool wifi_choice = homeWifiAvailability() == HomeWifiAvailability::Available;
  if(wifi_choice && (home_wifi_new != home_wifi || !ossmLinkSucceeded())){
    home_wifi = home_wifi_new;
    m5prf.putBool("HomeWifi", home_wifi);
    homeWifiSetEnabled(home_wifi);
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
  } else if (lv_scr_act() == ui_Home){
    st_screens = ST_UI_HOME;
    speed = lv_slider_get_value(ui_homespeedslider);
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
  if (ossmRs() && pattern != previous) SendCommand(CMD_PATTERN_ENGINE, (float)pattern);
}

// After the OSSM was found, or came back (it may have restarted): it gets the
// remote's pattern and values, so both show the same (ossm-rs)
static void sendAllSettings()
{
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
  float maxSpeed = espNowLinkMaxSpeed();
  float travel = espNowLinkTravel();
  if (!profile().limitsFromHeartbeat) {
    if (!espNowLinkPaired()) return;
    maxSpeed = ossmStrokeSpeedLimit(speedlimit, espNowLinkPairingSpeed());
    travel = espNowLinkPairingTravel();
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

// Follows the detected firmware: menu, fourth value, pattern list and command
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
  uiOssmApply(ossmRs());
  applyPatterns();
}

// Opens the viewer QR code when the address is known
static void showViewerQr(lv_event_t * e)
{
  char url[OSSM_LINK_URL_SIZE];
  if (ossmLinkViewerUrl(url, sizeof(url))) overlayShowViewer(url);
}

// Whether the WiFi setup panel is shown
static bool setupPanel = false;

static void startWifiSetup(lv_event_t * e)
{
  wifiSetupStart();
  overlayShowWifiSetup(wifiSetupJoinQr(), wifiSetupApSsid(), wifiSetupApPassword());
  setupPanel = true;
}

// Closing the WiFi setup panel ends the setup
static void overlayClosed()
{
  setupPanel = false;
  if (wifiSetupActive()) wifiSetupStop();
}

// The connection status at the top of the Home screen; tap it for the viewer QR code
void updateHomeStatus()
{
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
  m5prf.end();

  M5.Power.setChargeCurrent(BATTERY_CHARGE_CURRENT);
  LogDebug("\n Starting");      // Start LogDebug

  WiFi.mode(WIFI_STA);
  LogDebug(WiFi.macAddress());
  // Checks whether the home WiFi is reachable; it is only offered then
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
  espNowLinkBegin(EspNowRadio{espNowSend, espNowReplacePeer});
  // Register for a callback function that will be called when data is received
  esp_now_register_recv_cb(OnDataRecv);

  xTaskCreatePinnedToCore(espNowRemoteTask,      /* Task function. */
                            "espNowRemoteTask",  /* name of task. */
                            3096,               /* Stack size of task */
                            NULL,               /* parameter of the task */
                            5,                  /* priority of the task */
                            &eRemote_t,         /* Task handle to keep track of created task */
                            0);                 /* pin task to core 0 */
  delay(200);
  
  encoder1.attachHalfQuad(ENC_1_CLK, ENC_1_DT);
  encoder2.attachHalfQuad(ENC_2_CLK, ENC_2_DT);
  encoder3.attachHalfQuad(ENC_3_CLK, ENC_3_DT);
  encoder4.attachHalfQuad(ENC_4_CLK, ENC_4_DT);
  Button1.attachClick(mxclick);
  Button1.attachLongPressStart(mxlong);
  Button2.attachClick(click2);
  Button3.attachClick(click3);
  Button3.attachLongPressStart(c3long);
  Button3.attachDoubleClick(c3double);

  // Initialize `disp_buf` display buffer with the buffer(s).
  // lv_draw_buf_init(&draw_buf, LV_HOR_RES_MAX, LV_VER_RES_MAX);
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
  ui_init();  

  if(eject_status == true){
  lv_obj_add_state(ui_ejectaddon, LV_STATE_CHECKED);
  lv_obj_clear_state(ui_EJECTSettingButton, LV_STATE_DISABLED);
  lv_obj_clear_state(ui_HomeButtonL, LV_STATE_DISABLED);
  }
  if(dark_mode == true){
  lv_obj_add_state(ui_darkmode, LV_STATE_CHECKED);
  }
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
  m5prf.begin("m5-ctnr", true);
  firmware = (OssmFirmware)m5prf.getUChar("Firmware", (uint8_t)OssmFirmware::Unknown);
  m5prf.end();
  // The pattern the OSSM starts with: ossm-rs its first; as 2.2.0 otherwise
  lv_roller_set_options(ui_PatternS, profile().patterns, LV_ROLLER_MODE_NORMAL);
  lv_roller_set_selected(ui_PatternS, profile().initialPattern, LV_ANIM_OFF);
  pattern = profile().initialPattern;
  lv_roller_get_selected_str(ui_PatternS, patternstr, sizeof(patternstr));
  lv_label_set_text(ui_HomePatternLabel,patternstr);
  applyFirmware(true);
  // Direct: read the OSSM's patterns once at start (home WiFi syncs when it is joined)
  if (!home_wifi) ossmLinkSync(OssmLinkMode::Keep);

  // Tap the status for the viewer QR code
  lv_obj_add_flag(ui_connect, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(ui_connect, showViewerQr, LV_EVENT_CLICKED, NULL);
  lv_obj_add_flag(ui_wifistatus, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(ui_wifistatus, showViewerQr, LV_EVENT_CLICKED, NULL);
  lv_obj_add_event_cb(ui_wifisetup, startWifiSetup, LV_EVENT_CLICKED, NULL);
  overlayOnClose(overlayClosed);
}

void loop()
{
     bool changed=false;
     const int BatteryLevel = M5.Power.getBatteryLevel();
     String BatteryValue = (String(BatteryLevel, DEC) + "%");
     const char *battVal = BatteryValue.c_str();
     lv_bar_set_value(ui_Battery, BatteryLevel, LV_ANIM_OFF);
     lv_label_set_text(ui_BattValue, battVal);
     lv_bar_set_value(ui_Battery1, BatteryLevel, LV_ANIM_OFF);
     lv_label_set_text(ui_BattValue1, battVal);
     lv_bar_set_value(ui_Battery2, BatteryLevel, LV_ANIM_OFF);
     lv_label_set_text(ui_BattValue2, battVal);
     lv_bar_set_value(ui_Battery3, BatteryLevel, LV_ANIM_OFF);
     lv_label_set_text(ui_BattValue3, battVal);
     lv_bar_set_value(ui_Battery4, BatteryLevel, LV_ANIM_OFF);
     lv_label_set_text(ui_BattValue4, battVal);
     lv_bar_set_value(ui_Battery5, BatteryLevel, LV_ANIM_OFF);
     lv_label_set_text(ui_BattValue5, battVal);

     M5.update();
     homeWifiUpdate();
     wifiSetupUpdate();
     updateWifiStatus();
     updateHomeStatus();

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
       if (profile().resyncOnConnect) sendAllSettings();
       if (lv_scr_act() == ui_Start) lv_scr_load_anim(ui_Home, LV_SCR_LOAD_ANIM_FADE_ON, 20, 0, false);
     }
     if (profile().limitsFromHeartbeat) applyLimits();
     if (profile().namedSensation) uiOssmShowSensation(patternstr, (int)sensation);
     // The setup closed: after saving, or after it timed out
     if (setupPanel && !wifiSetupActive()) {
       setupPanel = false;
       if (wifiSetupTakeSaved()) {
         char text[128];
         snprintf(text, sizeof(text), "The remote now uses %s. Tick WiFi and press Save to use it.", homeWifiSsid());
         overlayShowMessage("WiFi saved", text);
       } else {
         overlayHide();
       }
     }
     lv_task_handler();
     Button1.tick();
     Button2.tick();
     Button3.tick();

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

        //
        // Encoder 1 Speed 
        //
        if(lv_slider_is_dragged(ui_homespeedslider) == false){ //if knob gets rotated
          changed = false;
          lv_slider_set_value(ui_homespeedslider, speed, LV_ANIM_OFF);

          if (encoder1.getCount() >= 2){      //speed up
            changed = true;
            speed += rampValue;
            encoder1.setCount(0);
            rampMs = millis();
            encId = 1;
		      }else if (encoder1.getCount() <= -2){      //speed down
            changed = true;
            speed -=rampValue;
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
        char speed_v[7];
        dtostrf(speed, 6, 0, speed_v);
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
        dtostrf(depth, 6, 0, depth_v);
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
        dtostrf(stroke, 6, 0, stroke_v);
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

        if(click2_short_waspressed == true){
         lv_obj_send_event(ui_HomeButtonL, LV_EVENT_CLICKED, NULL);
        } else if(mxclick_short_waspressed == true){
         lv_obj_send_event(ui_HomeButtonM, LV_EVENT_CLICKED, NULL);
        } else if(click3_short_waspressed == true){
         lv_obj_send_event(ui_HomeButtonR, LV_EVENT_CLICKED, NULL);
        } else if(click3_long_waspressed == true){
          sensation = 0;        //reset sensation to zero
          SendCommand(CMD_SENSATION, sensation);
        }else if(click3_double_waspressed == true){
          if (dynamicStroke == false){
            dynamicStroke = true;;            /// dynamicStroke = !dynamicStroke; crashes M5 for some reason
          }else{
            dynamicStroke = false;;
          }
          if (stroke >= depth){
            stroke = depth;
          }
        }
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
     mxclick_long_waspressed = false;
     mxclick_short_waspressed = false;
     click2_short_waspressed = false;
     click3_short_waspressed = false;
     click3_long_waspressed = false;
     click3_double_waspressed = false;

  delay(5);
}

void espNowRemoteTask(void *pvParameters)
{
  for(;;){
    // To the OSSM, or a broadcast that finds one
    espNowLinkHeartbeat();
    vTaskDelay(ESPNOW_HEARTBEAT_INTERVAL_MS / portTICK_PERIOD_MS);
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


void mxclick() {
  vibrate();
  mxclick_short_waspressed = true;
} 

void mxlong(){
  vibrate(200, 200);
  mxclick_long_waspressed = true;
} 

void click2() {
  vibrate();
  click2_short_waspressed = true;
} // click2

void click3() {
  vibrate();
  click3_short_waspressed = true;
} // click3

void c3long() {
    vibrate();
  click3_long_waspressed = true;
}

void c3double() {
    vibrate();
  click3_double_waspressed = true;
}