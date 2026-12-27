#include "remote_update.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <Update.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_ota_ops.h>

#include <memory>

#include "espnow_link.h"
#include "home_wifi.h"
#include "update_image.h"

static const char *REPO = "kinkyGameIndustry/OSSM-M5-Remote-next-gen";
static const unsigned long CONFIRM_MS = 20000;
static const unsigned long OPEN_TIMEOUT_MS = 10 * 60 * 1000;
static const unsigned long STALL_MS = 15000;
static const int MAX_WRONG_CODES = 5;

// Found by the update check of the firmware that installs this one
static const char MARKER[] __attribute__((used)) = UPDATE_MARKER_PREFIX BUILD_TARGET ":" APP_VERSION ";";

// src/certs/x509_crt_bundle.bin (board_build.embed_files)
extern const uint8_t CERTS[] asm("_binary_src_certs_x509_crt_bundle_bin_start");

static WebServer server(80);
static int charge = 0;
static void (*redraw)() = nullptr;
static bool pageOpen = false;
static volatile bool allowed = false;  // by web_settings.cpp
static bool routes = false;
static unsigned long openedAt = 0;
static int wrongCodes = 0;
static char code[7] = "";

static volatile RemoteUpdateState state = RemoteUpdateState::Idle;
static volatile int progress = 0;
static volatile bool taskRunning = false;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static char text[96] = "";
static char latestTag[UPDATE_VERSION_SIZE] = "";
static unsigned long restartAt = 0;
static bool rolledBack = false;
static bool confirmPending = false;

// Arduino would accept a new firmware before it did anything; see CONFIRM_MS
extern "C" bool verifyRollbackLater() { return true; }

static void set(RemoteUpdateState newState, const char *newText) {
  portENTER_CRITICAL(&lock);
  strlcpy(text, newText, sizeof(text));
  portEXIT_CRITICAL(&lock);
  state = newState;
}

RemoteUpdateState remoteUpdateState() { return state; }
bool remoteUpdateBusy() { return state == RemoteUpdateState::Installing || state == RemoteUpdateState::Restarting; }
int remoteUpdateProgress() { return progress; }
const char *remoteUpdateCode() { return code; }
bool remoteUpdateIsOpen() { return pageOpen; }

void remoteUpdateText(char *out, unsigned size) {
  portENTER_CRITICAL(&lock);
  strlcpy(out, text, size);
  portEXIT_CRITICAL(&lock);
}

bool remoteUpdateTakeRolledBack() {
  bool value = rolledBack;
  rolledBack = false;
  return value;
}

// The partition a new firmware was written to, until it proved itself
static void saveTarget(uint32_t address) {
  Preferences prefs;
  prefs.begin("update", false);
  prefs.putUInt("target", address);
  prefs.end();
}

void remoteUpdateBegin(int chargeMa, void (*showProgress)()) {
  charge = chargeMa;
  redraw = showProgress;
  const esp_partition_t *running = esp_ota_get_running_partition();
  esp_ota_img_states_t otaState;
  confirmPending =
      esp_ota_get_state_partition(running, &otaState) == ESP_OK && otaState == ESP_OTA_IMG_PENDING_VERIFY;

  Preferences prefs;
  prefs.begin("update", false);
  uint32_t target = prefs.getUInt("target", 0);
  prefs.end();
  if (target != 0 && target != running->address) {
    rolledBack = true;
    saveTarget(0);
  }
}

// ---- Writing, the same for both sources ----

static std::unique_ptr<UpdateImageCheck> check;

static bool startWriting(size_t size) {
  check.reset(new UpdateImageCheck(MARKER));
  progress = 0;
  return Update.begin(size > 0 ? size : UPDATE_SIZE_UNKNOWN);
}

static bool writePart(uint8_t *data, size_t len) {
  check->feed(data, len);
  return !check->badHeader() && Update.write(data, len) == len;
}

// Checks and activates; an error for the user, or null when it will restart
static const char *finishWriting() {
  if (!check->ok()) {
    Update.abort();
    return "This file is not an update for this remote";
  }
  const esp_partition_t *target = esp_ota_get_next_update_partition(nullptr);
  // The ESP image's own checksum is verified here
  if (!Update.end(true)) return "The file is damaged";
  saveTarget(target->address);
  return nullptr;
}

static const char *whyNot() {
  if (espNowLinkRunning(millis())) return "Stop the OSSM first";
  // The other partition still holds the firmware to go back to
  if (confirmPending) return "Just updated: try again in 20 seconds";
  if (remoteUpdateBusy() || taskRunning) return "An update is already running";
  return nullptr;
}

static void restartSoon() {
  progress = 100;
  restartAt = millis() + 2000;
  set(RemoteUpdateState::Restarting, "Installed. Restarting...");
}

// ---- From GitHub ----

static const char *findLatest(char *tag, size_t size) {
  WiFiClientSecure client;
  client.setCACertBundle(CERTS);
  HTTPClient http;
  http.setTimeout(10000);
  http.setUserAgent("OSSM-M5-Remote");
  if (!http.begin(client, String("https://github.com/") + REPO + "/releases/latest")) return "Could not reach GitHub";
  const char *headers[] = {"Location"};
  http.collectHeaders(headers, 1);
  int status = http.sendRequest("HEAD");
  String location = http.header("Location");
  http.end();
  if (status <= 0) return "Could not reach GitHub";
  return updateTagFromLocation(location.c_str(), tag, size) ? nullptr : "No release found on GitHub";
}

static void checkTask(void *) {
  char tag[sizeof(latestTag)] = "";
  const char *error = findLatest(tag, sizeof(tag));
  char message[96];
  if (error) {
    set(RemoteUpdateState::Failed, error);
  } else if (updateIsNewer(tag, APP_VERSION)) {
    strlcpy(latestTag, tag, sizeof(latestTag));
    snprintf(message, sizeof(message), "New version: %s", tag);
    set(RemoteUpdateState::Available, message);
  } else {
    snprintf(message, sizeof(message), "Up to date (latest: %s)", tag);
    set(RemoteUpdateState::UpToDate, message);
  }
  taskRunning = false;
  vTaskDelete(nullptr);
}

static const char *download() {
  char url[224];
  if (!updateAssetUrl(REPO, latestTag, APP_NAME, BUILD_TARGET, charge, url, sizeof(url))) return "No release found on GitHub";
  WiFiClientSecure client;
  client.setCACertBundle(CERTS);
  HTTPClient http;
  http.setTimeout(10000);
  http.setUserAgent("OSSM-M5-Remote");
  // Release files are on another host
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(client, url)) return "Could not reach GitHub";
  int status = http.GET();
  if (status == HTTP_CODE_NOT_FOUND) return "This release has no update for this remote";
  if (status != HTTP_CODE_OK) return "Download failed";
  int size = http.getSize();
  if (size <= 0) return "Download failed";
  if (!startWriting(size)) return "Not enough room for the update";

  std::unique_ptr<uint8_t[]> buffer(new uint8_t[4096]);
  WiFiClient *stream = http.getStreamPtr();
  int done = 0;
  unsigned long lastData = millis();
  while (done < size) {
    int available = stream->available();
    if (available <= 0) {
      if (!http.connected() || millis() - lastData > STALL_MS) {
        Update.abort();
        return "Connection lost";
      }
      delay(5);
      continue;
    }
    int len = stream->read(buffer.get(), min(min(available, 4096), size - done));
    if (len <= 0) continue;
    lastData = millis();
    if (!writePart(buffer.get(), len)) {
      bool wrongFile = check->badHeader();
      Update.abort();
      return wrongFile ? "This file is not an update for this remote" : "Could not write the update";
    }
    done += len;
    progress = (int)(100LL * done / size);
    delay(1);
  }
  return finishWriting();
}

static void installTask(void *) {
  const char *error = download();
  if (error) set(RemoteUpdateState::Failed, error);
  else restartSoon();
  taskRunning = false;
  vTaskDelete(nullptr);
}

// TLS needs more stack than the UI loop has
static void startTask(TaskFunction_t function) {
  taskRunning = true;
  if (xTaskCreatePinnedToCore(function, "update", 12288, nullptr, 1, nullptr, 0) != pdPASS) {
    taskRunning = false;
    set(RemoteUpdateState::Failed, "Not enough memory");
  }
}

void remoteUpdateCheck() {
  if ((!pageOpen && !allowed) || taskRunning || remoteUpdateBusy()) return;
  set(RemoteUpdateState::Checking, "Checking GitHub...");
  startTask(checkTask);
}

void remoteUpdateInstall() {
  if ((!pageOpen && !allowed) || state != RemoteUpdateState::Available) return;
  const char *reason = whyNot();
  if (reason) {
    // Stays available, for another try
    set(RemoteUpdateState::Available, reason);
    return;
  }
  progress = 0;
  set(RemoteUpdateState::Installing, "Installing. Keep the remote on");
  startTask(installTask);
}

// ---- From the page of web_settings.cpp ----

void remoteUpdateAllow(bool value) {
  allowed = value;
  if (value && !taskRunning && !remoteUpdateBusy()) set(RemoteUpdateState::Idle, "");
}

static size_t fileSize = 0, fileDone = 0;

const char *remoteUpdateFileBegin(size_t size) {
  const char *reason = whyNot();
  if (reason) return reason;
  if (!startWriting(size)) {
    Update.abort();
    return "Not enough room for the update";
  }
  fileSize = size;
  fileDone = 0;
  set(RemoteUpdateState::Installing, "Installing. Keep the remote on");
  return nullptr;
}

const char *remoteUpdateFilePart(uint8_t *data, size_t len) {
  if (!writePart(data, len)) return check->badHeader() ? "This file is not an update for this remote" : "Could not write the update";
  fileDone += len;
  progress = (int)(100ULL * fileDone / fileSize);
  return nullptr;
}

const char *remoteUpdateFileEnd() {
  const char *error = finishWriting();
  if (error) set(RemoteUpdateState::Failed, error);
  else restartSoon();
  return error;
}

void remoteUpdateFileFailed(const char *error) {
  Update.abort();
  set(RemoteUpdateState::Failed, error);
}

// ---- From a browser ----

static const char PAGE[] = R"(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>OSSM Remote update</title>
<style>body{font-family:system-ui,sans-serif;max-width:420px;margin:24px auto;padding:0 16px;background:#16141a;color:#eee}
h1{font-size:20px}label{display:block;margin:14px 0 4px}input{width:100%;box-sizing:border-box;padding:10px;font-size:16px;border-radius:8px;border:1px solid #555;background:#222;color:#eee}
button{margin-top:18px;width:100%;padding:12px;font-size:16px;border:0;border-radius:8px;background:#8b45d9;color:#fff}button:disabled{opacity:.5}
p{color:#aaa;font-size:14px}#s{color:#eee;font-size:16px}</style></head><body>
<h1>OSSM Remote: firmware update</h1><p>Installed: )" APP_VERSION " (" BUILD_TARGET R"()</p>
<form id="f"><label for="c">Code on the remote's screen</label>
<input id="c" inputmode="numeric" pattern="[0-9]{6}" maxlength="6" required autocomplete="off">
<label for="b">Update file (ends in -ota.bin)</label><input id="b" type="file" accept=".bin" required>
<button id="g">Install</button></form><p id="s"></p>
<script>f.onsubmit=e=>{e.preventDefault();const d=new FormData(),x=new XMLHttpRequest(),z=b.files[0];d.append("file",z);
g.disabled=true;x.open("POST","/update");x.setRequestHeader("X-Update-Code",c.value);x.setRequestHeader("X-Update-Size",z.size);
x.upload.onprogress=p=>{s.textContent="Sending: "+Math.round(100*p.loaded/p.total)+"%"};
x.onload=()=>{s.textContent=x.responseText;g.disabled=x.status==200};
x.onerror=()=>{s.textContent="Connection lost. Look at the remote's screen.";g.disabled=false};x.send(d)}</script></body></html>)";

static const char *uploadError = nullptr;
static bool uploadStarted = false;  // this request may write
static bool uploadDone = false;
static size_t uploadSize = 0;

static bool codeMatches(const String &given) {
  if (given.length() != 6 || code[0] == '\0') return false;
  uint8_t diff = 0;
  for (int i = 0; i < 6; i++) diff |= given[i] ^ code[i];
  return diff == 0;
}

static void failUpload(const char *error) {
  Update.abort();
  uploadStarted = false;
  uploadError = error;
  set(RemoteUpdateState::Failed, error);
}

static void handleUploadData() {
  HTTPUpload &upload = server.upload();
  switch (upload.status) {
    case UPLOAD_FILE_START:
      if (uploadStarted || uploadDone) return;  // only one file per request
      uploadError = nullptr;
      if (!codeMatches(server.header("X-Update-Code"))) {
        wrongCodes++;
        uploadError = "Wrong code";
        return;
      }
      uploadError = whyNot();
      if (uploadError) return;
      uploadSize = server.header("X-Update-Size").toInt();
      if (!startWriting(0)) {
        failUpload("Not enough room for the update");
        return;
      }
      uploadStarted = true;
      set(RemoteUpdateState::Installing, "Installing. Keep the remote on");
      if (redraw) redraw();
      break;
    case UPLOAD_FILE_WRITE: {
      if (!uploadStarted) return;
      if (!writePart(upload.buf, upload.currentSize)) {
        failUpload(check->badHeader() ? "This file is not an update for this remote" : "Could not write the update");
        return;
      }
      size_t done = upload.totalSize + upload.currentSize;
      int percent = uploadSize > 0 ? (int)min((uint64_t)100, (uint64_t)100 * done / uploadSize) : 0;
      if (percent != progress) {
        progress = percent;
        if (redraw) redraw();
      }
      break;
    }
    case UPLOAD_FILE_END:
      if (!uploadStarted) return;
      uploadStarted = false;
      uploadError = finishWriting();
      if (uploadError) set(RemoteUpdateState::Failed, uploadError);
      else uploadDone = true;
      break;
    case UPLOAD_FILE_ABORTED:
      if (uploadStarted) failUpload("Connection lost");
      break;
  }
}

static void handleUploadDone() {
  if (uploadDone) {
    uploadDone = false;
    server.send(200, "text/plain", "Installed. The remote restarts now.");
    restartSoon();
  } else {
    server.send(uploadError ? 403 : 400, "text/plain", uploadError ? uploadError : "No file received");
    uploadError = nullptr;
  }
}

bool remoteUpdateOpen() {
  if (pageOpen) return true;
  if (!homeWifiInUse() || WiFi.status() != WL_CONNECTED) return false;
  snprintf(code, sizeof(code), "%06lu", (unsigned long)(esp_random() % 1000000UL));
  wrongCodes = 0;
  uploadError = nullptr;
  uploadStarted = false;
  uploadDone = false;
  if (!routes) {
    routes = true;
    server.on("/", HTTP_GET, []() { server.send(200, "text/html; charset=utf-8", PAGE); });
    server.on("/update", HTTP_POST, handleUploadDone, handleUploadData);
    server.onNotFound([]() { server.send(404, "text/plain", "Not found"); });
    const char *headers[] = {"X-Update-Code", "X-Update-Size"};
    server.collectHeaders(headers, 2);
  }
  server.begin();
  pageOpen = true;
  openedAt = millis();
  if (!taskRunning) set(RemoteUpdateState::Idle, "");
  return true;
}

void remoteUpdateClose() {
  if (!pageOpen || remoteUpdateBusy()) return;
  server.stop();
  pageOpen = false;
  code[0] = '\0';
}

void remoteUpdateLoop() {
  if (confirmPending && millis() > CONFIRM_MS) {
    confirmPending = false;
    esp_ota_mark_app_valid_cancel_rollback();
    saveTarget(0);
  }
  if (state == RemoteUpdateState::Restarting) {
    if ((long)(millis() - restartAt) > 0) ESP.restart();
    return;
  }
  if (!pageOpen || state == RemoteUpdateState::Installing) return;
  server.handleClient();
  if (wrongCodes >= MAX_WRONG_CODES || millis() - openedAt > OPEN_TIMEOUT_MS) remoteUpdateClose();
}
