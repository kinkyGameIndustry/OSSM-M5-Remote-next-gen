#include "ossm_link.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <Preferences.h>

#include "home_wifi.h"
#include "ossm_link_codec.h"

// See ossm-rs/ossm docs/websocket-telemetry.md
static const char *SERVICE_UUID = OSSM_SERVICE_UUID;
static const char *PATTERN_LIST_UUID = OSSM_PATTERN_LIST_UUID;
static const char *WIFI_CONFIG_UUID = OSSM_WIFI_CONFIG_UUID;
static const char *WIFI_STATUS_UUID = OSSM_WIFI_STATUS_UUID;
static const char *CONTROL_CODE_UUID = OSSM_CONTROL_CODE_UUID;
static const char *ACCESS_KEY_UUID = OSSM_ACCESS_KEY_UUID;

static const unsigned long SEARCH_TIMEOUT_MS = 60000;
// How long to wait for the OSSM to report its IP address: it looks for the
// network for up to 10 s and tries to join it for up to 15 s
static const unsigned long CONNECT_WAIT_MS = 40000;

static const size_t MAX_PATTERNS_TEXT = 512;

static TaskHandle_t task = nullptr;
static volatile bool requested = false;
static volatile OssmLinkMode requestMode = OssmLinkMode::Keep;
static volatile bool succeeded = true;
static volatile uint32_t generation = 0;

// Results, shared with the UI task
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static char status[48] = "";
static char statusCopy[48] = "";
// "http://<ip>/#key=<43 characters>&code=<6 digits>"
static char viewerUrl[OSSM_LINK_URL_SIZE] = "";
static char patterns[MAX_PATTERNS_TEXT] = "";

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

bool ossmLinkSucceeded() { return succeeded && !requested; }
uint32_t ossmLinkGeneration() { return generation; }
bool ossmLinkViewerUrl(char *out, size_t size) { return getShared(viewerUrl, out, size); }
bool ossmLinkPatterns(char *out, size_t size) { return getShared(patterns, out, size); }

static bool isHome(const std::string &value) { return ossmStatusIsHome(value); }

// "direct", "home:connecting", "home:unavailable" or "home:<ip>" from the OSSM
static void showOssmStatus(const std::string &value) {
  char text[48];
  ossmStatusText(value, text, sizeof(text));
  setStatus(text);
}

// The viewer address from what is known; none while the OSSM is not on the home WiFi
static void updateViewerUrl() {
  char url[OSSM_LINK_URL_SIZE] = "";
  if (savedHome && !savedKey.empty()) ossmViewerUrl(savedAddress, savedKey, savedCode, url, sizeof(url));
  setShared(viewerUrl, sizeof(viewerUrl), url);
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
  prefs.end();
  setShared(patterns, sizeof(patterns), text);
}

void ossmLinkBegin() {
  Preferences prefs;
  prefs.begin("ossm-link", true);
  String cached = prefs.getString("patterns", "");
  savedKey = prefs.getString("key", "").c_str();
  savedCode = prefs.getString("code", "").c_str();
  savedAddress = prefs.getString("address", "").c_str();
  savedHome = prefs.getBool("home", false);
  prefs.end();
  setShared(patterns, sizeof(patterns), cached.c_str());
  updateViewerUrl();
}

static bool findOssm(NimBLEAddress &address) {
  NimBLEScan *scan = NimBLEDevice::getScan();
  scan->setActiveScan(true);
  unsigned long start = millis();
  while (millis() - start < SEARCH_TIMEOUT_MS && !requested) {
    NimBLEScanResults results = scan->start(3, false);
    for (int i = 0; i < results.getCount(); i++) {
      NimBLEAdvertisedDevice device = results.getDevice(i);
      if (device.isAdvertisingService(NimBLEUUID(SERVICE_UUID))) {
        address = device.getAddress();
        scan->clearResults();
        return true;
      }
    }
    scan->clearResults();
  }
  return false;
}

static void syncOnce(OssmLinkMode mode) {
  succeeded = false;
  bool home = mode == OssmLinkMode::Home;
  if (home && homeWifiAvailability() != HomeWifiAvailability::Available) {
    setStatus("Home WiFi not available");
    return;
  }

  if (mode != OssmLinkMode::Keep) setStatus("Searching OSSM...");
  NimBLEAddress address;
  if (!findOssm(address)) {
    if (requested) return;
    if (savedHome && !savedAddress.empty()) {
      // Most likely on the home WiFi, where it turns Bluetooth off
      char text[48];
      snprintf(text, sizeof(text), "OSSM (saved):\n%s", savedAddress.c_str());
      setStatus(text);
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
  NimBLERemoteCharacteristic *listChar = service ? service->getCharacteristic(PATTERN_LIST_UUID) : nullptr;

  if (!config || !statusChar) {
    // Another firmware: use the remote's own pattern list
    storePatterns("");
    if (mode != OssmLinkMode::Keep) setStatus("OSSM firmware has no WiFi");
    client->disconnect();
    NimBLEDevice::deleteClient(client);
    return;
  }

  // Every pattern of this firmware, selected by its index
  if (listChar) {
    char names[MAX_PATTERNS_TEXT];
    ossmParsePatterns(listChar->readValue(), names, sizeof(names));
    if (names[0] != '\0') storePatterns(names);
  }

  // Encrypt the link before the password is sent and the control code is read
  bool paired = client->secureConnection();

  // The key the viewer needs and the code that unlocks control. Only readable
  // over the encrypted link; read before the WiFi changes, as the OSSM turns
  // Bluetooth off once it is on the home WiFi.
  if (paired && keyChar) {
    std::string key = keyChar->readValue();
    if (!key.empty() && key != savedKey) saveString("key", savedKey = key);
  }
  if (paired && codeChar) {
    std::string code = codeChar->readValue();
    if (code != savedCode) saveString("code", savedCode = code);
  }

  std::string current = statusChar->readValue();
  if (mode != OssmLinkMode::Keep && isHome(current) != home) {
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
    current = statusChar->readValue();
  }

  // Wait for the OSSM to join the WiFi, to show its address
  unsigned long start = millis();
  while (current == "home:connecting" && millis() - start < CONNECT_WAIT_MS && !requested &&
         client->isConnected()) {
    delay(1000);
    current = statusChar->readValue();
  }
  showOssmStatus(current);
  succeeded = mode == OssmLinkMode::Keep || isHome(current) == home;

  // Where the viewer is (unless the status could not be read)
  if (!current.empty()) {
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
    if (!homeNow || !address.empty()) {
      if (address != savedAddress) saveString("address", savedAddress = address);
    }
  }
  updateViewerUrl();

  client->disconnect();
  NimBLEDevice::deleteClient(client);
}

static void linkTask(void *) {
  NimBLEDevice::init("OSSM-M5-Remote");
  // LE Secure Connections without bonding; the remote has no way to show or enter a code
  NimBLEDevice::setSecurityAuth(false, false, true);
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
  // Room for the WiFi settings in one write
  NimBLEDevice::setMTU(185);

  for (;;) {
    if (!requested) {
      ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
      continue;
    }
    requested = false;
    syncOnce(requestMode);
  }
}

void ossmLinkSync(OssmLinkMode mode) {
  requestMode = mode;
  requested = true;
  if (task == nullptr) {
    xTaskCreatePinnedToCore(linkTask, "ossmLink", 6144, nullptr, 1, &task, 0);
  } else {
    xTaskNotifyGive(task);
  }
}
