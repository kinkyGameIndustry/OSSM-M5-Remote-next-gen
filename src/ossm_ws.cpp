#include "ossm_ws.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <sodium.h>

#include <memory>

#include "home_wifi.h"
#include "ossm_link.h"
#include "ossm_link_codec.h"
#include "resistance.h"
#include "torque_profiles.h"
#include "moment.h"

static const int CONNECT_MS = 2500;
static const unsigned long QUIET_MS = 5000;   // it sends a state every second
static const unsigned long REPLY_MS = 2500;
static const unsigned long RETRY_MS = 3000;
static const unsigned long MESSAGE_MS = 6000;
// `hello` lists every pattern with its description
static const size_t BUFFER = 12 * 1024;
static const size_t TAG = crypto_aead_chacha20poly1305_ietf_ABYTES;

enum class Change : uint8_t { Torque, Force, Profile, Limit, PullOut, Install };
struct Request {
  Change change;
  int value;
};

static QueueHandle_t requests = nullptr;
static volatile bool wanted = false;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static TorqueView view;
static unsigned long messageAt = 0;
static volatile bool cancelPullOut = false;
static volatile unsigned long motorOffAt = 0;  // asked for then; 0 no

// The firmware to install, for ossmWsInstall
static struct {
  const uint8_t *data;
  size_t size;
  const char *sha256;
  volatile int *progress;
  const char *error;
} image;
static SemaphoreHandle_t installed = nullptr;

static const float PULL_OUT_MM_S = 100;
static const unsigned long PULL_OUT_MS = 12000;

static void setPhase(TorquePhase phase) {
  portENTER_CRITICAL(&lock);
  view.phase = phase;
  if (phase != TorquePhase::Ready && phase != TorquePhase::Busy) {
    view.playing = view.pulling = view.motorOff = false;
    view.fault[0] = '\0';
    view.resistance = -1;
    for (int &percent : view.limits) percent = -1;
  }
  portEXIT_CRITICAL(&lock);
}

static void say(const char *text) {
  portENTER_CRITICAL(&lock);
  strlcpy(view.message, text, sizeof(view.message));
  messageAt = millis();
  portEXIT_CRITICAL(&lock);
}

void ossmWsView(TorqueView *out) {
  portENTER_CRITICAL(&lock);
  if (view.message[0] && millis() - messageAt > MESSAGE_MS) view.message[0] = '\0';
  *out = view;
  portEXIT_CRITICAL(&lock);
}

static bool online() { return homeWifiInUse() && WiFi.status() == WL_CONNECTED; }

static char viewerUrl[OSSM_LINK_URL_SIZE] = "";

bool ossmWsViewerUrl(char *out, size_t size) {
  if (!wanted || !online() || !size) return false;
  portENTER_CRITICAL(&lock);
  size_t len = strlcpy(out, viewerUrl, size);
  portEXIT_CRITICAL(&lock);
  return len && len < size;
}

class Session {
 public:
  ~Session() {
    portENTER_CRITICAL(&lock);
    viewerUrl[0] = 0;
    portEXIT_CRITICAL(&lock);
  }

  // Until it is no longer wanted, or the connection ends. False: not reached.
  bool run(const char *host, const char *key, const char *controlCode) {
    code = controlCode;
    buffer.reset(new (std::nothrow) uint8_t[BUFFER]);
    if (!buffer) return false;
    client.setTimeout(3);
    if (!client.connect(host, 80, CONNECT_MS)) return false;
    client.setNoDelay(true);
    if (!upgrade(host)) return false;
    if (!handshake(key)) return true;
    bool published = false;
    unsigned long lastPing = millis();
    while (wanted && online()) {
      Request request;
      if (known && xQueueReceive(requests, &request, 0) == pdTRUE) {
        if (!change(request)) return true;
      }
      if (!pump()) return true;
      if (!published && received) {
        // mDNS may have found a different machine address than the saved one.
        char url[OSSM_LINK_URL_SIZE];
        IPAddress peer = client.remoteIP();
        if ((uint32_t)peer && ossmViewerUrl(peer.toString().c_str(), key, code, url, sizeof(url))) {
          portENTER_CRITICAL(&lock);
          strlcpy(viewerUrl, url, sizeof(viewerUrl));
          portEXIT_CRITICAL(&lock);
          published = true;
        }
      }
      if (millis() - lastPing > 1000) {
        lastPing = millis();
        if (!send("{\"type\":\"ping\"}")) return true;
      }
    }
    client.stop();
    return true;
  }

 private:
  WiFiClient client;
  std::unique_ptr<uint8_t[]> buffer;
  const char *code = "";
  uint8_t receiveKey[32], sendKey[32];
  uint64_t received = 0, sent = 0;
  unsigned long lastData = 0;
  bool known = false;
  bool controlling = false;
  char engine[12] = "", motor[12] = "", token[40] = "";
  bool torqueOn = false;
  float speed = 0, maxVelocity = 600, minPosition = 0, position = 1e9;
  bool watchPosition = false;
  ResistanceMeter meter;
  JsonDocument filter;
  float errorMm = 6;
  // The answer that change() waits for
  char replyType[12] = "";
  bool replyOk = false;
  char replyReason[16] = "";

  bool upgrade(const char *host) {
    uint8_t random[16];
    esp_fill_random(random, sizeof(random));
    char wsKey[sodium_base64_ENCODED_LEN(16, sodium_base64_VARIANT_ORIGINAL)];
    sodium_bin2base64(wsKey, sizeof(wsKey), random, sizeof(random), sodium_base64_VARIANT_ORIGINAL);
    client.print(String("GET /ws HTTP/1.1\r\nHost: ") + host + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: " + wsKey + "\r\n\r\n");
    String line = client.readStringUntil('\n');
    int status = line.startsWith("HTTP/1.") ? line.substring(9, 12).toInt() : 0;
    while (status != 0 && line != "\r") {
      line = client.readStringUntil('\n');
      if (line.length() == 0) return false;
    }
    if (status == 503) say("Too many apps are connected to the OSSM");
    lastData = millis();
    return status == 101;
  }

  bool readExact(uint8_t *out, size_t len) {
    unsigned long start = millis();
    while (len > 0) {
      int n = client.available() > 0 ? client.read(out, len) : 0;
      if (n > 0) {
        out += n;
        len -= n;
        continue;
      }
      if (!client.connected() || millis() - start > QUIET_MS) return false;
      vTaskDelay(1);
    }
    return true;
  }

  // One frame into `buffer`, with a 0 behind it; -1 when the connection ended
  int readFrame(uint8_t *opcode) {
    uint8_t head[8];
    if (!readExact(head, 2)) return -1;
    *opcode = head[0] & 0x0F;
    if (!(head[0] & 0x80) || (head[1] & 0x80)) return -1;  // the OSSM sends neither parts nor masks
    size_t len = head[1];
    if (len == 126) {
      if (!readExact(head, 2)) return -1;
      len = ((size_t)head[0] << 8) | head[1];
    } else if (len == 127) {
      return -1;
    }
    if (len >= BUFFER || !readExact(buffer.get(), len)) return -1;
    buffer[len] = 0;
    lastData = millis();
    return (int)len;
  }

  bool sendFrame(uint8_t opcode, const uint8_t *data, size_t len) {
    uint8_t frame[8 + 512];
    if (len > 512) return false;
    size_t at = 0;
    frame[at++] = 0x80 | opcode;
    if (len < 126) {
      frame[at++] = 0x80 | (uint8_t)len;
    } else {
      frame[at++] = 0x80 | 126;
      frame[at++] = (uint8_t)(len >> 8);
      frame[at++] = (uint8_t)len;
    }
    uint8_t *mask = frame + at;
    esp_fill_random(mask, 4);
    at += 4;
    for (size_t i = 0; i < len; i++) frame[at + i] = data[i] ^ mask[i & 3];
    return client.write(frame, at + len) == at + len;
  }

  static void nonce(uint64_t counter, uint8_t out[12]) {
    memset(out, 0, 4);
    for (int i = 0; i < 8; i++) out[4 + i] = (uint8_t)(counter >> (8 * i));
  }

  bool send(const char *text) {
    uint8_t sealed[256], n[12];
    size_t len = strlen(text);
    if (len + TAG > sizeof(sealed)) return false;
    nonce(sent++, n);
    unsigned long long sealedLen = 0;
    crypto_aead_chacha20poly1305_ietf_encrypt(sealed, &sealedLen, (const uint8_t *)text, len, nullptr, 0, nullptr, n, sendKey);
    return sendFrame(0x2, sealed, sealedLen);
  }

  bool handshake(const char *keyText) {
    uint8_t opcode, key[32], serverSalt[16], clientSalt[16], proof[32];
    size_t len = 0;
    if (sodium_base642bin(key, sizeof(key), keyText, strlen(keyText), nullptr, &len, nullptr,
                          sodium_base64_VARIANT_URLSAFE_NO_PADDING) != 0 || len != sizeof(key)) return false;
    if (readFrame(&opcode) < 0 || opcode != 0x1) return false;
    JsonDocument doc;
    if (deserializeJson(doc, (const char *)buffer.get()) != DeserializationError::Ok) return false;
    const char *salt = doc["salt"] | "";
    if (strcmp(doc["type"] | "", "handshake") != 0 || strcmp(doc["cipher"] | "", "chacha20-poly1305") != 0 ||
        sodium_base642bin(serverSalt, sizeof(serverSalt), salt, strlen(salt), nullptr, &len, nullptr,
                          sodium_base64_VARIANT_ORIGINAL) != 0 || len != sizeof(serverSalt)) {
      setPhase(TorquePhase::Unsupported);
      return false;
    }
    esp_fill_random(clientSalt, sizeof(clientSalt));

    crypto_auth_hmacsha256_state mac;
    crypto_auth_hmacsha256_init(&mac, key, sizeof(key));
    crypto_auth_hmacsha256_update(&mac, (const uint8_t *)"ossm-ws-v2 client", 17);
    crypto_auth_hmacsha256_update(&mac, serverSalt, sizeof(serverSalt));
    crypto_auth_hmacsha256_update(&mac, clientSalt, sizeof(clientSalt));
    crypto_auth_hmacsha256_final(&mac, proof);

    // HKDF-SHA256, 64 bytes: the OSSM's key, then the client's
    uint8_t salts[32], prk[32];
    memcpy(salts, serverSalt, 16);
    memcpy(salts + 16, clientSalt, 16);
    crypto_auth_hmacsha256_init(&mac, salts, sizeof(salts));
    crypto_auth_hmacsha256_update(&mac, key, sizeof(key));
    crypto_auth_hmacsha256_final(&mac, prk);
    static const char INFO[] = "ossm-ws-v2 keys";
    uint8_t part = 1;
    crypto_auth_hmacsha256_init(&mac, prk, sizeof(prk));
    crypto_auth_hmacsha256_update(&mac, (const uint8_t *)INFO, sizeof(INFO) - 1);
    crypto_auth_hmacsha256_update(&mac, &part, 1);
    crypto_auth_hmacsha256_final(&mac, receiveKey);
    part = 2;
    crypto_auth_hmacsha256_init(&mac, prk, sizeof(prk));
    crypto_auth_hmacsha256_update(&mac, receiveKey, sizeof(receiveKey));
    crypto_auth_hmacsha256_update(&mac, (const uint8_t *)INFO, sizeof(INFO) - 1);
    crypto_auth_hmacsha256_update(&mac, &part, 1);
    crypto_auth_hmacsha256_final(&mac, sendKey);

    char saltText[32], proofText[64], answer[160];
    sodium_bin2base64(saltText, sizeof(saltText), clientSalt, sizeof(clientSalt), sodium_base64_VARIANT_ORIGINAL);
    sodium_bin2base64(proofText, sizeof(proofText), proof, sizeof(proof), sodium_base64_VARIANT_ORIGINAL);
    snprintf(answer, sizeof(answer), "{\"type\":\"handshake\",\"salt\":\"%s\",\"proof\":\"%s\"}", saltText, proofText);
    return sendFrame(0x1, (const uint8_t *)answer, strlen(answer));
  }

  // Handles one message if there is any; false when the connection ended
  bool pump() {
    if (unsigned long asked = motorOffAt) {
      motorOffAt = 0;
      // Not one from before a lost connection
      if (millis() - asked < 1500 && !send("{\"type\":\"stop\"}")) return false;
    }
    if (client.available() < 2) {
      if (!client.connected() || millis() - lastData > QUIET_MS) return false;
      vTaskDelay(pdMS_TO_TICKS(5));
      return true;
    }
    uint8_t opcode;
    int len = readFrame(&opcode);
    if (len < 0) return false;
    if (opcode == 0x9) return sendFrame(0xA, buffer.get(), min(len, 125));
    if (opcode == 0xA) return true;
    if (opcode == 0x1) {
      say("The OSSM refused the key: connect again");
      return false;
    }
    if (opcode != 0x2 || len < (int)TAG) return false;
    uint8_t n[12];
    nonce(received++, n);
    unsigned long long plainLen = 0;
    if (crypto_aead_chacha20poly1305_ietf_decrypt(buffer.get(), &plainLen, nullptr, buffer.get(), len, nullptr, 0, n, receiveKey) != 0) return false;
    buffer[plainLen] = 0;
    const char *text = (const char *)buffer.get();
    // 100 per second: only the numbers that are needed now
    if (strncmp(text, "{\"type\":\"motion\"", 16) == 0) {
      const char *at = watchPosition ? strstr(text, "\"position\":") : nullptr;
      if (at) position = strtof(at + 11, nullptr);
      if (torqueOn) feel(text);
      return true;
    }
    handle(text);
    return true;
  }

  // How much the rod is held back, for the screen
  void feel(const char *text) {
    const char *commanded = strstr(text, "\"position\":"), *measured = strstr(text, "\"measured\":");
    if (!commanded || !measured) return;  // not every sample has one
    const char *given = strstr(measured, "\"resistance\":");
    int percent = given ? meter.given(strtof(given + 13, nullptr), millis())
                        : meter.add(strtof(commanded + 11, nullptr), strtof(measured + 11, nullptr), errorMm);
    portENTER_CRITICAL(&lock);
    view.resistance = percent;
    portEXIT_CRITICAL(&lock);
  }

  void handle(const char *text) {
    static const char *const TYPES[] = {"hello", "state", "status", "auth", "torque", "tracking", "control", "update", "limits", "error"};
    // Reuse the field mask for all non-motion frames in this session.
    if (!filter.size()) {
      for (const char *name : {"type", "ok", "reason", "state", "control", "tracking", "engine", "speed", "motor", "fault", "firmware",
                             "maxVelocity", "minPosition", "token", "depth", "stroke"}) filter[name] = true;
      if (filter.overflowed()) { filter.clear(); return; }
    }
    JsonDocument doc;
    if (deserializeJson(doc, text, DeserializationOption::Filter(filter)) != DeserializationError::Ok) return;
    const char *type = doc["type"] | "";
    bool mine = false;
    for (const char *name : TYPES) mine = mine || strcmp(type, name) == 0;
    if (!mine) return;

    if (doc["minPosition"].is<float>()) minPosition = doc["minPosition"];
    if (strcmp(type, "hello") == 0) {
      maxVelocity = doc["maxVelocity"] | 600.0f;
      if (maxVelocity < 1) maxVelocity = 600;
      JsonVariantConst fw = doc["firmware"];
      portENTER_CRITICAL(&lock);
      strlcpy(view.version, fw["version"] | "", sizeof(view.version));
      strlcpy(view.board, fw["variant"] | "", sizeof(view.board));
      view.updatable = fw["update"] | false;
      view.capacity = fw["capacity"] | 0;
      portEXIT_CRITICAL(&lock);
    } else if (strcmp(type, "state") == 0) {
      strlcpy(engine, doc["engine"] | "", sizeof(engine));
      speed = doc["speed"] | 0.0f;
      JsonVariantConst t = doc["tracking"];
      // `on` came with 2.4.0, where Torque is a switch for every pattern
      if (!t["on"].is<bool>()) {
        setPhase(TorquePhase::Unsupported);
        return;
      }
      TorqueProfile now = {t["give"] | -1, t["hold"] | -1, t["attempts"] | -1, t["gspeed"] | -1, t["rspeed"] | -1,
                           t["rforce"] | "", t["after"] | "", t["creep"] | -1, t["detect"] | -1};
      int profile = -1;
      for (int i = 0; i < TORQUE_PROFILE_COUNT; i++) if (torqueProfileEquals(now, TORQUE_PROFILES[i])) profile = i;
      errorMm = t["error"] | 6.0f;
      const char *step = t["phase"] | "";
      if (!t["on"].as<bool>()) meter.reset();
      portENTER_CRITICAL(&lock);
      if (!t["on"].as<bool>()) view.resistance = -1;
      view.step = !strcmp(step, "give") ? TorqueStep::Give : !strcmp(step, "hold") ? TorqueStep::Hold
                  : !strcmp(step, "retry") ? TorqueStep::Retry : TorqueStep::Push;
      view.attempt = t["attempt"] | 0;
      view.attempts = t["attempts"] | 0;
      view.shorter = t["limit"].is<float>();
      view.known = true;
      view.on = torqueOn = t["on"];
      view.playing = strcmp(engine, "playing") == 0 || strcmp(engine, "homing") == 0;
      view.force = t["output"] | 100;
      view.profile = profile;
      if (view.phase != TorquePhase::Busy) view.phase = TorquePhase::Ready;
      portEXIT_CRITICAL(&lock);
      known = true;
    } else if (strcmp(type, "status") == 0) {
      strlcpy(motor, doc["motor"] | "", sizeof(motor));
      bool other = strcmp(doc["control"] | "", "other") == 0;
      portENTER_CRITICAL(&lock);
      view.motorOff = strcmp(motor, "disabled") == 0;
      strlcpy(view.fault, doc["fault"] | "", sizeof(view.fault));
      portEXIT_CRITICAL(&lock);
      if (known) setPhase(other ? TorquePhase::Busy : TorquePhase::Ready);
    } else if (strcmp(type, "limits") == 0 && !doc["ok"].is<bool>()) {
      static const char *const NAMES[] = {"speed", "depth", "stroke"};
      portENTER_CRITICAL(&lock);
      for (int i = 0; i < 3; i++) {
        const float part = doc[NAMES[i]] | -1.0f;
        view.limits[i] = part < 0 || part > 1 ? -1 : (int)lroundf(part * 100);
      }
      portEXIT_CRITICAL(&lock);
    } else {
      if (strcmp(type, "control") == 0) controlling = false;
      strlcpy(replyType, type, sizeof(replyType));
      replyOk = doc["ok"] | false;
      strlcpy(replyReason, doc["reason"] | "", sizeof(replyReason));
      strlcpy(token, doc["token"] | "", sizeof(token));
    }
  }

  // Sends `text` and waits for the answer of this type
  bool ask(const char *text, const char *type) {
    replyType[0] = '\0';
    if (!send(text)) return false;
    unsigned long start = millis();
    while (strcmp(replyType, type) != 0) {
      if (strcmp(replyType, "error") == 0) return true;
      if (millis() - start > REPLY_MS || !pump()) return false;
    }
    return true;
  }

  // Reads messages until `done`; false when that takes longer
  template <typename F>
  bool until(F done, unsigned long ms) {
    unsigned long start = millis(), lastPing = start;
    while (!done()) {
      if (millis() - start > ms || !pump()) return false;
      if (millis() - lastPing > 700) {
        lastPing = millis();
        if (!send("{\"type\":\"ping\"}")) return false;
      }
    }
    return true;
  }

  bool engineIs(const char *name) const { return strcmp(engine, name) == 0; }

  // Takes control. `*ended`: the connection is gone. The OSSM knows by the
  // address that this is a part of the remote, which may operate it already.
  // Never from someone else: taking over is asked at START.
  bool takeControl(bool *ended) {
    uint8_t mac[6];
    WiFi.macAddress(mac);
    char text[128];
    snprintf(text, sizeof(text), "{\"type\":\"auth\",\"client\":\"m5\",\"remote\":\"%02x%02x%02x%02x%02x%02x\",\"take\":false,\"code\":\"%s\"}",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], code);
    *ended = !ask(text, "auth");
    if (*ended) {
      say("No answer from the OSSM: nothing changed");
      return false;
    }
    if (!replyOk) {
      const bool moving = strcmp(replyReason, "moving") == 0;
      const bool busy = moving || strcmp(replyReason, "busy") == 0;
      say(moving ? "The OSSM did not stand still in time" : busy ? "Someone else controls the OSSM" : "Wrong control code: connect again");
      *ended = !busy;
      return false;
    }
    controlling = true;
    return true;
  }

  // Only this leaves a running pattern as it is
  bool giveBack() {
    if (ask("{\"type\":\"release\"}", "control")) return true;
    say("Connection lost: the OSSM may have paused");
    return false;
  }

  // Changes one thing. When the connection fails in between, the OSSM pauses
  // by itself. False: ended.
  bool change(const Request &request) {
    bool ended;
    if (request.change == Change::PullOut) {
      bool alive = pullOut();
      watchPosition = false;
      portENTER_CRITICAL(&lock);
      view.pulling = false;
      portEXIT_CRITICAL(&lock);
      return alive;
    }
    if (request.change == Change::Install) {
      image.error = install();
      xSemaphoreGive(installed);
      return false;  // it restarts; and after a failure a new connection is cleanest
    }
    if (!takeControl(&ended)) return !ended;
    char text[224];
    const char *type = "tracking";
    if (request.change == Change::Limit) return raiseLimit(request.value >> 8, request.value & 0xFF);
    if (request.change == Change::Torque) {
      type = "torque";
      snprintf(text, sizeof(text), "{\"type\":\"torque\",\"on\":%s}", request.value ? "true" : "false");
    } else if (request.change == Change::Force) {
      snprintf(text, sizeof(text), "{\"type\":\"tracking\",\"output\":%d}", request.value);
    } else {
      const TorqueProfile &p = TORQUE_PROFILES[request.value];
      snprintf(text, sizeof(text),
               "{\"type\":\"tracking\",\"give\":%d,\"hold\":%d,\"attempts\":%d,\"gspeed\":%d,\"rspeed\":%d,\"rforce\":\"%s\",\"after\":\"%s\",\"creep\":%d,\"detect\":%d}",
               p.give, p.hold, p.attempts, p.gspeed, p.rspeed, p.rforce, p.after, p.creep, p.detect);
    }
    if (!ask(text, type)) {
      say("Connection lost: the OSSM may have paused");
      return false;
    }
    bool ok = replyOk;
    if (!giveBack()) return false;
    if (!ok) say("The OSSM refused this");
    return true;
  }

  // In control already
  bool raiseLimit(int which, int percent) {
    static const char *const NAMES[] = {"speed", "depth", "stroke"};
    char text[64];
    snprintf(text, sizeof(text), "{\"type\":\"limits\",\"%s\":%d.%02d}", NAMES[which], percent / 100, percent % 100);
    if (!ask(text, "limits")) {
      say("Connection lost: the limit may not be changed");
      return false;
    }
    const bool ok = replyOk;
    char reason[sizeof(replyReason)];
    strlcpy(reason, replyReason, sizeof(reason));
    if (!giveBack()) return false;
    if (!ok) {
      say(!strcmp(reason, "moving") ? "Not raised: the OSSM still moves" : !strcmp(reason, "store_failed")
          ? "Raised, but only until it restarts" : "The OSSM did not raise the limit");
    }
    return true;
  }

  bool switchTorque(bool on) {
    if (!ask(on ? "{\"type\":\"torque\",\"on\":true}" : "{\"type\":\"torque\",\"on\":false}", "torque")) return false;
    return until([&] { return torqueOn == on; }, 1500);
  }

  // A paused OSSM keeps its last target, and any way to go on first finishes
  // that stroke, inward too. Except when Torque was switched while it was
  // paused: then the pattern starts over on `resume` (docs of the firmware),
  // here with depth and stroke 0, so its first move goes straight out. Torque
  // is switched back right after. Checked against the firmware's own motion
  // code for every pattern: test/pull_out.rs.
  bool pullOut() {
    bool ended;
    if (!takeControl(&ended)) return !ended;
    // The STOP before this must have arrived. Nothing moves without it.
    if (!until([&] { return engineIs("paused"); }, 1500)) {
      say("Not pulled out: the OSSM is not paused");
      return giveBack();
    }
    const bool torque = torqueOn;
    const float before = speed;
    char text[96];
    snprintf(text, sizeof(text), "{\"type\":\"set\",\"speed\":%.3f,\"depth\":0,\"stroke\":0}", min(1.0f, PULL_OUT_MM_S / maxVelocity));
    if (!send(text) || !switchTorque(!torque)) {
      say("Not pulled out: no answer");
      return false;  // ends in a pause
    }
    unsigned long start = millis();
    until([&] { return millis() - start > 150; }, 400);
    bool moved = !cancelPullOut && engineIs("paused") && send("{\"type\":\"resume\"}") &&
                 until([&] { return engineIs("playing"); }, 1500);
    if (moved) {
      start = millis();
      until([&] { return millis() - start > 100; }, 400);
    }
    if (!switchTorque(torque)) {
      say("Connection lost: check Torque");
      return false;
    }
    bool out = false;
    if (moved) {
      position = 1e9;
      watchPosition = true;
      until([&] { return cancelPullOut || !engineIs("playing") || position <= minPosition + 1; }, PULL_OUT_MS);
      out = position <= minPosition + 1;
      if (!send("{\"type\":\"pause\"}") || !until([&] { return !engineIs("playing"); }, 1500)) {
        say("Connection lost: the OSSM may have paused");
        return false;
      }
    }
    snprintf(text, sizeof(text), "{\"type\":\"set\",\"speed\":%.3f}", before);
    if (!send(text) || !giveBack()) return false;
    say(out ? "Pulled out" : cancelPullOut ? "Stopped" : "Not all the way out: check the OSSM");
    return true;
  }

  // An error for the user, or null
  const char *install() {
    static char refused[64];
    bool ended;
    // Never from under a running pattern, whoever started it
    if (engineIs("playing") || engineIs("homing")) return "Stop the OSSM first";
    if (!takeControl(&ended)) return "Someone else controls the OSSM, or the code is wrong";
    if (engineIs("playing") || engineIs("homing")) {
      giveBack();
      return "Stop the OSSM first";
    }
    if (!send("{\"type\":\"stop\"}") || !until([&] { return strcmp(motor, "disabled") == 0; }, 15000)) return "The motor did not switch off";
    char text[160];
    snprintf(text, sizeof(text), "{\"type\":\"update\",\"size\":%u,\"sha256\":\"%s\"}", (unsigned)image.size, image.sha256);
    if (!ask(text, "update") || !replyOk || strlen(token) != 32) {
      snprintf(refused, sizeof(refused), "The OSSM refused: %s", replyReason[0] ? replyReason : "no answer");
      giveBack();
      return refused;
    }
    WiFiClient upload;
    upload.setTimeout(3);
    if (!upload.connect(client.remoteIP(), client.remotePort(), CONNECT_MS)) return "The OSSM did not answer";
    upload.print(String("POST /update?token=") + token + " HTTP/1.1\r\nHost: ossm\r\nContent-Type: application/octet-stream\r\nContent-Length: " +
                 image.size + "\r\nConnection: close\r\n\r\n");
    unsigned long lastSent = millis(), lastPing = millis();
    size_t done = 0;
    char answer[256] = "";
    size_t answered = 0;
    // The answer comes after the last part, or earlier when it refuses
    while (millis() - lastSent < 30000) {
      while (upload.available() > 0 && answered + 1 < sizeof(answer)) answer[answered++] = (char)upload.read();
      answer[answered] = '\0';
      if (strstr(answer, "\"ok\":") || answered + 1 >= sizeof(answer) || (!upload.connected() && upload.available() == 0)) break;
      if (done < image.size) {
        size_t n = upload.write(image.data + done, min((size_t)1024, image.size - done));
        if (n > 0) {
          done += n;
          lastSent = millis();
          *image.progress = (int)(100ULL * done / image.size);
        }
      }
      // Keep control: the OSSM reads this between two parts
      if (client.connected() && millis() - lastPing > 700) {
        lastPing = millis();
        send("{\"type\":\"ping\"}");
      }
      while (client.connected() && client.available() >= 2 && pump()) {}
      vTaskDelay(1);
    }
    upload.stop();
    if (strstr(answer, " 200 ") && strstr(answer, "\"ok\":true")) return nullptr;
    const char *reason = strstr(answer, "\"reason\":\"");
    if (reason) snprintf(refused, sizeof(refused), "The OSSM refused: %.*s", (int)strcspn(reason + 10, "\""), reason + 10);
    else snprintf(refused, sizeof(refused), "Connection lost: check the version of the OSSM");
    return refused;
  }
};

static bool findOssm(char *out, size_t size) {
  static bool started = false;
  if (!started) started = MDNS.begin("ossm-m5-remote");
  if (!started) return false;
  IPAddress ip = MDNS.queryHost("ossm", 2000);
  if ((uint32_t)ip == 0) return false;
  strlcpy(out, ip.toString().c_str(), size);
  return true;
}

// A request that no connection carried out
static void dropped(const Request &request) {
  if (request.change == Change::Install) {
    image.error = "The OSSM is not connected";
    xSemaphoreGive(installed);
  } else if (request.change == Change::PullOut) {
    portENTER_CRITICAL(&lock);
    view.pulling = false;
    portEXIT_CRITICAL(&lock);
    say("Not pulled out: no connection");
  }
}

static void wsTask(void *) {
  for (;;) {
    char host[16], key[44], code[7];
    bool access = ossmLinkAccess(host, sizeof(host), key, sizeof(key), code, sizeof(code));
    if (!access) setPhase(TorquePhase::NotPaired);
    else if (!online()) setPhase(TorquePhase::NoWifi);
    else if (!wanted) setPhase(TorquePhase::Connecting);
    if (!access || !wanted || !online()) {
      Request left;
      while (xQueueReceive(requests, &left, 0) == pdTRUE) dropped(left);
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }
    std::unique_ptr<Session> session(new (std::nothrow) Session());
    bool reached = session && host[0] && session->run(host, key, code);
    if (!reached && session && wanted) {
      // Another address than last time, or none known yet
      session.reset(new (std::nothrow) Session());
      if (session && findOssm(host, sizeof(host))) reached = session->run(host, key, code);
    }
    session.reset();
    Request left;
    while (xQueueReceive(requests, &left, 0) == pdTRUE) dropped(left);
    TorqueView now;
    ossmWsView(&now);
    if (wanted && now.phase != TorquePhase::Unsupported) setPhase(reached ? TorquePhase::Connecting : TorquePhase::Failed);
    for (unsigned long start = millis(); wanted && millis() - start < RETRY_MS;) vTaskDelay(pdMS_TO_TICKS(50));
  }
}

void ossmWsBegin() {
  if (sodium_init() < 0) return;
  requests = xQueueCreate(4, sizeof(Request));
  installed = xSemaphoreCreateBinary();
  xTaskCreatePinnedToCore(wsTask, "ossmWs", 8192, nullptr, 1, nullptr, 0);
}

void ossmWsWant(bool value) { wanted = value; }

static void enqueue(Change change, int value) {
  Request request = {change, value};
  if (requests) xQueueSend(requests, &request, 0);
}

void ossmWsTorque(bool on) { enqueue(Change::Torque, on); }
void ossmWsForce(int percent) {
  if (percent >= 1 && percent <= 100) enqueue(Change::Force, percent);
}
void ossmWsRaiseLimit(int which, int percent) {
  if (which >= 0 && which < 3 && percent >= 10 && percent <= 100) enqueue(Change::Limit, which << 8 | percent);
}
void ossmWsProfile(int index) {
  if (index >= 0 && index < TORQUE_PROFILE_COUNT) enqueue(Change::Profile, index);
}

bool ossmWsCanPullOut() {
  portENTER_CRITICAL(&lock);
  bool can = view.phase == TorquePhase::Ready && view.known && !view.pulling;
  portEXIT_CRITICAL(&lock);
  return can;
}

void ossmWsPullOut() {
  if (!ossmWsCanPullOut()) return;
  cancelPullOut = false;
  portENTER_CRITICAL(&lock);
  view.pulling = true;
  portEXIT_CRITICAL(&lock);
  enqueue(Change::PullOut, 0);
}

void ossmWsCancelPullOut() { cancelPullOut = true; }

bool ossmWsMotorOff() {
  cancelPullOut = true;
  portENTER_CRITICAL(&lock);
  bool can = view.phase == TorquePhase::Ready || view.phase == TorquePhase::Busy;
  portEXIT_CRITICAL(&lock);
  if (can) motorOffAt = momentNow();
  return can;
}

const char *ossmWsInstall(const uint8_t *data, size_t size, const char *sha256, volatile int *progress) {
  if (!requests) return "Not enough memory";
  image = {data, size, sha256, progress, nullptr};
  xSemaphoreTake(installed, 0);
  enqueue(Change::Install, 0);
  xSemaphoreTake(installed, portMAX_DELAY);
  return image.error;
}
