#include "home_wifi.h"
#include "moment.h"

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_wifi.h>

#include <atomic>
#include <mutex>

#include "espnow_link.h"

#if __has_include("wifi_secrets.h")
#include "wifi_secrets.h"
#endif

#ifndef HOME_WIFI_SSID
#define HOME_WIFI_SSID ""
#endif
#ifndef HOME_WIFI_PASSWORD
#define HOME_WIFI_PASSWORD ""
#endif

static const unsigned long TEST_TIMEOUT_MS = 20000;
static const unsigned long RETRY_MS = 700;
static const unsigned long INSIST_MS = 10 * 60 * 1000;
// Only access points on one channel are looked for
static const uint32_t SCAN_MS = 250;
// How long the OSSM must be heard on another network before the one that was
// being set up is given up: it tries for up to 40 s
static const unsigned long NEXT_REFUSED_MS = 60000;

struct Network {
  char ssid[33] = "";
  char password[65] = "";
  void set(const char *name, const char *pass) {
    strlcpy(ssid, name, sizeof(ssid));
    strlcpy(password, pass, sizeof(password));
  }
};
static Network stored;    // the one that works
static Network next_;     // being set up, see homeWifiSaveNext
static uint8_t nextFor[6];
static bool useNext = false;
static Network testing;

static bool wanted = false;
static std::atomic<bool> forwardPending{false};
static unsigned long insistUntil = 0;

// Modem sleep is set from the UI loop and the Bluetooth task
static std::mutex sleepLock;
static bool bluetooth = false;
static std::atomic<bool> inUse{false};

// What the driver reports, from the WiFi task
static std::atomic<int> lostReason{0};

static const Network &current() { return useNext ? next_ : stored; }

bool homeWifiConfigured() { return current().ssid[0] != '\0'; }
const char *homeWifiSsid() { return current().ssid; }
const char *homeWifiPassword() { return current().password; }

// Modem sleep makes the radio miss ESP-NOW packets between beacons, but
// must stay on while Bluetooth is on: the chip aborts otherwise
static void applySleep() { WiFi.setSleep(bluetooth || !inUse); }

void homeWifiSetBluetooth(bool on) {
  std::lock_guard<std::mutex> guard(sleepLock);
  bluetooth = on;
  applySleep();
}

static void setInUse(bool on) {
  if (inUse == on) return;
  std::lock_guard<std::mutex> guard(sleepLock);
  inUse = on;
  applySleep();
}

// On `network`, with an address
static bool joined(const Network &network) {
  return WiFi.status() == WL_CONNECTED && (uint32_t)WiFi.localIP() != 0 && WiFi.SSID() == network.ssid;
}

// ---- What channel_follow.h asks for ----

class Radio : public FollowRadio {
 public:
  void tune(uint8_t channel) override {
    wantedChannel = channel;
    setChannel();
  }
  void leave() override {
    stopJoining();
    setInUse(false);
    WiFi.disconnect(false);
  }
  void join(uint8_t channel) override {
    stopJoining();
    WiFi.disconnect(false);
    failed = false;
    wantedChannel = 0;
    joining = true;
    joinChannel = channel;
    lostReason = 0;
    if (channel == 0) {
      Serial.printf("Home WiFi: joining '%s'\n", homeWifiSsid());
      begin(0, nullptr);
      return;
    }
    // Only an access point on this channel keeps the OSSM in reach. The driver
    // would take the strongest one, on any channel.
    Serial.printf("Home WiFi: looking for '%s' on channel %d\n", homeWifiSsid(), channel);
    WiFi.scanDelete();
    scanning = WiFi.scanNetworks(true, true, false, SCAN_MS, channel, homeWifiSsid()) == WIFI_SCAN_RUNNING;
    if (!scanning) failed = true;
  }
  void probe() override { espNowLinkProbe(millis()); }

  void update() {
    if (wantedChannel != 0) {
      // The driver refuses while it still leaves a network
      uint8_t primary = 0;
      wifi_second_chan_t second;
      if (esp_wifi_get_channel(&primary, &second) == ESP_OK && primary != wantedChannel) setChannel();
    }
    if (scanning) {
      int found = WiFi.scanComplete();
      if (found == WIFI_SCAN_RUNNING) return;
      scanning = false;
      int best = -1;
      for (int i = 0; i < found; i++) {
        if (WiFi.channel(i) == joinChannel && WiFi.SSID(i) == homeWifiSsid() && (best < 0 || WiFi.RSSI(i) > WiFi.RSSI(best))) best = i;
      }
      if (best < 0) {
        Serial.printf("Home WiFi: no access point of '%s' on channel %d\n", homeWifiSsid(), joinChannel);
        failed = true;
      } else {
        memcpy(bssid, WiFi.BSSID(best), sizeof(bssid));
        begin(joinChannel, bssid);
      }
      WiFi.scanDelete();
      return;
    }
    // The first attempt after a disconnect often fails
    if (joining && !failed && lostReason != 0) {
      if (retryAt == 0) retryAt = millis() + RETRY_MS;
      else if ((long)(millis() - retryAt) >= 0) {
        retryAt = 0;
        lostReason = 0;
        begin(joinChannel, joinChannel ? bssid : nullptr);
      }
    }
  }

  void stopJoining() {
    if (scanning) {
      esp_wifi_scan_stop();
      WiFi.scanDelete();
    }
    scanning = joining = false;
    retryAt = 0;
  }
  void done() { joining = false; }

  bool failed = false;

 private:
  void setChannel() { esp_wifi_set_channel(wantedChannel, WIFI_SECOND_CHAN_NONE); }
  void begin(uint8_t channel, const uint8_t *ap) { WiFi.begin(homeWifiSsid(), homeWifiPassword(), channel, ap); }

  uint8_t wantedChannel = 0;
  bool scanning = false;
  bool joining = false;
  uint8_t joinChannel = 0;
  uint8_t bssid[6] = {};
  unsigned long retryAt = 0;
};
static Radio radio;
static ChannelFollow follow(radio);

Follow homeWifiFollow() { return follow.state(); }
int homeWifiChannel() { return WiFi.status() == WL_CONNECTED ? WiFi.channel() : follow.channel(); }
bool homeWifiNoAccessPoint() { return follow.noAccessPoint(); }
void homeWifiSearch() { follow.search(millis()); }
void homeWifiPin(int channel) { follow.pin(channel, millis()); }
void homeWifiPark() { follow.park(); }
void homeWifiRelease() { follow.release(millis()); }
void homeWifiInsist(bool on) {
  insistUntil = on ? (millis() + INSIST_MS) | 1 : 0;
  follow.joinSoon();
}

bool homeWifiInsisted() { return insistUntil != 0; }

// ---- What is stored ----

static void loadNetworks() {
  Preferences prefs;
  prefs.begin("home-wifi", true);
  forwardPending = prefs.getBool("forward", false);
  String ssid = prefs.getString("ssid", "");
  String password = prefs.getString("password", "");
  // Erased by the user: also not the one from the build
  const bool erased = prefs.getBool("erased", false);
  String nextSsid = prefs.getString("nextSsid", "");
  String nextPassword = prefs.getString("nextPass", "");
  const bool hasNext = nextSsid.length() > 0 && prefs.getBytes("nextFor", nextFor, sizeof(nextFor)) == sizeof(nextFor);
  prefs.end();
  if (ssid.length() > 0) stored.set(ssid.c_str(), password.c_str());
  else if (erased) stored = Network();
  else stored.set(HOME_WIFI_SSID, HOME_WIFI_PASSWORD);
  if (hasNext) next_.set(nextSsid.c_str(), nextPassword.c_str());
}

static void store(const Network &network, bool forward) {
  Preferences prefs;
  prefs.begin("home-wifi", false);
  prefs.putBool("forward", forward);
  // The name last: a power cut in between leaves the old name with the new
  // password at worst, and the next network, which is still there, is tried again
  prefs.putString("password", network.password);
  prefs.putString("ssid", network.ssid);
  prefs.remove("erased");
  prefs.end();
}

static void clearNext() {
  next_ = Network();
  useNext = false;
  Preferences prefs;
  prefs.begin("home-wifi", false);
  prefs.remove("nextSsid");  // without the name the rest does not count
  prefs.remove("nextPass");
  prefs.remove("nextFor");
  prefs.end();
}

static void saveChoice() {
  Preferences prefs;
  prefs.begin("m5-ctnr", false);
  prefs.putBool("HomeWifi", wanted);
  prefs.end();
}

void homeWifiBegin(bool useHomeWifi) {
  wanted = useHomeWifi;
  loadNetworks();
  // Reconnecting here: the driver's own does not follow the OSSM's channel
  WiFi.setAutoReconnect(false);
  WiFi.onEvent(
      [](WiFiEvent_t, WiFiEventInfo_t info) {
        const int reason = info.wifi_sta_disconnected.reason;
        if (reason != WIFI_REASON_ASSOC_LEAVE) lostReason = reason ? reason : WIFI_REASON_UNSPECIFIED;
      },
      ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  Preferences prefs;
  prefs.begin("home-wifi", true);
  const uint8_t last = prefs.getUChar("channel", 0);
  prefs.end();
  follow.begin(last, millis());
}

void homeWifiSetCredentials(const char *ssid, const char *password) {
  stored.set(ssid, password);
  store(stored, true);
  forwardPending = true;
  if (next_.ssid[0]) clearNext();
  follow.search(millis());
}

bool homeWifiForwardPending() { return forwardPending; }
void homeWifiForwarded() {
  if (!forwardPending) return;
  Preferences prefs;
  prefs.begin("home-wifi", false);
  prefs.putBool("forward", false);
  prefs.end();
  forwardPending = false;
}

void homeWifiSetEnabled(bool useHomeWifi) {
  wanted = useHomeWifi;
  saveChoice();
  insistUntil = 0;
  follow.joinSoon();
}
bool homeWifiEnabled() { return wanted; }

void homeWifiSaveNext(const char *ssid, const char *password, const uint8_t mac[6]) {
  next_.set(ssid, password);
  memcpy(nextFor, mac, sizeof(nextFor));
  useNext = false;
  Preferences prefs;
  prefs.begin("home-wifi", false);
  prefs.remove("nextSsid");
  prefs.putString("nextPass", password);
  prefs.putBytes("nextFor", mac, sizeof(nextFor));
  prefs.putString("nextSsid", ssid);
  prefs.end();
}

bool homeWifiHasNext() { return next_.ssid[0] != '\0'; }
const char *homeWifiNextSsid() { return next_.ssid; }

void homeWifiUseNext() {
  if (!homeWifiHasNext()) return;
  useNext = true;
  wanted = true;
  follow.search(millis());
}

void homeWifiCommitNext() {
  if (!homeWifiHasNext()) return;
  Serial.printf("Home WiFi: '%s' works, stored\n", next_.ssid);
  stored = next_;
  store(stored, false);
  forwardPending = false;
  wanted = true;
  saveChoice();
  clearNext();
  follow.joinSoon();
}

void homeWifiDropNext() {
  if (!homeWifiHasNext()) return;
  const bool used = useNext;
  clearNext();
  Preferences prefs;
  prefs.begin("m5-ctnr", true);
  wanted = prefs.getBool("HomeWifi", false);
  prefs.end();
  if (used) follow.search(millis());
}

void homeWifiForget() {
  clearNext();
  stored = Network();
  forwardPending = false;
  wanted = false;
  saveChoice();
  Preferences prefs;
  prefs.begin("home-wifi", false);
  prefs.remove("ssid");
  prefs.remove("password");
  prefs.putBool("forward", false);
  prefs.putBool("erased", true);
  prefs.end();
}

// ---- Testing a network ----

static WifiTest test = WifiTest::None;
static unsigned long testStarted = 0, testRetryAt = 0;
static int refused = 0, missing = 0;

static bool wrongPassword(int reason) {
  switch (reason) {
    case WIFI_REASON_AUTH_EXPIRE:
    case WIFI_REASON_MIC_FAILURE:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_HANDSHAKE_TIMEOUT: return true;
    default: return false;
  }
}

void homeWifiTest(const char *ssid, const char *password) {
  follow.park();
  radio.stopJoining();
  setInUse(false);
  testing.set(ssid, password);
  test = WifiTest::Running;
  testStarted = millis();
  testRetryAt = 0;
  refused = missing = 0;
  WiFi.disconnect(false);
  lostReason = 0;
  WiFi.begin(testing.ssid, testing.password);
}

WifiTest homeWifiTested() { return test; }

void homeWifiTestEnd() {
  if (test == WifiTest::None) return;
  test = WifiTest::None;
  testing = Network();
  WiFi.disconnect(false);
  follow.release(millis());
}

static void updateTest() {
  if (test != WifiTest::Running) return;
  if (joined(testing)) {
    test = WifiTest::Works;
    return;
  }
  const int reason = lostReason;
  if (reason != 0 && testRetryAt == 0) {
    Serial.printf("WiFi test: reason %d\n", reason);
    if (wrongPassword(reason)) refused++;
    if (reason == WIFI_REASON_NO_AP_FOUND) missing++;
    // Once can be bad luck
    if (refused >= 3) test = WifiTest::WrongPassword;
    else if (missing >= 3) test = WifiTest::NotFound;
    testRetryAt = (millis() + RETRY_MS) | 1;
  }
  if (test == WifiTest::Running && testRetryAt != 0 && (long)(millis() - testRetryAt) >= 0) {
    testRetryAt = 0;
    lostReason = 0;
    WiFi.begin(testing.ssid, testing.password);
  }
  if (test == WifiTest::Running && millis() - testStarted > TEST_TIMEOUT_MS) {
    test = refused > 0 ? WifiTest::WrongPassword : missing > 0 ? WifiTest::NotFound : WifiTest::Failed;
  }
}

// ---- Status ----

HomeWifiAvailability homeWifiAvailability() {
  if (!homeWifiConfigured()) return HomeWifiAvailability::NotConfigured;
  if (!wanted || inUse) return HomeWifiAvailability::Available;
  if (test != WifiTest::None) return HomeWifiAvailability::Checking;
  if (follow.joinFailing() || follow.noAccessPoint()) return HomeWifiAvailability::Unavailable;
  return HomeWifiAvailability::Checking;
}

bool homeWifiInUse() { return inUse && WiFi.status() == WL_CONNECTED; }

bool homeWifiJoining() { return follow.state() == Follow::Joining; }

int homeWifiBars() {
  static unsigned long readAt = 0;
  static int bars = 0;
  if (!homeWifiInUse()) return bars = 0;
  if (bars != 0 && millis() - readAt < 2000) return bars;
  readAt = millis();
  int rssi = WiFi.RSSI();
  // A bar more needs 3 dB extra, so it does not flicker between two
  static const int FROM[] = {-78, -68, -58};
  int now = 1;
  for (int i = 0; i < 3; i++) if (rssi >= FROM[i] + (bars != 0 && bars < i + 2 ? 3 : 0)) now = i + 2;
  return bars = now;
}

// ---- A network that was being set up when the power went ----

static void settleNext(const EspNowDevice &device) {
  static unsigned long otherSince = 0;
  if (!homeWifiHasNext() || !device.known || memcmp(device.status.deviceId, nextFor, 6) != 0) {
    otherSince = 0;
    return;
  }
  const bool fields = device.status.features & DEVICE_FEATURE_WIFI;
  const bool online = device.status.flags & DEVICE_FLAG_HOME_WIFI;
  if (fields && online && device.status.network == deviceLinkNetworkTag(next_.ssid)) {
    homeWifiCommitNext();
    return;
  }
  // It is not there, for longer than it tries
  if (otherSince == 0) otherSince = momentNow();
  if (millis() - otherSince > NEXT_REFUSED_MS) {
    otherSince = 0;
    homeWifiDropNext();
  }
}

static bool flowBusy = false;
void homeWifiFlowBusy(bool busy) { flowBusy = busy; }

void homeWifiUpdate(const HomeWifiNeeds &needs) {
  const uint32_t now = millis();
  updateTest();
  radio.update();

  const EspNowDevice device = espNowLinkDevice(now);
  if (!flowBusy) settleNext(device);

  if (insistUntil != 0 && (long)(now - insistUntil) >= 0) insistUntil = 0;
  FollowInput in;
  in.anyway = needs.stroke || insistUntil != 0;
  in.wanted = homeWifiConfigured() && (wanted || insistUntil != 0);
  in.joined = in.wanted && joined(current());
  in.joinedChannel = in.joined ? WiFi.channel() : 0;
  in.joinFailed = radio.failed;
  in.messages = espNowLinkMessages();
  in.link = device.link;
  in.known = device.known;
  if (device.known) {
    in.wifiFields = device.status.features & DEVICE_FEATURE_WIFI;
    in.channel = device.status.channel;
    in.sameNetwork = (device.status.flags & DEVICE_FLAG_HOME_WIFI) && device.status.network == deviceLinkNetworkTag(homeWifiSsid());
  }
  in.stay = needs.stay;
  in.moving = needs.moving;
  follow.update(in, now);

  const bool home = follow.state() == Follow::Home && in.joined;
  if (home && !inUse) {
    radio.done();
    Serial.printf("Home WiFi: in use, ESP-NOW on channel %d\n", WiFi.channel());
  }
  setInUse(home);

  // Where the OSSM was, for the next start: it is found there first
  static uint8_t savedChannel = 0;
  if (follow.heard() && (follow.state() == Follow::Settled || follow.state() == Follow::Home) && follow.channel() != savedChannel) {
    savedChannel = follow.channel();
    Preferences prefs;
    prefs.begin("home-wifi", false);
    if (prefs.getUChar("channel", 0) != savedChannel) prefs.putUChar("channel", savedChannel);
    prefs.end();
  }
}
