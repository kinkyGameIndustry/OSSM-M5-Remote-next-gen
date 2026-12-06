#include "ossm_link.h"

#include <Arduino.h>
#include <NimBLEDevice.h>

#include "home_wifi.h"

// See ossm-rs/ossm docs/websocket-telemetry.md
static const char *SERVICE_UUID = "522b443a-4f53-534d-0001-420badbabe69";
static const char *WIFI_CONFIG_UUID = "522b443a-4f53-534d-4000-420badbabe69";
static const char *WIFI_STATUS_UUID = "522b443a-4f53-534d-4010-420badbabe69";

static const uint8_t PAYLOAD_VERSION = 1;
static const uint8_t MODE_DIRECT = 0;
static const uint8_t MODE_HOME = 1;

static const unsigned long SEARCH_TIMEOUT_MS = 60000;
// How long to wait for the OSSM to report its IP address
static const unsigned long CONNECT_WAIT_MS = 20000;

static TaskHandle_t task = nullptr;
static volatile bool requested = false;
static volatile bool requestHome = false;
static volatile bool succeeded = true;

static portMUX_TYPE statusLock = portMUX_INITIALIZER_UNLOCKED;
static char status[48] = "";
static char statusCopy[48] = "";

static void setStatus(const char *text) {
  portENTER_CRITICAL(&statusLock);
  strlcpy(status, text, sizeof(status));
  portEXIT_CRITICAL(&statusLock);
  Serial.printf("OSSM link: %s\n", text);
}

const char *ossmLinkStatus() {
  portENTER_CRITICAL(&statusLock);
  memcpy(statusCopy, status, sizeof(status));
  portEXIT_CRITICAL(&statusLock);
  return statusCopy;
}

// "direct", "home:connecting" or "home:<ip>" from the OSSM, as a status line
static void showOssmStatus(const std::string &value) {
  char text[48];
  if (value == "direct") {
    snprintf(text, sizeof(text), "OSSM: direct");
  } else if (value == "home:connecting") {
    snprintf(text, sizeof(text), "OSSM: joining WiFi");
  } else if (value == "home:unavailable") {
    snprintf(text, sizeof(text), "OSSM: no WiFi, direct");
  } else if (value.rfind("home:", 0) == 0) {
    snprintf(text, sizeof(text), "OSSM: %s", value.c_str() + 5);
  } else {
    snprintf(text, sizeof(text), "OSSM: %s", value.c_str());
  }
  setStatus(text);
}

static bool isHome(const std::string &value) { return value.rfind("home:", 0) == 0; }

bool ossmLinkSucceeded() { return succeeded && !requested; }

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

static void sendOnce(bool home) {
  succeeded = false;
  if (home && homeWifiAvailability() != HomeWifiAvailability::Available) {
    setStatus("Home WiFi not available");
    return;
  }

  setStatus("Searching OSSM...");
  NimBLEAddress address;
  if (!findOssm(address)) {
    if (!requested) setStatus("OSSM not found");
    return;
  }

  NimBLEClient *client = NimBLEDevice::createClient();
  client->setConnectTimeout(10);
  if (!client->connect(address)) {
    setStatus("OSSM: could not connect");
    NimBLEDevice::deleteClient(client);
    return;
  }

  NimBLERemoteService *service = client->getService(SERVICE_UUID);
  NimBLERemoteCharacteristic *config = service ? service->getCharacteristic(WIFI_CONFIG_UUID) : nullptr;
  NimBLERemoteCharacteristic *statusChar = service ? service->getCharacteristic(WIFI_STATUS_UUID) : nullptr;
  if (!config || !statusChar) {
    setStatus("OSSM firmware has no WiFi");
    client->disconnect();
    NimBLEDevice::deleteClient(client);
    return;
  }

  std::string current = statusChar->readValue();
  if (isHome(current) != home) {
    // Encrypt the link before sending the password
    if (!client->secureConnection()) {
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
  while (home && current == "home:connecting" && millis() - start < CONNECT_WAIT_MS && !requested) {
    delay(1000);
    current = statusChar->readValue();
  }
  showOssmStatus(current);
  succeeded = isHome(current) == home;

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
    sendOnce(requestHome);
  }
}

void ossmLinkSend(bool homeWifi) {
  requestHome = homeWifi;
  requested = true;
  if (task == nullptr) {
    xTaskCreatePinnedToCore(linkTask, "ossmLink", 6144, nullptr, 1, &task, 0);
  } else {
    xTaskNotifyGive(task);
  }
}
