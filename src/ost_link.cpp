#include "ost_link.h"

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>

#include "home_wifi.h"
#include "ost_json.h"
#include "moment.h"

static const int CONNECT_MS = 2500;
static const unsigned long QUIET_MS = 35000;  // OST sends a ping every 15 s
static const unsigned long RETRY_MS = 3000;
static const unsigned long MESSAGE_MS = 6000;

struct Request {
  char action[16];
  char name[64];
  int percent;  // for "limits", whose name is the limit
};

static char host[16] = "";
static int port = 0;
static char token[64] = "";
static volatile uint32_t pairedAs = 0;  // changes with another token

static TaskHandle_t task = nullptr;
static QueueHandle_t requests = nullptr;
static volatile bool wanted = false;
static volatile OstPhase phase = OstPhase::NotPaired;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static OstState shared;
static bool changed = false;
static char message[64] = "";
static volatile unsigned long messageAt = 0;

bool ostPaired() { return token[0] != '\0'; }
OstPhase ostPhase() { return phase; }

const char *ostMessage() {
  static char copy[sizeof(message)];
  if (messageAt == 0 || millis() - messageAt > MESSAGE_MS) return "";
  portENTER_CRITICAL(&lock);
  strlcpy(copy, message, sizeof(copy));
  portEXIT_CRITICAL(&lock);
  return copy;
}

static void say(const char *text) {
  char plain[sizeof(message)];
  ostPlainText(text, plain, sizeof(plain));
  portENTER_CRITICAL(&lock);
  strlcpy(message, plain, sizeof(message));
  portEXIT_CRITICAL(&lock);
  messageAt = text[0] ? momentNow() : 0;
}

bool ostTake(OstState *state) {
  portENTER_CRITICAL(&lock);
  bool news = changed;
  if (news) *state = shared;
  changed = false;
  portEXIT_CRITICAL(&lock);
  return news;
}

static void share(const OstState &state) {
  portENTER_CRITICAL(&lock);
  shared = state;
  changed = true;
  portEXIT_CRITICAL(&lock);
}

static bool online() { return homeWifiInUse() && WiFi.status() == WL_CONNECTED; }

// Reads the connection in blocks. Arduino's own Stream functions do not let
// other tasks run while they wait, and then the watchdog restarts the remote.
class Reader {
 public:
  explicit Reader(WiFiClient &c) : client(c) {}

  bool waiting() { return at < len || client.available() > 0; }

  // The next byte; -1 when nothing came for READ_MS or the connection ended.
  // Also what ArduinoJson reads with.
  int read() {
    unsigned long start = millis();
    while (at >= len) {
      int n = client.available() > 0 ? client.read(block, sizeof(block)) : 0;
      if (n > 0) {
        at = 0;
        len = n;
      } else if (!client.connected() || millis() - start > READ_MS) {
        return -1;
      } else {
        vTaskDelay(1);
      }
    }
    return block[at++];
  }

  size_t readBytes(char *out, size_t size) {
    size_t n = 0;
    for (int c; n < size && (c = read()) >= 0;) out[n++] = (char)c;
    return n;
  }

  // One line without its end; a longer one is cut off. False: ended before that.
  bool line(char *out, size_t size) {
    size_t n = 0;
    for (;;) {
      int c = read();
      if (c < 0) return false;
      if (c == '\n') break;
      if (c != '\r' && n + 1 < size) out[n++] = (char)c;
    }
    out[n] = '\0';
    return true;
  }

 private:
  static const unsigned long READ_MS = 3000;
  WiFiClient &client;
  uint8_t block[512];
  int at = 0, len = 0;
};

// Reads "HTTP/1.x <status>" and skips the headers; 0 without an answer
static int readHead(Reader &reader) {
  char line[32];
  if (!reader.line(line, sizeof(line)) || strncmp(line, "HTTP/1.", 7) != 0) return 0;
  int status = atoi(line + 8);
  while (line[0]) if (!reader.line(line, sizeof(line))) return 0;
  return status;
}

// HTTP/1.0, so the answer is not sent in chunks. The token goes in a header
// and never in the address.
static int post(const char *toHost, int toPort, const char *access, const char *path, const JsonDocument &body, JsonDocument &answer) {
  WiFiClient client;
  client.setTimeout(3);
  if (!client.connect(toHost, toPort, CONNECT_MS)) return 0;
  client.setNoDelay(true);
  String text;
  serializeJson(body, text);
  String request = String("POST /api/") + path + " HTTP/1.0\r\nHost: " + toHost + "\r\nContent-Type: application/json\r\n";
  if (access[0]) request += String("X-Token: ") + access + "\r\n";
  request += String("Content-Length: ") + text.length() + "\r\n\r\n" + text;
  client.print(request);
  Reader reader(client);
  int status = readHead(reader);
  if (status != 0) deserializeJson(answer, reader);
  client.stop();
  return status;
}

const char *ostPair(const OstLink &link) {
  if (!online()) return "The remote is not on the home WiFi";
  JsonDocument body, answer;
  body["code"] = link.code;
  body["name"] = "M5 Remote";
  int status = post(link.host, link.port, "", "pair", body, answer);
  if (status == 0) return "OST did not answer. Is it running, and on this network?";
  const char *secret = answer["token"] | "";
  const char *role = answer["role"] | "";
  if (status != 200 || !secret[0] || strlen(secret) >= sizeof(token)) return "This link no longer works. Show a new QR code in OST and copy its link";
  if (strcmp(role, "tv") == 0) return "This link only shows the TV screen. Choose 'Phone or tablet' in OST";
  portENTER_CRITICAL(&lock);
  strlcpy(host, link.host, sizeof(host));
  port = link.port;
  strlcpy(token, secret, sizeof(token));
  portEXIT_CRITICAL(&lock);
  Preferences prefs;
  prefs.begin("ost", false);
  prefs.putString("host", host);
  prefs.putInt("port", port);
  prefs.putString("token", token);
  prefs.end();
  pairedAs = pairedAs + 1;
  phase = OstPhase::Off;
  return nullptr;
}

static void carryOut(const Request &request) {
  JsonDocument body, answer;
  body.to<JsonObject>();
  if (strcmp(request.action, "limits") == 0) body[request.name] = request.percent / 100.0;
  else if (request.name[0]) body["name"] = request.name;
  int status = post(host, port, token, request.action, body, answer);
  if (status == 200) {
    say("");
    return;
  }
  bool stop = strcmp(request.action, "stop") == 0;
  if (status == 0) say(stop ? "STOP did not reach OST" : "OST did not answer");
  else if (status == 401) phase = OstPhase::Denied;
  else say(answer["error"] | "OST refused this");
}

static void carryOutAll() {
  Request request;
  while (xQueueReceive(requests, &request, 0) == pdTRUE) carryOut(request);
}

// The live view: "event: snapshot", "data: {...}", an empty line
static void follow() {
  uint32_t me = pairedAs;
  phase = OstPhase::Connecting;
  WiFiClient client;
  client.setTimeout(3);
  if (!client.connect(host, port, CONNECT_MS)) return;
  client.print(String("GET /events HTTP/1.0\r\nHost: ") + host + "\r\nX-Token: " + token + "\r\n\r\n");
  Reader reader(client);
  int status = readHead(reader);
  if (status == 401) {
    phase = OstPhase::Denied;
    return;
  }
  if (status != 200) return;

  char event[16] = "";
  unsigned long lastData = millis();
  while (wanted && me == pairedAs && online()) {
    carryOutAll();
    if (phase == OstPhase::Denied) return;
    if (!reader.waiting()) {
      if (!client.connected() || millis() - lastData > QUIET_MS) return;
      vTaskDelay(pdMS_TO_TICKS(10));
      continue;
    }
    lastData = millis();
    // "event: <name>", "data: <JSON>", or an empty line after them
    char name[8];
    size_t len = 0;
    int c;
    while ((c = reader.read()) >= 0 && c != ':' && c != '\n') if (len + 1 < sizeof(name)) name[len++] = (char)c;
    name[len] = '\0';
    if (c < 0) return;
    if (c == '\n') continue;
    if (strcmp(name, "data") == 0 && strcmp(event, "snapshot") == 0) {
      JsonDocument doc;
      if (deserializeJson(doc, reader, DeserializationOption::Filter(ostFilter())) != DeserializationError::Ok) return;
      static OstState state;  // too large for this task's stack
      if (ostRead(doc, &state)) {
        share(state);
        phase = OstPhase::Connected;
      }
    }
    char rest[17];
    if (!reader.line(rest, sizeof(rest))) return;
    if (strcmp(name, "event") == 0) strlcpy(event, rest + strspn(rest, " "), sizeof(event));
  }
}

static void ostTask(void *) {
  for (;;) {
    if (!ostPaired()) phase = OstPhase::NotPaired;
    else if (!online()) phase = OstPhase::NoWifi;
    else if (phase == OstPhase::Denied) carryOutAll();
    else if (wanted) {
      follow();
      if (phase == OstPhase::Connected) phase = OstPhase::Connecting;
      share(OstState());
    } else {
      phase = OstPhase::Off;
    }
    // An action may come while the view is down, above all STOP
    Request request;
    if (xQueueReceive(requests, &request, pdMS_TO_TICKS(wanted ? RETRY_MS : 200)) == pdTRUE) {
      if (ostPaired() && online()) carryOut(request);
      else say("Not connected to OST");
    }
  }
}

void ostBegin() {
  Preferences prefs;
  prefs.begin("ost", true);
  strlcpy(host, prefs.getString("host", "").c_str(), sizeof(host));
  port = prefs.getInt("port", 0);
  strlcpy(token, prefs.getString("token", "").c_str(), sizeof(token));
  prefs.end();
  phase = ostPaired() ? OstPhase::Off : OstPhase::NotPaired;
  requests = xQueueCreate(4, sizeof(Request));
  xTaskCreatePinnedToCore(ostTask, "ost", 8192, nullptr, 1, &task, 0);
}

void ostWant(bool value) { wanted = value; }

void ostSendLimit(int limit, int percent) {
  Request request = {};
  strlcpy(request.action, "limits", sizeof(request.action));
  strlcpy(request.name, ostLimitKey(limit), sizeof(request.name));
  request.percent = percent;
  if (xQueueSend(requests, &request, 0) != pdTRUE) say("OST is busy, try again");
}

void ostSend(const char *action, const char *name) {
  Request request = {};
  strlcpy(request.action, action, sizeof(request.action));
  if (name) strlcpy(request.name, name, sizeof(request.name));
  if (strcmp(action, "stop") == 0 || strcmp(action, "pause") == 0) {
    // Nothing that waits may start it again after this
    xQueueReset(requests);
    xQueueSendToFront(requests, &request, 0);
  } else if (xQueueSend(requests, &request, 0) != pdTRUE) {
    say("OST is busy, try again");
  }
}
