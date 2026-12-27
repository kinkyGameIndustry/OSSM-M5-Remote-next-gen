#include "web_settings.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <WiFi.h>
#include <esp_http_server.h>

#include <functional>
#include <memory>

#include "boot_tune.h"
#include "home_wifi.h"
#include "ossm_update.h"
#include "ossm_ws.h"
#include "pages.h"
#include "pairing.h"
#include "remote_update.h"
#include "touch_sound.h"

static const unsigned long IDLE_MS = 30 * 60 * 1000;
static const int MAX_WRONG_CODES = 5;
static const size_t MAX_TEXT = 4096;
static const size_t MAX_OSSM_IMAGE = 4 * 1024 * 1024;

// board_build.embed_files
extern const uint8_t PAGE[] asm("_binary_src_web_settings_html_start");
extern const uint8_t PAGE_END[] asm("_binary_src_web_settings_html_end");

static WebSettingsActions act;
static httpd_handle_t server = nullptr;
static char code[7] = "";
static volatile int wrongCodes = 0;
static volatile bool used = false, closing = false;
static volatile unsigned long usedAt = 0;

// ---- Work for loop() ----

struct Job {
  std::function<void()> run;
  SemaphoreHandle_t done = xSemaphoreCreateBinary();
  ~Job() { if (done) vSemaphoreDelete(done); }
};
static QueueHandle_t jobs = nullptr;

// Runs `run` between two rounds of loop() and waits for it. The job outlives
// a wait that was given up, so `run` must own what it uses.
static bool onLoop(std::function<void()> run) {
  auto job = std::make_shared<Job>();
  if (!job->done) return false;
  job->run = std::move(run);
  auto *queued = new (std::nothrow) std::shared_ptr<Job>(job);
  if (!queued) return false;
  if (closing || xQueueSend(jobs, &queued, 0) != pdTRUE) {
    delete queued;
    return false;
  }
  for (int i = 0; i < 100 && !closing; i++) {
    if (xSemaphoreTake(job->done, pdMS_TO_TICKS(50)) == pdTRUE) return true;
  }
  return false;
}

// ---- Requests ----

static esp_err_t answer(httpd_req_t *request, const char *status, const char *error) {
  JsonDocument doc;
  if (error) doc["error"] = error;
  else doc["ok"] = true;
  String text;
  serializeJson(doc, text);
  httpd_resp_set_status(request, status);
  httpd_resp_set_type(request, "application/json");
  httpd_resp_set_hdr(request, "Cache-Control", "no-store");
  esp_err_t sent = httpd_resp_send(request, text.c_str(), text.length());
  // What was not read of a refused upload must not be taken for a new request
  return error && request->content_len > 0 ? ESP_FAIL : sent;
}
static esp_err_t ok(httpd_req_t *request) { return answer(request, "200 OK", nullptr); }
static esp_err_t refuse(httpd_req_t *request, const char *error) { return answer(request, "409 Conflict", error); }
static esp_err_t busy(httpd_req_t *request) { return answer(request, "503 Service Unavailable", "The remote is busy. Try again"); }

// A header of its own, which a page of another site cannot send along
static bool allowed(httpd_req_t *request) {
  char given[8] = "";
  uint8_t diff = 1;
  if (httpd_req_get_hdr_value_str(request, "X-Remote-Code", given, sizeof(given)) == ESP_OK && strlen(given) == 6 && code[0] &&
      wrongCodes < MAX_WRONG_CODES) {
    diff = 0;
    for (int i = 0; i < 6; i++) diff |= given[i] ^ code[i];
  }
  if (diff == 0) {
    used = true;
    usedAt = millis();
    return true;
  }
  if (given[0]) {
    wrongCodes = wrongCodes + 1;
    vTaskDelay(pdMS_TO_TICKS(500));
  }
  answer(request, "403 Forbidden", "Wrong code");
  return false;
}

// Reads the body in pieces; `part` returns false to stop
static bool readBody(httpd_req_t *request, uint8_t *buffer, size_t size, const std::function<bool(uint8_t *, size_t)> &part) {
  size_t left = request->content_len;
  int waits = 0;
  while (left > 0) {
    int got = httpd_req_recv(request, (char *)buffer, min(left, size));
    if (got == HTTPD_SOCK_ERR_TIMEOUT && ++waits < 3 && !closing) continue;
    if (got <= 0) return false;
    waits = 0;
    left -= got;
    usedAt = millis();
    if (!part(buffer, got)) return false;
  }
  return true;
}

// The body in memory of its own, with a 0 after it; null when it does not fit
static uint8_t *takeBody(httpd_req_t *request) {
  uint8_t *data = (uint8_t *)ps_malloc(request->content_len + 1);
  if (!data) return nullptr;
  size_t done = 0;
  std::unique_ptr<uint8_t[]> buffer(new (std::nothrow) uint8_t[2048]);
  bool read = buffer && readBody(request, buffer.get(), 2048, [&](uint8_t *part, size_t len) {
    memcpy(data + done, part, len);
    done += len;
    return true;
  });
  if (!read) {
    free(data);
    return nullptr;
  }
  data[done] = 0;
  return data;
}

static bool readJson(httpd_req_t *request, JsonDocument &doc) {
  if (request->content_len == 0 || request->content_len > MAX_TEXT) return false;
  std::unique_ptr<uint8_t, decltype(&free)> body(takeBody(request), free);
  return body && deserializeJson(doc, (const char *)body.get()) == DeserializationError::Ok;
}

static esp_err_t getPage(httpd_req_t *request) {
  httpd_resp_set_type(request, "text/html; charset=utf-8");
  httpd_resp_set_hdr(request, "Cache-Control", "no-store");
  httpd_resp_set_hdr(request, "X-Frame-Options", "DENY");
  httpd_resp_set_hdr(request, "Referrer-Policy", "no-referrer");
  return httpd_resp_send(request, (const char *)PAGE, PAGE_END - PAGE);
}

static void describe(JsonDocument &doc) {
  doc["version"] = APP_VERSION;
  doc["board"] = BUILD_TARGET;
  doc["moving"] = act.moving();
  JsonObject settings = doc["settings"].to<JsonObject>();
  for (int i = 0; i < act.count; i++) {
    const WebSetting &one = act.settings[i];
    if (!one.shown || one.shown()) settings[one.key] = one.get();
  }
  JsonArray currents = doc["currents"].to<JsonArray>();
  for (int ma : PAGES_CHARGE_MA) currents.add(ma);
  uint32_t colors[PAGES_COLORS];
  pagesTheme(colors);
  JsonArray theme = doc["theme"].to<JsonArray>();
  for (uint32_t color : colors) theme.add(color);
  doc["ownTheme"] = act.ownTheme();
  doc["bootText"] = act.getBootText();
  doc["speaker"] = touchSoundAvailable();
  doc["ownTune"] = touchSoundOwnTune();
  doc["tuneMs"] = BOOT_TUNE_MAX_MS;

  char text[96];
  remoteUpdateText(text, sizeof(text));
  JsonObject remote = doc["remote"].to<JsonObject>();
  RemoteUpdateState state = remoteUpdateState();
  remote["state"] = state == RemoteUpdateState::Checking    ? "checking"
                    : state == RemoteUpdateState::Available ? "available"
                    : remoteUpdateBusy()                    ? "installing" : "idle";
  remote["text"] = text;
  remote["progress"] = remoteUpdateProgress();

  OssmUpdateView update;
  TorqueView ossm;
  ossmUpdateView(&update);
  ossmWsView(&ossm);
  using Phase = OssmUpdateView::Phase;
  JsonObject o = doc["ossm"].to<JsonObject>();
  o["version"] = ossm.version;
  if (act.ossmName()) o["name"] = act.ossmName();  // "" for the usual one
  o["usualName"] = act.usualName();
  o["board"] = ossm.board;
  o["ready"] = ossm.phase == TorquePhase::Ready && ossm.updatable;
  o["state"] = update.phase == Phase::Working      ? "checking"
               : update.phase == Phase::Available  ? "available"
               : update.phase == Phase::Installing ? "installing" : "idle";
  o["text"] = update.text;
  o["latest"] = update.latest;
  o["progress"] = update.progress;
}

static esp_err_t getState(httpd_req_t *request) {
  if (!allowed(request)) return ESP_FAIL;
  auto text = std::make_shared<String>();
  if (!onLoop([text]() {
        JsonDocument doc;
        describe(doc);
        serializeJson(doc, *text);
      })) return busy(request);
  httpd_resp_set_type(request, "application/json");
  httpd_resp_set_hdr(request, "Cache-Control", "no-store");
  return httpd_resp_send(request, text->c_str(), text->length());
}

// {"brightness": 2, ...}: all or nothing
static const char *applySettings(JsonObjectConst wanted) {
  for (int pass = 0; pass < 2; pass++) {
    for (JsonPairConst pair : wanted) {
      const WebSetting *found = nullptr;
      for (int i = 0; i < act.count; i++) if (pair.key() == act.settings[i].key) found = &act.settings[i];
      if (!found || (found->shown && !found->shown())) return "This remote does not have this setting";
      if (!pair.value().is<int>()) return "Not a valid value";
      int value = pair.value();
      if (value < found->min || value > found->max) return "Not a valid value";
      if (strcmp(found->key, "chargeMa") == 0) {
        bool known = false;
        for (int ma : PAGES_CHARGE_MA) known = known || ma == value;
        if (!known) return "Not a valid value";
      }
      if (value == found->get()) continue;
      if (found->still && act.moving()) return "Stop the OSSM first";
      if (pass == 1) found->set(value);
    }
  }
  return nullptr;
}

// Carries out `change` in loop(); it returns an error or null
static esp_err_t carryOut(httpd_req_t *request, std::function<const char *()> change) {
  auto error = std::make_shared<const char *>(nullptr);
  if (!onLoop([error, change]() { *error = remoteUpdateBusy() ? "An update is running" : change(); })) return busy(request);
  return *error ? refuse(request, *error) : ok(request);
}

static esp_err_t postSet(httpd_req_t *request) {
  if (!allowed(request)) return ESP_FAIL;
  auto doc = std::make_shared<JsonDocument>();
  if (!readJson(request, *doc) || !doc->is<JsonObject>()) return answer(request, "400 Bad Request", "Not a valid request");
  return carryOut(request, [doc]() { return applySettings(doc->as<JsonObjectConst>()); });
}

// {"colors": [7 numbers]}, or {} for the standard ones
static esp_err_t postTheme(httpd_req_t *request) {
  if (!allowed(request)) return ESP_FAIL;
  JsonDocument doc;
  if (!readJson(request, doc)) return answer(request, "400 Bad Request", "Not a valid request");
  struct Colors { uint32_t one[PAGES_COLORS]; };
  auto colors = std::make_shared<Colors>();
  JsonArrayConst given = doc["colors"];
  if (!given.isNull()) {
    if (given.size() != PAGES_COLORS) return answer(request, "400 Bad Request", "Not a valid theme");
    for (int i = 0; i < PAGES_COLORS; i++) {
      if (!given[i].is<uint32_t>() || given[i].as<uint32_t>() > 0xFFFFFF) return answer(request, "400 Bad Request", "Not a valid theme");
      colors->one[i] = given[i];
    }
  }
  bool own = !given.isNull();
  return carryOut(request, [colors, own]() -> const char * {
    // Building the screens again takes a moment
    if (act.moving()) return "Stop the OSSM first";
    act.theme(own ? colors->one : nullptr);
    return nullptr;
  });
}

static esp_err_t postBootText(httpd_req_t *request) {
  if (!allowed(request)) return ESP_FAIL;
  JsonDocument doc;
  if (!readJson(request, doc) || !doc["text"].is<const char *>()) return answer(request, "400 Bad Request", "Not a valid request");
  auto text = std::make_shared<String>(doc["text"].as<const char *>());
  if (text->length() > PAGES_BOOT_TEXT) return refuse(request, "This text is too long");
  // What the remote's fonts have
  for (char c : *text) if (c < ' ' || c > '~') return refuse(request, "Only letters without accents, numbers and signs");
  return carryOut(request, [text]() -> const char * {
    act.bootText(text->c_str());
    return nullptr;
  });
}

// {"name": "Bedroom"}, or "" for the usual one. Answers when the OSSM did.
static esp_err_t postOssmName(httpd_req_t *request) {
  if (!allowed(request)) return ESP_FAIL;
  JsonDocument doc;
  if (!readJson(request, doc) || !doc["name"].is<const char *>()) return answer(request, "400 Bad Request", "Not a valid request");
  auto name = std::make_shared<String>(doc["name"].as<const char *>());
  name->trim();
  if (name->length() > DEVICE_OWN_NAME_MAX) return refuse(request, "This name is too long");
  if (!deviceLinkNameValid(name->c_str())) return refuse(request, "Only letters without accents, numbers and signs");
  struct Result { const char *error = nullptr; bool busy = true; };
  auto result = std::make_shared<Result>();
  if (!onLoop([result, name]() {
        if (!act.ossmName()) result->error = "The OSSM does not answer";
        else if (act.renaming()) result->error = "The remote is busy. Try again";
        else act.rename(name->c_str());
      })) return busy(request);
  if (result->error) return refuse(request, result->error);
  for (int i = 0; i < 40 && result->busy && !closing; i++) {
    vTaskDelay(pdMS_TO_TICKS(200));
    if (!onLoop([result]() {
          result->busy = act.renaming();
          result->error = act.renameError();
        })) return busy(request);
  }
  if (result->busy) return busy(request);
  return result->error[0] ? refuse(request, result->error) : ok(request);
}

// 16-bit mono samples at BOOT_TUNE_RATE; empty: the tune of the remote again
static esp_err_t postSound(httpd_req_t *request) {
  if (!allowed(request)) return ESP_FAIL;
  size_t size = request->content_len;
  if (size > (size_t)BOOT_TUNE_MAX_MS * BOOT_TUNE_RATE / 1000 * 2 || size % 2) return refuse(request, "This sound is too long");
  if (act.moving()) return refuse(request, "Stop the OSSM first");
  uint8_t *data = size > 0 ? takeBody(request) : nullptr;
  if (size > 0 && !data) return refuse(request, "The sound did not arrive. Try again");
  // Writing takes a while, so not in loop(); playing it stops there first
  if (!onLoop([]() { touchSoundTuneStop(); })) {
    free(data);
    return busy(request);
  }
  const char *error = touchSoundSaveTune((const int16_t *)data, size / 2);
  free(data);
  return error ? refuse(request, error) : ok(request);
}

static esp_err_t postPlay(httpd_req_t *request) {
  if (!allowed(request)) return ESP_FAIL;
  return carryOut(request, []() -> const char * {
    if (act.moving()) return "Stop the OSSM first";
    touchSoundTune();
    return nullptr;
  });
}

static esp_err_t postConnect(httpd_req_t *request) {
  if (!allowed(request)) return ESP_FAIL;
  if (request->content_len == 0 || request->content_len > MAX_TEXT) return refuse(request, "Paste a link first");
  if (act.moving()) return refuse(request, "Stop the OSSM first");
  std::unique_ptr<uint8_t, decltype(&free)> body(takeBody(request), free);
  if (!body) return busy(request);
  bool connected = false;
  const char *text = pairingConnect((const char *)body.get(), &connected);
  return connected ? ok(request) : refuse(request, text);
}

// ---- Updates ----

static esp_err_t postRemoteCheck(httpd_req_t *request) {
  if (!allowed(request)) return ESP_FAIL;
  remoteUpdateCheck();
  return ok(request);
}

static esp_err_t postRemoteInstall(httpd_req_t *request) {
  if (!allowed(request)) return ESP_FAIL;
  if (act.moving()) return refuse(request, "Stop the OSSM first");
  remoteUpdateInstall();
  return ok(request);
}

static esp_err_t postRemoteFile(httpd_req_t *request) {
  if (!allowed(request)) return ESP_FAIL;
  if (act.moving()) return refuse(request, "Stop the OSSM first");
  std::unique_ptr<uint8_t[]> buffer(new (std::nothrow) uint8_t[4096]);
  if (!buffer) return busy(request);
  if (request->content_len == 0) return refuse(request, "No file received");
  const char *error = remoteUpdateFileBegin(request->content_len);
  if (error) return refuse(request, error);
  bool read = readBody(request, buffer.get(), 4096, [&](uint8_t *data, size_t len) {
    error = remoteUpdateFilePart(data, len);
    vTaskDelay(1);
    return error == nullptr;
  });
  if (!read) {
    if (!error) error = "Connection lost";
    remoteUpdateFileFailed(error);
    return refuse(request, error);
  }
  // Restarts two seconds after this
  error = remoteUpdateFileEnd();
  return error ? refuse(request, error) : ok(request);
}

static esp_err_t postOssmCheck(httpd_req_t *request) {
  if (!allowed(request)) return ESP_FAIL;
  ossmUpdateCheck();
  return ok(request);
}

static const char *whyNoOssmUpdate() {
  TorqueView ossm;
  ossmWsView(&ossm);
  if (act.moving() || ossm.playing) return "Stop the OSSM first";
  if (ossm.phase != TorquePhase::Ready || !ossm.updatable) return "The OSSM cannot be updated now";
  if (ossmUpdateBusy() || remoteUpdateBusy()) return "An update is already running";
  return nullptr;
}

static esp_err_t postOssmInstall(httpd_req_t *request) {
  if (!allowed(request)) return ESP_FAIL;
  const char *error = whyNoOssmUpdate();
  if (error) return refuse(request, error);
  ossmUpdateInstall();
  return ok(request);
}

static esp_err_t postOssmFile(httpd_req_t *request) {
  if (!allowed(request)) return ESP_FAIL;
  const char *error = whyNoOssmUpdate();
  if (error) return refuse(request, error);
  if (request->content_len < 1024 || request->content_len > MAX_OSSM_IMAGE) return refuse(request, "This file is not an update for this OSSM");
  uint8_t *data = takeBody(request);
  if (!data) return refuse(request, "The file did not arrive. Try again");
  size_t size = request->content_len;
  // Again: receiving took a while
  error = whyNoOssmUpdate();
  if (!error) error = ossmUpdateFile(data, size);  // takes `data` when it starts
  if (error) free(data);
  return error ? refuse(request, error) : ok(request);
}

// ---- Open and close ----

void webSettingsBegin(const WebSettingsActions &actions) {
  act = actions;
  jobs = xQueueCreate(4, sizeof(std::shared_ptr<Job> *));
}

bool webSettingsOpen() {
  if (server) return true;
  if (!jobs || !homeWifiInUse() || WiFi.status() != WL_CONNECTED) return false;
  snprintf(code, sizeof(code), "%06lu", (unsigned long)(esp_random() % 1000000UL));
  wrongCodes = 0;
  used = closing = false;
  usedAt = millis();
  static const httpd_uri_t ROUTES[] = {
      {"/", HTTP_GET, getPage, nullptr},
      {"/api/state", HTTP_GET, getState, nullptr},
      {"/api/set", HTTP_POST, postSet, nullptr},
      {"/api/theme", HTTP_POST, postTheme, nullptr},
      {"/api/boot-text", HTTP_POST, postBootText, nullptr},
      {"/api/ossm/name", HTTP_POST, postOssmName, nullptr},
      {"/api/sound", HTTP_POST, postSound, nullptr},
      {"/api/play", HTTP_POST, postPlay, nullptr},
      {"/api/connect", HTTP_POST, postConnect, nullptr},
      {"/api/remote/check", HTTP_POST, postRemoteCheck, nullptr},
      {"/api/remote/install", HTTP_POST, postRemoteInstall, nullptr},
      {"/api/remote/file", HTTP_POST, postRemoteFile, nullptr},
      {"/api/ossm/check", HTTP_POST, postOssmCheck, nullptr},
      {"/api/ossm/install", HTTP_POST, postOssmInstall, nullptr},
      {"/api/ossm/file", HTTP_POST, postOssmFile, nullptr},
  };
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.stack_size = 8192;
  config.task_priority = 1;
  config.core_id = 0;
  config.max_open_sockets = 3;
  config.max_uri_handlers = sizeof(ROUTES) / sizeof(ROUTES[0]);
  config.lru_purge_enable = true;
  if (httpd_start(&server, &config) != ESP_OK) {
    server = nullptr;
    return false;
  }
  for (const httpd_uri_t &route : ROUTES) httpd_register_uri_handler(server, &route);
  remoteUpdateAllow(true);
  return true;
}

static void runJobs() {
  std::shared_ptr<Job> *next;
  while (xQueueReceive(jobs, &next, 0) == pdTRUE) {
    (*next)->run();
    xSemaphoreGive((*next)->done);
    delete next;
  }
}

void webSettingsClose() {
  // Also not in the middle of receiving an update
  if (!server || remoteUpdateBusy()) return;
  closing = true;  // no request waits for loop() any more
  httpd_stop(server);
  server = nullptr;
  runJobs();
  code[0] = '\0';
  remoteUpdateAllow(false);
}

bool webSettingsIsOpen() { return server != nullptr; }
const char *webSettingsCode() { return code; }
bool webSettingsUsed() { return used; }

void webSettingsLoop() {
  if (!server) return;
  runJobs();
  if (wrongCodes >= MAX_WRONG_CODES || millis() - usedAt > IDLE_MS || !homeWifiInUse()) webSettingsClose();
}
