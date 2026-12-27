#include "ossm_update.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <sodium.h>

#include "home_wifi.h"
#include "ossm_ws.h"
#include "update_image.h"

static const char *REPO = "https://github.com/kinkyGameIndustry/ossm-next-gen/releases/";
static const unsigned long STALL_MS = 15000;

// src/certs/x509_crt_bundle.bin (board_build.embed_files)
extern const uint8_t CERTS[] asm("_binary_src_certs_x509_crt_bundle_bin_start");

using Phase = OssmUpdateView::Phase;

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static OssmUpdateView view;
// Percent: `progress` for the download, `sent` for sending it to the OSSM
static volatile int progress = 0, sent = 0;
static volatile bool running = false;
static bool installing = false;
static char tag[UPDATE_VERSION_SIZE] = "";

static void set(Phase phase, const char *text) {
  portENTER_CRITICAL(&lock);
  view.phase = phase;
  strlcpy(view.text, text, sizeof(view.text));
  portEXIT_CRITICAL(&lock);
}

void ossmUpdateView(OssmUpdateView *out) {
  portENTER_CRITICAL(&lock);
  *out = view;
  portEXIT_CRITICAL(&lock);
  out->progress = progress + sent / 2;
}

bool ossmUpdateBusy() { return running && installing; }

static const char *findLatest() {
  WiFiClientSecure client;
  client.setCACertBundle(CERTS);
  HTTPClient http;
  http.setTimeout(10000);
  http.setUserAgent("OSSM-M5-Remote");
  if (!http.begin(client, String(REPO) + "latest")) return "Could not reach GitHub";
  const char *headers[] = {"Location"};
  http.collectHeaders(headers, 1);
  int status = http.sendRequest("HEAD");
  String location = http.header("Location");
  http.end();
  if (status <= 0) return "Could not reach GitHub";
  return updateTagFromLocation(location.c_str(), tag, sizeof(tag)) ? nullptr : "No release found on GitHub";
}

// A file of the release into `out`; its size, or 0.
static size_t fetch(const char *file, uint8_t *out, size_t room, bool showProgress) {
  WiFiClientSecure client;
  client.setCACertBundle(CERTS);
  HTTPClient http;
  http.setTimeout(10000);
  http.setUserAgent("OSSM-M5-Remote");
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);  // release files are on another host
  if (!http.begin(client, String(REPO) + "download/" + tag + "/" + file) || http.GET() != HTTP_CODE_OK) return 0;
  int size = http.getSize();
  if (size <= 0 || (size_t)size > room) return 0;
  WiFiClient *stream = http.getStreamPtr();
  size_t done = 0;
  unsigned long lastData = millis();
  while (done < (size_t)size) {
    int n = stream->available() > 0 ? stream->read(out + done, min((size_t)4096, (size_t)size - done)) : 0;
    if (n > 0) {
      done += n;
      lastData = millis();
      if (showProgress) progress = (int)(50ULL * done / size);
    } else if (!http.connected() || millis() - lastData > STALL_MS) {
      return 0;
    }
    delay(n > 0 ? 1 : 5);
  }
  return done;
}

static void checkTask(void *) {
  TorqueView ossm;
  ossmWsView(&ossm);
  char text[sizeof(view.text)];
  const char *error = findLatest();
  if (error) {
    set(Phase::Idle, error);
  } else {
    const char *latest = tag + (tag[0] == 'v' || tag[0] == 'V');
    if (updateIsNewerOssm(latest, ossm.version)) {
      portENTER_CRITICAL(&lock);
      strlcpy(view.latest, latest, sizeof(view.latest));
      portEXIT_CRITICAL(&lock);
      set(Phase::Available, "A new version is available.");
    } else {
      snprintf(text, sizeof(text), "Up to date (release: %s)", latest);
      set(Phase::Idle, text);
    }
  }
  running = false;
  vTaskDelete(nullptr);
}

static const char *waitForIt(const char *latest);

static const char *install() {
  TorqueView ossm;
  ossmWsView(&ossm);
  if (ossm.phase != TorquePhase::Ready || !ossm.updatable) return "The OSSM cannot be updated now";
  if (ossm.playing) return "Stop the OSSM first";
  const char *latest = tag + (tag[0] == 'v' || tag[0] == 'V');
  char file[96], sum[65];
  snprintf(file, sizeof(file), "ossm-v%s-%s-ota.bin", latest, ossm.board);
  static char sums[4096];
  size_t n = fetch("SHA256SUMS.txt", (uint8_t *)sums, sizeof(sums) - 1, false);
  sums[n] = '\0';
  if (n == 0) return "Download failed";
  if (!updateFindSum(sums, file, sum)) return "This release has no update for this OSSM";

  size_t room = min((size_t)ossm.capacity, (size_t)4 * 1024 * 1024);
  if (room == 0 || room > ESP.getMaxAllocPsram()) room = ESP.getMaxAllocPsram();
  uint8_t *data = room > 0 ? (uint8_t *)ps_malloc(room) : nullptr;
  if (!data) return "Not enough memory";
  const char *error = nullptr;
  n = fetch(file, data, room, true);
  uint8_t hash[32];
  char hex[65] = "";
  if (n > 0) {
    crypto_hash_sha256(hash, data, n);
    sodium_bin2hex(hex, sizeof(hex), hash, sizeof(hash));
  }
  if (n == 0) error = "Download failed";
  else if (strcmp(hex, sum) != 0) error = "The download is damaged";
  else if (!updateIsOssmImage(data, n, ossm.board, latest)) error = "This release has no update for this OSSM";
  else {
    set(Phase::Installing, "Installing. Keep both switched on");
    error = ossmWsInstall(data, n, sum, &sent);
  }
  free(data);
  return error ? error : waitForIt(latest);
}

static const char *waitForIt(const char *latest) {
  TorqueView ossm;
  // It restarts, and only counts when it reports the new version
  set(Phase::Installing, "The OSSM restarts...");
  for (unsigned long start = millis(); millis() - start < 90000; delay(200)) {
    ossmWsView(&ossm);
    if (ossm.phase == TorquePhase::Ready && strcmp(ossm.version, latest) == 0) return nullptr;
  }
  return "Sent, but the new version was not seen. Check the OSSM";
}

static void installTask(void *) {
  const char *error = install();
  if (error) {
    set(Phase::Idle, error);
  } else {
    char text[sizeof(view.text)];
    snprintf(text, sizeof(text), "Updated to %s.", tag);
    set(Phase::Idle, text);
  }
  installing = false;
  running = false;
  vTaskDelete(nullptr);
}

static uint8_t *file = nullptr;
static size_t fileSize = 0;

static void fileTask(void *) {
  static char version[33];
  memcpy(version, file + 48, 32);
  version[32] = '\0';
  uint8_t hash[32];
  char hex[65];
  crypto_hash_sha256(hash, file, fileSize);
  sodium_bin2hex(hex, sizeof(hex), hash, sizeof(hash));
  progress = 50;
  const char *error = ossmWsInstall(file, fileSize, hex, &sent);
  free(file);
  file = nullptr;
  if (!error) error = waitForIt(version);
  char text[sizeof(view.text)];
  snprintf(text, sizeof(text), "Updated to %s.", version);
  set(Phase::Idle, error ? error : text);
  installing = false;
  running = false;
  vTaskDelete(nullptr);
}

static void start(TaskFunction_t function) {
  if (running) return;
  running = true;
  progress = sent = 0;
  // TLS needs more stack than the UI loop has
  if (xTaskCreatePinnedToCore(function, "ossmUpdate", 12288, nullptr, 1, nullptr, 0) != pdPASS) {
    running = installing = false;
    set(Phase::Idle, "Not enough memory");
  }
}

void ossmUpdateCheck() {
  if (running) return;
  if (!homeWifiInUse() || WiFi.status() != WL_CONNECTED) {
    set(Phase::Idle, "This needs the home WiFi");
    return;
  }
  set(Phase::Working, "Checking GitHub...");
  start(checkTask);
}

void ossmUpdateInstall() {
  if (running || view.phase != Phase::Available) return;
  installing = true;
  set(Phase::Installing, "Downloading. Keep both switched on");
  start(installTask);
}

const char *ossmUpdateFile(uint8_t *data, size_t size) {
  if (running) return "An update is already running";
  TorqueView ossm;
  ossmWsView(&ossm);
  if (ossm.phase != TorquePhase::Ready || !ossm.updatable) return "The OSSM cannot be updated now";
  if (size > ossm.capacity) return "This file is too large for this OSSM";
  char version[33] = "";
  if (size >= 112) memcpy(version, data + 48, 32);
  if (!updateIsOssmImage(data, size, ossm.board, version)) return "This file is not an update for this OSSM";
  file = data;
  fileSize = size;
  installing = true;
  set(Phase::Installing, "Installing. Keep both switched on");
  start(fileTask);
  if (running) return nullptr;
  file = nullptr;
  return "Not enough memory";
}
