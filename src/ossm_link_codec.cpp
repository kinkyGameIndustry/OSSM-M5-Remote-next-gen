#include "ossm_link_codec.h"

#include <stdio.h>
#include <string.h>

bool ossmParsePatternNames(const std::string &text, char *out, size_t size) {
  if (text.empty() || text.size() > size || text.back() != '\n' ||
      text.find_first_of("\r\0", 0, 2) != std::string::npos) return false;
  for (size_t start = 0; start < text.size();) {
    size_t end = text.find('\n', start);
    if (end == start || end - start >= 32) return false;
    start = end + 1;
  }
  memcpy(out, text.data(), text.size() - 1);
  out[text.size() - 1] = '\0';
  return true;
}

void ossmParsePatterns(const std::string &json, char *out, size_t size) {
  if (size == 0) return;
  out[0] = '\0';
  size_t len = 0;
  const std::string key = "\"name\":\"";
  for (size_t pos = json.find(key); pos != std::string::npos; pos = json.find(key, pos)) {
    pos += key.size();
    size_t end = json.find('"', pos);
    if (end == std::string::npos) break;
    std::string name = json.substr(pos, end - pos);
    // A '\n' would split a name into two roller entries and shift the indices
    if (name.empty() || name.find('\n') != std::string::npos) break;
    if (len + name.size() + 2 > size) break;
    if (len > 0) out[len++] = '\n';
    memcpy(out + len, name.c_str(), name.size());
    len += name.size();
    out[len] = '\0';
    pos = end;
  }
}

size_t ossmWifiPayload(bool home, const char *ssid, const char *password, uint8_t *out, size_t size) {
  size_t ssidLen = home ? strlen(ssid) : 0;
  size_t passwordLen = home ? strlen(password) : 0;
  if (home && (ssidLen == 0 || ssidLen > 32 || passwordLen > 64)) return 0;
  size_t needed = home ? 4 + ssidLen + passwordLen : 2;
  if (needed > size) return 0;

  size_t len = 0;
  out[len++] = 1;  // version
  out[len++] = home ? 1 : 0;
  if (home) {
    out[len++] = (uint8_t)ssidLen;
    memcpy(out + len, ssid, ssidLen);
    len += ssidLen;
    out[len++] = (uint8_t)passwordLen;
    memcpy(out + len, password, passwordLen);
    len += passwordLen;
  }
  return len;
}

bool ossmStatusIsHome(const std::string &status) { return status.rfind("home:", 0) == 0; }

bool ossmNeedsWifiWrite(const std::string &status, bool home, bool changed) {
  return home ? changed || !ossmStatusIsHome(status) || status == "home:unavailable"
              : ossmStatusIsHome(status);
}

std::string ossmStatusAddress(const std::string &status) {
  if (!ossmStatusIsHome(status) || status == "home:connecting" || status == "home:unavailable") return "";
  return status.substr(5);
}

void ossmStatusText(const std::string &status, char *out, size_t size) {
  std::string address = ossmStatusAddress(status);
  if (status == "direct") {
    snprintf(out, size, "OSSM: direct");
  } else if (status == "home:connecting") {
    snprintf(out, size, "OSSM: joining WiFi");
  } else if (status == "home:unavailable") {
    snprintf(out, size, "OSSM: no WiFi, direct");
  } else if (!address.empty()) {
    // The address on its own line, so it does not wrap in the middle
    snprintf(out, size, "OSSM:\n%s", address.c_str());
  } else if (status.empty()) {
    snprintf(out, size, "OSSM: no answer");
  } else {
    snprintf(out, size, "OSSM: %s", status.c_str());
  }
}

bool ossmViewerUrl(const std::string &host, const std::string &key, const std::string &code, char *out,
                   size_t size) {
  if (size == 0) return false;
  out[0] = '\0';
  std::string url = "http://" + (host.empty() ? std::string(OSSM_LINK_HOSTNAME) : host) + "/";
  const char *sep = "#";
  if (!key.empty()) {
    url += sep + std::string("key=") + key;
    sep = "&";
  }
  if (!code.empty()) url += sep + std::string("code=") + code;
  if (url.size() >= size) return false;
  memcpy(out, url.c_str(), url.size() + 1);
  return true;
}
