#include "ost_state.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ost_json.h"

static void copyText(char *out, size_t size, const char *text) { snprintf(out, size, "%s", text ? text : ""); }

void ostPlainText(const char *text, char *out, size_t size) {
  // U+00C0-U+00FF without their accents
  static const char LATIN[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
  size_t len = 0;
  const uint8_t *c = (const uint8_t *)text;
  while (*c && len + 1 < size) {
    if (*c >= 0x20 && *c < 0x7F) {
      out[len++] = (char)*c++;
    } else if (*c == 0xC3 && c[1] >= 0x80 && c[1] <= 0xBF) {
      out[len++] = LATIN[c[1] - 0x80];
      c += 2;
    } else {
      // Another sign: skip all of its bytes
      c++;
      while ((*c & 0xC0) == 0x80) c++;
    }
  }
  while (len > 0 && out[len - 1] == ' ') len--;
  out[len] = '\0';
  // What a removed sign leaves in front, e.g. of an emoji
  size_t skip = strspn(out, " ");
  if (skip > 0) memmove(out, out + skip, len - skip + 1);
}

const char *ostLimitKey(int limit) {
  static const char *const KEYS[OST_LIMITS] = {"maxSpeed", "maxDepth", "maxStroke", "minDepth"};
  return KEYS[limit];
}

int ostLimitClamp(const int *limits, int limit, int percent) {
  // As FIELDS in OST's public/limit-sliders.js
  int min = limit == OST_MIN_DEPTH ? 0 : limit == OST_MAX_DEPTH ? 10 : 5;
  int max = limit == OST_MIN_DEPTH ? 90 : 100;
  if (limit == OST_MIN_DEPTH && limits[OST_MAX_DEPTH] >= 0 && max >= limits[OST_MAX_DEPTH]) max = limits[OST_MAX_DEPTH] - 1;
  if (limit == OST_MAX_DEPTH && min <= limits[OST_MIN_DEPTH]) min = limits[OST_MIN_DEPTH] + 1;
  return percent < min ? min : percent > max ? max : percent;
}

const JsonDocument &ostFilter() {
  static JsonDocument filter;
  if (!filter.isNull()) return filter;
  filter["hold"]["text"] = true;
  filter["startupHoming"] = true;
  filter["depthPreview"]["stage"] = true;
  filter["stopState"] = true;
  JsonObject machine = filter["machine"].to<JsonObject>();
  machine["inControl"] = machine["homing"] = machine["motor"] = machine["engine"] = true;
  filter["toys"]["route"] = filter["toys"]["ready"] = true;
  JsonObject current = filter["current"].to<JsonObject>();
  current["name"] = current["remaining"] = true;
  filter["queue"][0]["id"] = true;
  filter["queueSeconds"] = true;
  filter["obs"]["canSwitch"] = filter["obs"]["scene"] = filter["obs"]["scenes"] = true;
  filter["voteReady"]["seconds"] = true;
  filter["vote"]["closed"] = true;
  filter["wheel"]["colors"] = true;
  filter["device"]["role"] = filter["device"]["limits"] = true;
  for (int i = 0; i < OST_LIMITS; i++) filter["limits"][ostLimitKey(i)] = true;
  return filter;
}

bool ostRead(const JsonDocument &doc, OstState *out) {
  *out = OstState();
  if (!doc["machine"].is<JsonObjectConst>() || !doc["queue"].is<JsonArrayConst>()) return false;
  out->valid = true;
  out->held = doc["hold"].is<JsonObjectConst>();
  ostPlainText(doc["hold"]["text"] | "", out->hold, sizeof(out->hold));
  out->homing = doc["startupHoming"] | false;
  out->depthPreview = doc["depthPreview"].is<JsonObjectConst>();
  const char *stop = doc["stopState"] | "";
  out->stopWaiting = strcmp(stop, "waiting") == 0;
  out->stopUnconfirmed = strcmp(stop, "unconfirmed") == 0;
  JsonVariantConst machine = doc["machine"];
  out->inControl = machine["inControl"] | false;
  out->homed = strcmp(machine["homing"] | "", "homed") == 0;
  out->motorOff = strcmp(machine["motor"] | "", "disabled") == 0;
  out->idle = strcmp(machine["engine"] | "", "idle") == 0;
  const char *route = doc["toys"]["route"] | "";
  out->toysOnly = strcmp(route, "toys") == 0;
  out->toysNeeded = strcmp(route, "both") == 0;
  out->toysReady = doc["toys"]["ready"] | false;
  out->moderator = strcmp(doc["device"]["role"] | "", "moderator") == 0;
  out->mayLimit = doc["device"]["limits"] | false;
  for (int i = 0; i < OST_LIMITS; i++) {
    JsonVariantConst value = doc["limits"][ostLimitKey(i)];
    if (value.is<float>()) out->limits[i] = (int)(value.as<float>() * 100 + 0.5f);
  }
  ostPlainText(doc["current"]["name"] | "", out->current, sizeof(out->current));
  // A name with only signs the remote cannot show is still a current action
  if (doc["current"].is<JsonObjectConst>() && !out->current[0]) copyText(out->current, sizeof(out->current), "Tip");
  out->remaining = doc["current"]["remaining"] | 0;
  if (out->remaining < 0) out->remaining = 0;
  out->queue = (int)doc["queue"].size();
  out->queueSeconds = doc["queueSeconds"] | 0;
  if (out->queueSeconds < 0) out->queueSeconds = 0;
  out->canSwitch = doc["obs"]["canSwitch"] | false;
  copyText(out->scene, sizeof(out->scene), doc["obs"]["scene"] | "");
  size_t len = 0;
  for (JsonVariantConst item : doc["obs"]["scenes"].as<JsonArrayConst>()) {
    const char *name = item | "";
    // Only names that can be sent back exactly
    size_t nameLen = strlen(name);
    if (nameLen == 0 || nameLen >= sizeof(out->scene) || strchr(name, '\n')) continue;
    if (len + nameLen + 2 > sizeof(out->scenes)) break;
    if (len > 0) out->scenes[len++] = '\n';
    memcpy(out->scenes + len, name, nameLen + 1);
    len += nameLen;
  }
  if (len == 0) out->canSwitch = false;
  out->voteReady = doc["voteReady"].is<JsonObjectConst>();
  out->voteOpen = doc["vote"].is<JsonObjectConst>() && !(doc["vote"]["closed"] | false);
  out->wheel = doc["wheel"].is<JsonObjectConst>();
  return true;
}

bool ostParse(const char *json, OstState *out) {
  JsonDocument doc;
  if (deserializeJson(doc, json, DeserializationOption::Filter(ostFilter())) != DeserializationError::Ok) return false;
  return ostRead(doc, out);
}

bool ostNeedsHoming(const OstState &s) { return !s.toysOnly && (!s.homed || s.motorOff || s.idle); }

bool ostCanStart(const OstState &s) {
  if (!s.held || s.depthPreview || s.homing) return false;
  if (s.toysOnly) return s.toysReady;
  if (s.stopWaiting || s.stopUnconfirmed) return false;
  return s.inControl && (!s.toysNeeded || s.toysReady);
}

int ostSceneIndex(const OstState &s) {
  size_t len = strlen(s.scene);
  int index = 0;
  for (const char *line = s.scenes; len > 0 && *line; index++) {
    const char *end = strchr(line, '\n');
    size_t lineLen = end ? (size_t)(end - line) : strlen(line);
    if (lineLen == len && memcmp(line, s.scene, len) == 0) return index;
    if (!end) break;
    line = end + 1;
  }
  return -1;
}

void ostSummary(const OstState &s, char *out, size_t size) {
  const char *text = "Active";
  if (s.stopWaiting) text = "STOP: waiting for the motor";
  else if (s.stopUnconfirmed) text = "STOP not confirmed: check the OSSM";
  else if (s.homing) text = "Homing";
  else if (s.held && !s.toysOnly && !s.inControl) text = "OST does not control the OSSM";
  else if (s.held) text = s.hold[0] ? s.hold : "Paused";
  if (s.queue > 0 && !s.stopUnconfirmed) {
    snprintf(out, size, "%s, %d waiting (%d:%02d)", text, s.queue, s.queueSeconds / 60, s.queueSeconds % 60);
  } else {
    snprintf(out, size, "%s", text);
  }
}

// ---- Links ----

static bool isBase64Url(char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
}

// The value after `name=` at the start or after one of "#&?"
static bool field(const char *text, const char *name, char *out, size_t size, size_t exact, bool digits) {
  size_t nameLen = strlen(name);
  for (const char *at = strstr(text, name); at; at = strstr(at + 1, name)) {
    if (at[nameLen] != '=' || (at != text && !strchr("#&? ", at[-1]))) continue;
    const char *value = at + nameLen + 1;
    size_t len = 0;
    while (digits ? (value[len] >= '0' && value[len] <= '9') : isBase64Url(value[len])) len++;
    if (len != exact || len >= size) return false;
    memcpy(out, value, len);
    out[len] = '\0';
    return true;
  }
  return false;
}

// Only an IPv4 address on a home network: the links are pasted by hand, and
// nothing outside may be reached with them
static size_t localHost(const char *text, char *out, size_t size) {
  int part[4], used = 0;
  if (sscanf(text, "%3d.%3d.%3d.%3d%n", &part[0], &part[1], &part[2], &part[3], &used) != 4) return 0;
  for (int value : part) if (value < 0 || value > 255) return 0;
  bool local = part[0] == 10 || (part[0] == 192 && part[1] == 168) || (part[0] == 172 && part[1] >= 16 && part[1] <= 31) ||
               (part[0] == 169 && part[1] == 254);
  if (!local) return 0;
  snprintf(out, size, "%d.%d.%d.%d", part[0], part[1], part[2], part[3]);
  return (size_t)used;
}

static const char *trimmed(const char *text) { return text + strspn(text, " \t\r\n"); }

bool ostParseLink(const char *text, OstLink *out) {
  text = trimmed(text);
  if (strncmp(text, "http://", 7) != 0) return false;
  text += 7;
  size_t used = localHost(text, out->host, sizeof(out->host));
  if (used == 0 || text[used] != ':') return false;
  char *end;
  long port = strtol(text + used + 1, &end, 10);
  if (port < 1 || port > 65535 || strncmp(end, "/pair.html#", 11) != 0) return false;
  out->port = (int)port;
  end += 11;
  size_t len = 0;
  while (isBase64Url(end[len])) len++;
  if (len < 8 || len >= sizeof(out->code) || *trimmed(end + len) != '\0') return false;
  memcpy(out->code, end, len);
  out->code[len] = '\0';
  return true;
}

bool ossmParseLink(const char *text, OssmAccess *out) {
  text = trimmed(text);
  out->host[0] = '\0';
  if (strncmp(text, "http://", 7) == 0) {
    const char *host = text + 7;
    size_t used = localHost(host, out->host, sizeof(out->host));
    if (used == 0) {
      if (strncmp(host, "ossm.local", 10) != 0) return false;
      used = 10;
    }
    if (host[used] != '/' && strncmp(host + used, ":80/", 4) != 0) return false;
  }
  return field(text, "key", out->key, sizeof(out->key), 43, false) && field(text, "code", out->code, sizeof(out->code), 6, true);
}
