#include "ossm_link.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <atomic>
#include <WiFi.h>
#include <sodium.h>

#include "espnow_link.h"
#include "home_wifi.h"
#include "improv_ble.h"
#include "ossm_link_codec.h"

// See ossm-rs/ossm docs/websocket-telemetry.md
static const char *SERVICE_UUID = OSSM_SERVICE_UUID;
static const char *PATTERN_LIST_UUID = OSSM_PATTERN_LIST_UUID;
static const char *WIFI_CONFIG_UUID = OSSM_WIFI_CONFIG_UUID;
static const char *WIFI_STATUS_UUID = OSSM_WIFI_STATUS_UUID;
static const char *CONTROL_CODE_UUID = OSSM_CONTROL_CODE_UUID;
static const char *ACCESS_KEY_UUID = OSSM_ACCESS_KEY_UUID;

static const unsigned long SEARCH_TIMEOUT_MS = 60000;
// When the OSSM already answers over ESP-NOW on the home WiFi's channel: it is
// most likely on that WiFi, with its Bluetooth off
static const unsigned long SEARCH_TIMEOUT_HEARD_MS = 15000;
// How long to wait for the OSSM to report its IP address: it looks for the
// network for up to 10 s and tries to join it for up to 15 s
static const unsigned long CONNECT_WAIT_MS = 40000;

// New settings are a trial of up to 40 s on the OSSM, then it reports for 3 s
static const unsigned long OSSM_TRIAL_MS = 50000;

static const size_t MAX_PATTERNS_TEXT = 512;

static TaskHandle_t task = nullptr;
// Take the request and its mode together. A request during a scan interrupts it.
enum class Work { None, Keep, Home, Direct, Improv, Send, Stop };
static std::atomic<Work> nextWork{Work::None};
static bool requested() { return nextWork != Work::None; }
static volatile bool succeeded = true;
static volatile bool syncing = false;  // the link task uses what is saved
static volatile uint32_t generation = 0;

// What to send; written by the UI task before it asks, under `lock`
struct Sending {
  uint8_t mac[6];
  char ssid[33];
  char password[65];
  uint32_t searchMs;
};
static Sending sending;
static std::atomic<OssmSend> sent{OssmSend::None};
static std::atomic<bool> readAgain{false};

// Results, shared with the UI task
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static char status[48] = "";
static char statusCopy[48] = "";
static char patterns[MAX_PATTERNS_TEXT] = "";
static char accessHost[16] = "";
static char accessKey[44] = "";
static char accessCode[7] = "";

// What earlier syncs learned, kept across restarts: once on the home WiFi the
// OSSM turns Bluetooth off, so the remote cannot ask it again.
// Only used by the link task (and ossmLinkBegin before it starts).
static std::string savedKey;
static std::string savedCode;
static std::string savedAddress;  // IP address on the home WiFi; empty: unknown
static bool savedHome = false;    // whether the OSSM was last seen on the home WiFi

static void setShared(char *dst, size_t size, const char *value) {
  portENTER_CRITICAL(&lock);
  strlcpy(dst, value, size);
  portEXIT_CRITICAL(&lock);
  generation = generation + 1;
}

static bool getShared(const char *src, char *out, size_t size) {
  portENTER_CRITICAL(&lock);
  strlcpy(out, src, size);
  portEXIT_CRITICAL(&lock);
  return out[0] != '\0';
}

static void setStatus(const char *text) {
  setShared(status, sizeof(status), text);
  Serial.printf("OSSM link: %s\n", text);
}

const char *ossmLinkStatus() {
  getShared(status, statusCopy, sizeof(statusCopy));
  return statusCopy;
}

bool ossmLinkSucceeded() { return succeeded && !requested(); }
bool ossmLinkFailed() { return !succeeded && !requested() && !syncing; }
uint32_t ossmLinkGeneration() { return generation; }
bool ossmLinkPatterns(char *out, size_t size) { return getShared(patterns, out, size); }

static bool isHome(const std::string &value) { return ossmStatusIsHome(value); }

// "direct", "home:connecting", "home:unavailable" or "home:<ip>" from the OSSM
static void showOssmStatus(const std::string &value) {
  char text[48];
  ossmStatusText(value, text, sizeof(text));
  setStatus(text);
}

static void updateAccess() {
  portENTER_CRITICAL(&lock);
  strlcpy(accessHost, savedAddress.c_str(), sizeof(accessHost));
  strlcpy(accessKey, savedKey.c_str(), sizeof(accessKey));
  strlcpy(accessCode, savedCode.c_str(), sizeof(accessCode));
  portEXIT_CRITICAL(&lock);
  generation = generation + 1;
}

bool ossmLinkAccess(char *host, size_t hostSize, char *key, size_t keySize, char *code, size_t codeSize) {
  portENTER_CRITICAL(&lock);
  strlcpy(host, accessHost, hostSize);
  strlcpy(key, accessKey, keySize);
  strlcpy(code, accessCode, codeSize);
  portEXIT_CRITICAL(&lock);
  return key[0] != '\0' && code[0] != '\0';
}

static void saveString(const char *name, const std::string &value) {
  Preferences prefs;
  prefs.begin("ossm-link", false);
  prefs.putString(name, value.c_str());
  prefs.end();
}

static void storePatterns(const char *text) {
  Preferences prefs;
  prefs.begin("ossm-link", false);
  prefs.putString("patterns", text);
  prefs.putString("patternsFor", APP_VERSION);
  prefs.end();
  setShared(patterns, sizeof(patterns), text);
}

bool ossmLinkSetAccess(const char *host, const char *key, const char *code) {
  if (requested() || syncing) return false;
  readAgain = false;
  savedKey = key;
  savedCode = code;
  if (host[0]) savedAddress = host;
  // Only an OSSM on the home WiFi has a viewer
  savedHome = true;
  Preferences prefs;
  prefs.begin("ossm-link", false);
  prefs.putString("key", key);
  prefs.putString("code", code);
  prefs.putString("address", savedAddress.c_str());
  prefs.putBool("home", true);
  prefs.end();
  updateAccess();
  return true;
}

void ossmLinkBegin() {
  Preferences prefs;
  prefs.begin("ossm-link", true);
  // Patterns are selected by index, so a list from before an OSSM update picks
  // the wrong ones (2.4 dropped Torque, which moved None). On the home WiFi the
  // OSSM's Bluetooth is off and the list cannot be read again: a list saved by
  // another remote version gives way to the one built in (T_PATTERN_OPTIONS).
  String cached = prefs.getString("patternsFor", "") == APP_VERSION ? prefs.getString("patterns", "") : "";
  savedKey = prefs.getString("key", "").c_str();
  savedCode = prefs.getString("code", "").c_str();
  savedAddress = prefs.getString("address", "").c_str();
  savedHome = prefs.getBool("home", false);
  prefs.end();
  setShared(patterns, sizeof(patterns), cached.c_str());
  updateAccess();
}

static bool heardOnHomeWifi() { return homeWifiInUse() && espNowLinkConnected(millis()); }

// `mac`: only that one
static bool findOssm(NimBLEAddress &address, const uint8_t *mac, unsigned long timeout) {
  NimBLEScan *scan = NimBLEDevice::getScan();
  scan->setActiveScan(true);
  unsigned long start = millis();
  while (millis() - start < timeout && !requested()) {
    NimBLEScanResults results = scan->start(2, false);
    if (requested()) { scan->clearResults(); return false; }
    for (int i = 0; i < results.getCount(); i++) {
      NimBLEAdvertisedDevice device = results.getDevice(i);
      if (device.isAdvertisingService(NimBLEUUID(SERVICE_UUID))) {
        address = device.getAddress();
        uint8_t written[6];  // NimBLE has the last byte first
        for (int b = 0; b < 6; b++) written[b] = address.getNative()[5 - b];
        if (mac && !deviceLinkBluetoothMatches(mac, written)) continue;
        scan->clearResults();
        return true;
      }
    }
    scan->clearResults();
  }
  return false;
}

// Where the OSSM is and whether it is on the home WiFi, for the next start
static void saveStatus(const std::string &current) {
  if (current.empty()) return;
  bool homeNow = isHome(current);
  if (homeNow != savedHome) {
    savedHome = homeNow;
    Preferences prefs;
    prefs.begin("ossm-link", false);
    prefs.putBool("home", savedHome);
    prefs.end();
  }
  std::string address = ossmStatusAddress(current);
  // Keep the last address while the OSSM is still joining
  if ((!homeNow || !address.empty()) && address != savedAddress) saveString("address", savedAddress = address);
}

static OssmSend sendTo(NimBLEClient *client, const Sending &what) {
  sent = OssmSend::Connecting;
  NimBLERemoteService *service = client->getService(SERVICE_UUID);
  NimBLERemoteCharacteristic *config = service ? service->getCharacteristic(WIFI_CONFIG_UUID) : nullptr;
  NimBLERemoteCharacteristic *statusChar = service ? service->getCharacteristic(WIFI_STATUS_UUID) : nullptr;
  NimBLERemoteCharacteristic *codeChar = service ? service->getCharacteristic(CONTROL_CODE_UUID) : nullptr;
  NimBLERemoteCharacteristic *keyChar = service ? service->getCharacteristic(ACCESS_KEY_UUID) : nullptr;
  if (!config || !statusChar || !keyChar || !client->secureConnection()) return OssmSend::NoConnection;
  std::string key = keyChar->readValue().c_str();
  if (key.empty()) return OssmSend::NoConnection;
  if (!savedKey.empty() && key != savedKey && !readAgain) return OssmSend::OtherKey;
  readAgain = false;
  if (key != savedKey) saveString("key", savedKey = key);
  if (codeChar) {
    std::string code = codeChar->readValue();
    if (!code.empty() && code != savedCode) saveString("code", savedCode = code);
  }
  updateAccess();
  if (requested()) return OssmSend::NoConnection;

  uint8_t payload[OSSM_WIFI_PAYLOAD_MAX];
  size_t len = ossmWifiPayload(true, what.ssid, what.password, payload, sizeof(payload));
  bool written = len != 0 && config->writeValue(payload, len, true);
  memset(payload, 0, sizeof(payload));
  if (!written) return client->isConnected() ? OssmSend::Refused : OssmSend::Lost;
  sent = OssmSend::Joining;
  // The first status can still be the one from before
  delay(500);
  bool started = false;
  for (unsigned long start = millis(); millis() - start < OSSM_TRIAL_MS && !requested();) {
    if (!client->isConnected()) return OssmSend::Lost;
    std::string current = statusChar->readValue();
    if (current == "home:connecting") started = true;
    if (current == "home:unavailable") return OssmSend::Unavailable;
    if (!ossmStatusAddress(current).empty()) {
      // It is on this network already, or it is now
      saveStatus(current);
      updateAccess();
      return OssmSend::Online;
    }
    // Back to before: the report was missed
    if (started && current == "direct") return OssmSend::Unavailable;
    delay(500);
  }
  return OssmSend::Lost;
}

static void sendOnce() {
  Sending what;
  portENTER_CRITICAL(&lock);
  what = sending;
  sending = {};
  portEXIT_CRITICAL(&lock);
  sent = OssmSend::Searching;
  NimBLEAddress address;
  OssmSend result = OssmSend::NotFound;
  if (findOssm(address, what.mac, what.searchMs)) {
    NimBLEClient *client = NimBLEDevice::createClient();
    client->setConnectTimeout(10);
    result = client->connect(address) ? sendTo(client, what) : OssmSend::NoConnection;
    if (client->isConnected()) client->disconnect();
    NimBLEDevice::deleteClient(client);
  }
  memset(&what, 0, sizeof(what));
  if (nextWork != Work::Send) sent = result;
  Serial.printf("OSSM link: sending ended with %d\n", (int)result);
}

static void syncOnce(OssmLinkMode mode) {
  succeeded = false;
  bool home = mode == OssmLinkMode::Home;
  if (home && !homeWifiInUse()) {
    setStatus("Home WiFi not available");
    return;
  }

  if (mode != OssmLinkMode::Keep) setStatus("Searching OSSM...");
  NimBLEAddress address;
  // The one it is paired with, if its address tells that
  uint8_t mac[6];
  const bool only = espNowLinkIdentity(mac) && espNowLinkDevice(millis()).link;
  if (!findOssm(address, only ? mac : nullptr, heardOnHomeWifi() ? SEARCH_TIMEOUT_HEARD_MS : SEARCH_TIMEOUT_MS)) {
    if (requested()) return;
    if (home && homeWifiForwardPending() && !heardOnHomeWifi()) {
      setStatus("Restart OSSM, then Save");
    } else if (savedHome && !savedAddress.empty()) {
      // Most likely on the home WiFi, where it turns Bluetooth off
      char text[48];
      snprintf(text, sizeof(text), "OSSM (saved):\n%s", savedAddress.c_str());
      setStatus(text);
      if (home && heardOnHomeWifi()) succeeded = true;
    } else if (home && heardOnHomeWifi()) {
      setStatus("OSSM connected");
      succeeded = true;
    } else if (mode != OssmLinkMode::Keep) {
      setStatus("OSSM not found");
    }
    return;
  }

  NimBLEClient *client = NimBLEDevice::createClient();
  client->setConnectTimeout(10);
  if (!client->connect(address)) {
    if (mode != OssmLinkMode::Keep) setStatus("OSSM: could not connect");
    NimBLEDevice::deleteClient(client);
    return;
  }

  NimBLERemoteService *service = client->getService(SERVICE_UUID);
  NimBLERemoteCharacteristic *config = service ? service->getCharacteristic(WIFI_CONFIG_UUID) : nullptr;
  NimBLERemoteCharacteristic *statusChar = service ? service->getCharacteristic(WIFI_STATUS_UUID) : nullptr;
  NimBLERemoteCharacteristic *codeChar = service ? service->getCharacteristic(CONTROL_CODE_UUID) : nullptr;
  NimBLERemoteCharacteristic *keyChar = service ? service->getCharacteristic(ACCESS_KEY_UUID) : nullptr;
  NimBLERemoteCharacteristic *namesChar = service ? service->getCharacteristic(OSSM_PATTERN_NAMES_UUID) : nullptr;
  NimBLERemoteCharacteristic *listChar = service ? service->getCharacteristic(PATTERN_LIST_UUID) : nullptr;

  if (!config || !statusChar) {
    // Another firmware: use the remote's own pattern list
    storePatterns("");
    if (mode != OssmLinkMode::Keep) setStatus("OSSM firmware has no WiFi");
    client->disconnect();
    NimBLEDevice::deleteClient(client);
    return;
  }

  // The machine may switch Bluetooth off as soon as it joins WiFi.
  // Read its credentials first. A different nearby OSSM must not receive
  // a replacement network password intended for an already paired machine.
  bool paired = client->secureConnection();
  std::string key;
  if (paired && keyChar) key = keyChar->readValue().c_str();
  if (!savedKey.empty() && key != savedKey && (home || !key.empty()) && !(readAgain && !key.empty())) {
    setStatus(key.empty() ? "OSSM: pairing failed" : "Different OSSM: pair first");
    client->disconnect();
    NimBLEDevice::deleteClient(client);
    return;
  }
  if (!key.empty()) {
    if (key != savedKey) saveString("key", savedKey = key);
    readAgain = false;
  }
  if (paired && codeChar) {
    std::string code = codeChar->readValue();
    if (!code.empty() && code != savedCode) saveString("code", savedCode = code);
  }
  updateAccess();

  // Every pattern of this firmware, selected by its index
  if (namesChar || listChar) {
    char names[MAX_PATTERNS_TEXT] = "";
    if (!(namesChar && ossmParsePatternNames(namesChar->readValue(), names, sizeof(names))) && listChar) {
      ossmParsePatterns(listChar->readValue(), names, sizeof(names));
    }
    if (names[0] != '\0') storePatterns(names);
  }

  std::string current = statusChar->readValue();
  if (requested() || (home && !homeWifiInUse())) {
    client->disconnect();
    NimBLEDevice::deleteClient(client);
    return;
  }
  // An older installation may already have the new SSID stored locally.
  IPAddress previous;
  bool differentNetwork = home && previous.fromString(ossmStatusAddress(current).c_str()) &&
      (((uint32_t)previous ^ (uint32_t)WiFi.localIP()) & (uint32_t)WiFi.subnetMask());
  if (mode != OssmLinkMode::Keep && ossmNeedsWifiWrite(current, home, differentNetwork || homeWifiForwardPending())) {
    if (!paired) {
      setStatus("OSSM: pairing failed");
      client->disconnect();
      NimBLEDevice::deleteClient(client);
      return;
    }
    uint8_t payload[OSSM_WIFI_PAYLOAD_MAX];
    size_t len = ossmWifiPayload(home, homeWifiSsid(), homeWifiPassword(), payload, sizeof(payload));
    if (len == 0) {
      setStatus("WiFi name or password too long");
      client->disconnect();
      NimBLEDevice::deleteClient(client);
      return;
    }
    if (!config->writeValue(payload, len, true)) {
      // Only accepted shortly after the OSSM was switched on, while it stands still
      setStatus("Restart OSSM, then Save");
      client->disconnect();
      NimBLEDevice::deleteClient(client);
      return;
    }
    if (home) {
      // The first status can still describe the previous network.
      if (!savedAddress.empty()) saveString("address", savedAddress = "");
      delay(500);
    }
    current = statusChar->readValue();
  }

  // Wait for the OSSM to join the WiFi, to show its address
  unsigned long start = millis();
  while (current == "home:connecting" && millis() - start < CONNECT_WAIT_MS && !requested() &&
         client->isConnected()) {
    delay(1000);
    current = statusChar->readValue();
  }
  showOssmStatus(current);
  succeeded = mode == OssmLinkMode::Keep || (home ? !ossmStatusAddress(current).empty() : current == "direct");
  if (home && !succeeded && current.empty()) setStatus("Waiting for OSSM on WiFi");

  // Where the viewer is (unless the status could not be read)
  saveStatus(current);
  updateAccess();

  client->disconnect();
  NimBLEDevice::deleteClient(client);
}

// Bluetooth is only on during a sync, see homeWifiSetBluetooth
static void startBluetooth() {
  homeWifiSetBluetooth(true);
  NimBLEDevice::init("OSSM-M5-Remote");
  // LE Secure Connections without bonding; the remote has no way to show or enter a code
  NimBLEDevice::setSecurityAuth(false, false, true);
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
  // Room for the WiFi settings in one write, and for the OSSM's list of nine
  // characteristics (191 bytes): its Bluetooth library cuts an answer that is
  // too long off halfway an entry, and then none of them is found
  NimBLEDevice::setMTU(255);
}

static void stopBluetooth() {
  NimBLEDevice::deinit(true);
  if (!NimBLEDevice::getInitialized()) homeWifiSetBluetooth(false);
}

static std::atomic<bool> forget{false};
static void forgetSaved() {
  savedKey = savedCode = savedAddress = "";
  savedHome = false;
  Preferences prefs;
  prefs.begin("ossm-link", false);
  for (const char *name : {"key", "code", "address", "home"}) prefs.remove(name);
  prefs.end();
  updateAccess();
}

static void linkTask(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    syncing = true;
    Work job = nextWork.exchange(Work::None);
    if (forget.exchange(false)) forgetSaved();
    if (job != Work::None && job != Work::Stop) {
      startBluetooth();
      if (job == Work::Improv) improvServe();
      else if (job == Work::Send) sendOnce();
      else syncOnce(job == Work::Home ? OssmLinkMode::Home : job == Work::Direct ? OssmLinkMode::Direct : OssmLinkMode::Keep);
      stopBluetooth();
      if (job == Work::Improv) improvStopped();
    }
    syncing = false;
  }
}

static void wakeLink(Work job) {
  if (!task && xTaskCreatePinnedToCore(linkTask, "ossmLink", 8192, nullptr, 1, &task, 0) != pdPASS) {
    if (job == Work::Improv) improvFailedToStart();
    setStatus("Bluetooth unavailable");
    return;
  }
  nextWork = job;
  xTaskNotifyGive(task);
}

void ossmLinkStartImprov() {
  improvStart();
  wakeLink(Work::Improv);
}

void ossmLinkSync(OssmLinkMode mode) {
  if (nextWork == Work::Improv || nextWork == Work::Send) return;
  wakeLink(mode == OssmLinkMode::Home ? Work::Home : mode == OssmLinkMode::Direct ? Work::Direct : Work::Keep);
}

void ossmLinkSend(const uint8_t mac[6], const char *ssid, const char *password, uint32_t searchMs) {
  portENTER_CRITICAL(&lock);
  memcpy(sending.mac, mac, sizeof(sending.mac));
  strlcpy(sending.ssid, ssid, sizeof(sending.ssid));
  strlcpy(sending.password, password, sizeof(sending.password));
  sending.searchMs = searchMs;
  portEXIT_CRITICAL(&lock);
  sent = OssmSend::Searching;
  wakeLink(Work::Send);
  if (!task) sent = OssmSend::NoConnection;
}

OssmSend ossmLinkSent() { return sent; }

void ossmLinkSendCancel() {
  if (task && (nextWork == Work::Send || syncing)) wakeLink(Work::Stop);
}

bool ossmLinkBusy() { return requested() || syncing; }

bool ossmLinkKey(uint8_t out[32]) {
  char key[sizeof(accessKey)];
  size_t len = 0;
  return getShared(accessKey, key, sizeof(key)) &&
         sodium_base642bin(out, 32, key, strlen(key), nullptr, &len, nullptr, sodium_base64_VARIANT_URLSAFE_NO_PADDING) == 0 && len == 32;
}

void ossmLinkReadAgain() { readAgain = true; }

bool ossmLinkIncomplete() {
  if (readAgain) return true;
  portENTER_CRITICAL(&lock);
  const bool missing = !accessKey[0] || !accessCode[0] || !patterns[0];
  portEXIT_CRITICAL(&lock);
  return missing;
}

void ossmLinkForget() {
  forget = true;
  wakeLink(Work::Stop);
}
