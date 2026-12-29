#pragma once

// What the remote reads from and writes to the OSSM's Bluetooth service
// (ble-remote in the ossm-rs firmware). No Arduino code here, so test/ checks
// it on a computer.

#include <stddef.h>
#include <stdint.h>
#include <string>

// The OSSM's Bluetooth service and the characteristics the remote uses
#define OSSM_SERVICE_UUID "522b443a-4f53-534d-0001-420badbabe69"
#define OSSM_PATTERN_LIST_UUID "522b443a-4f53-534d-3000-420badbabe69"  // read: JSON
#define OSSM_PATTERN_NAMES_UUID "522b443a-4f53-534d-3020-420badbabe69" // read: one name per line
#define OSSM_WIFI_CONFIG_UUID "522b443a-4f53-534d-4000-420badbabe69"   // write, encrypted
#define OSSM_WIFI_STATUS_UUID "522b443a-4f53-534d-4010-420badbabe69"   // read: text
#define OSSM_CONTROL_CODE_UUID "522b443a-4f53-534d-4020-420badbabe69"  // read, encrypted
#define OSSM_ACCESS_KEY_UUID "522b443a-4f53-534d-4030-420badbabe69"    // read, encrypted

// The OSSM's address for the viewer while its IP address is unknown (mDNS)
#define OSSM_LINK_HOSTNAME "ossm.local"

// The names from the OSSM's pattern list JSON, [{"name":"Simple Stroke","idx":0},...],
// separated by '\n' (an LVGL roller's options), in the OSSM's order: the
// position is the index to select a pattern with. Stops at a name that does
// not fit. Empty if there is none.
void ossmParsePatterns(const std::string &json, char *out, size_t size);

// The same from the compact list of newer firmware: one name per line, ended
// by a newline. The JSON has no room for more than 18 patterns. False, and
// nothing written, when it is incomplete or does not fit: use the JSON then.
bool ossmParsePatternNames(const std::string &text, char *out, size_t size);

// The WiFi settings payload: [version 1][mode][ssid_len][ssid][password_len][password],
// mode 0 = direct (no WiFi), 1 = home WiFi. 0 if the SSID is empty or longer
// than 32 bytes, the password longer than 64, or `size` too small.
size_t ossmWifiPayload(bool home, const char *ssid, const char *password, uint8_t *out, size_t size);

// Largest payload
#define OSSM_WIFI_PAYLOAD_MAX (4 + 32 + 64)

// The OSSM's WiFi status ("direct", "home:connecting", "home:unavailable",
// "home:<ip>") for the UI, e.g. "OSSM: direct"
void ossmStatusText(const std::string &status, char *out, size_t size);

bool ossmStatusIsHome(const std::string &status);
bool ossmNeedsWifiWrite(const std::string &status, bool home, bool changed);
// The IP address in "home:<ip>", else empty
std::string ossmStatusAddress(const std::string &status);

// The viewer address with the access key and the control code, e.g.
// "http://192.168.1.42/#key=<43 characters>&code=123456"; `host` empty uses
// OSSM_LINK_HOSTNAME, an empty key or code is left out. False if it does not fit.
bool ossmViewerUrl(const std::string &host, const std::string &key, const std::string &code, char *out,
                   size_t size);
