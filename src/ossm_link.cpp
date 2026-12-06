#include "ossm_link.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <Preferences.h>

#include "home_wifi.h"

// See ossm-rs/ossm docs/websocket-telemetry.md
static const char *SERVICE_UUID = "522b443a-4f53-534d-0001-420badbabe69";
static const char *PATTERN_LIST_UUID = "522b443a-4f53-534d-3000-420badbabe69";
static const char *WIFI_CONFIG_UUID = "522b443a-4f53-534d-4000-420badbabe69";
static const char *WIFI_STATUS_UUID = "522b443a-4f53-534d-4010-420badbabe69";
static const char *CONTROL_CODE_UUID = "522b443a-4f53-534d-4020-420badbabe69";
static const char *ACCESS_KEY_UUID = "522b443a-4f53-534d-4030-420badbabe69";

static const uint8_t PAYLOAD_VERSION = 1;
static const uint8_t MODE_DIRECT = 0;
static const uint8_t MODE_HOME = 1;

static const unsigned long SEARCH_TIMEOUT_MS = 60000;
// How long to wait for the OSSM to report its IP address
static const unsigned long CONNECT_WAIT_MS = 20000;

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

static bool isHome(const std::string &value) { return value.rfind("home:", 0) == 0; }

// "direct", "home:connecting", "home:unavailable" or "home:<ip>" from the OSSM
static void showOssmStatus(const std::string &value) {
  char text[48];
  if (value == "direct") {
    snprintf(text, sizeof(text), "OSSM: direct");
  } else if (value == "home:connecting") {
    snprintf(text, sizeof(text), "OSSM: joining WiFi");
  } else if (value == "home:unavailable") {
    snprintf(text, sizeof(text), "OSSM: no WiFi, direct");
  } else if (isHome(value)) {
    // The address on its own line, so it does not wrap in the middle
    snprintf(text, sizeof(text), "OSSM:\n%s", value.c_str() + 5);
  } else {
    snprintf(text, sizeof(text), "OSSM: %s", value.c_str());
  }
  setStatus(text);
}

// The names from the OSSM's pattern list JSON: [{"name":"Simple Stroke","idx":0},...]
static void parsePatterns(const std::string &json, char *out, size_t size) {
  out[0] = '\0';
  size_t len = 0;
  const std::string key = "\"name\":\"";
  for (size_t pos = json.find(key); pos != std::string::npos; pos = json.find(key, pos)) {
    pos += key.size();
    size_t end = json.find('"', pos);
    if (end == std::string::npos) break;
    std::string name = json.substr(pos, end - pos);
    if (len + name.size() + 2 > size) break;
    if (len > 0) out[len++] = '\n';
    memcpy(out + len, name.c_str(), name.size());
    len += name.size();
    out[len] = '\0';
    pos = end;
  }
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
  prefs.end();
  setShared(patterns, sizeof(patterns), cached.c_str());
}

static size_t buildPayload(bool home, uint8_t *out) {
  size_t len = 0;
  out[len++] = PAYLOAD_VERSION;
  if (!home) {
    out[len++] = MODE_DIRECT;
    return len;
  }
  out[len++] = MODE_HOME;
  for (const char *value : {homeWifiSsid(), homeWifiPassword()}) {
    size_t n = strlen(value);
    out[len++] = (uint8_t)n;
    memcpy(out + len, value, n);
    len += n;
  }
  return len;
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
    if (!requested && mode != OssmLinkMode::Keep) setStatus("OSSM not found");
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
    parsePatterns(listChar->readValue(), names, sizeof(names));
    if (names[0] != '\0') storePatterns(names);
  }

  // Encrypt the link before the password is sent and the control code is read
  bool paired = client->secureConnection();

  std::string current = statusChar->readValue();
  if (mode != OssmLinkMode::Keep && isHome(current) != home) {
    if (!paired) {
      setStatus("OSSM: pairing failed");
      client->disconnect();
      NimBLEDevice::deleteClient(client);
      return;
    }
    uint8_t payload[4 + 32 + 64];
    size_t len = buildPayload(home, payload);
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
  while (isHome(current) && current == "home:connecting" && millis() - start < CONNECT_WAIT_MS && !requested) {
    delay(1000);
    current = statusChar->readValue();
  }
  showOssmStatus(current);
  succeeded = mode == OssmLinkMode::Keep || isHome(current) == home;

  // The viewer address, with the key the WebSocket needs and the code that
  // unlocks control. Both are only readable over the encrypted link.
  std::string key = paired && keyChar ? keyChar->readValue() : "";
  std::string code = paired && codeChar ? codeChar->readValue() : "";
  char url[OSSM_LINK_URL_SIZE] = "";
  if (isHome(current) && current != "home:connecting" && current != "home:unavailable") {
    int len = snprintf(url, sizeof(url), "http://%s/", current.c_str() + 5);
    const char *sep = "#";
    if (!key.empty()) {
      len += snprintf(url + len, sizeof(url) - len, "%skey=%s", sep, key.c_str());
      sep = "&";
    }
    if (!code.empty() && len < (int)sizeof(url)) {
      snprintf(url + len, sizeof(url) - len, "%scode=%s", sep, code.c_str());
    }
  }
  setShared(viewerUrl, sizeof(viewerUrl), url);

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
