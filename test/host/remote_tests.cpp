// Host tests of the remote's link code (no M5Stack needed): the ESP-NOW packet
// and link state machine, the Bluetooth payloads, the pattern list and the
// fourth value's names. Run test/run.sh, which also checks them against the
// ossm-rs firmware's own code when it finds it.
//
//   remote_tests <out dir> <what the OSSM sends> [OSSM pattern names] [viewer expectations]
//                [OSSM pattern list JSON]
//
// The device link's tests are in device_link_tests.cpp; here the OSSMs without it.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "battery_full.h"
#include "power_hold.h"
#include "boot_tune.h"
#include "espnow_link.h"
#include "language.h"
#include "improv_packet.h"
#include "m5_protocol.h"
#include "ossm_firmware.h"
#include "ossm_link_codec.h"
#include "ost_state.h"
#include "resistance.h"
#include "self_stop.h"
#include "sensation.h"
#include "torque_profiles.h"
#include "update_image.h"

void espNowLinkResetForTest();
// device_link_tests.cpp
void testDeviceLink(const std::string &frames, const std::map<std::string, std::vector<uint8_t>> &ossm);
void testWifi();
void testApps();
void testStart();

int failures = 0;
int checks = 0;

#define CHECK(cond)                                                          \
  do {                                                                       \
    checks++;                                                                \
    if (!(cond)) {                                                           \
      failures++;                                                            \
      fprintf(stderr, "%s:%d: FAILED: %s\n", __FILE__, __LINE__, #cond);    \
    }                                                                        \
  } while (0)

#define CHECK_EQ_STR(a, b)                                                                     \
  do {                                                                                         \
    checks++;                                                                                  \
    std::string _a = (a), _b = (b);                                                            \
    if (_a != _b) {                                                                            \
      failures++;                                                                              \
      fprintf(stderr, "%s:%d: FAILED: \"%s\" != \"%s\"\n", __FILE__, __LINE__, _a.c_str(), _b.c_str()); \
    }                                                                                          \
  } while (0)

static std::string hex(const uint8_t *data, size_t len) {
  std::string out;
  char b[3];
  for (size_t i = 0; i < len; i++) {
    snprintf(b, sizeof(b), "%02x", data[i]);
    out += b;
  }
  return out;
}

static std::vector<uint8_t> unhex(const std::string &text) {
  std::vector<uint8_t> out;
  for (size_t i = 0; i + 1 < text.size(); i += 2) out.push_back((uint8_t)strtol(text.substr(i, 2).c_str(), nullptr, 16));
  return out;
}

static std::map<std::string, std::vector<uint8_t>> readVectors(const std::string &text) {
  std::map<std::string, std::vector<uint8_t>> out;
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') continue;
    size_t space = line.find(' ');
    out[line.substr(0, space)] = unhex(line.substr(space + 1));
  }
  return out;
}

static std::string readFile(const char *path) {
  std::ifstream in(path);
  std::stringstream text;
  text << in.rdbuf();
  return text.str();
}

static std::string packetHex(const struct_message &p) { return hex((const uint8_t *)&p, sizeof(p)); }

// ---- The packets the remote sends, written for the OSSM's test ----

static void writeRemoteVectors(const char *dir) {
  struct Named {
    const char *name;
    struct_message packet;
  };
  // What main.cpp sends for each user action (SendCommand / the heartbeat task)
  const Named packets[] = {
      {"search", m5HeartbeatPacket()},
      {"heartbeat", m5HeartbeatPacket()},
      {"speed_150", m5CommandPacket(CMD_SPEED, 150)},
      {"speed_600", m5CommandPacket(CMD_SPEED, 600)},
      {"depth_135", m5CommandPacket(CMD_DEPTH, 135)},
      {"stroke_90", m5CommandPacket(CMD_STROKE, 90)},
      {"sensation_-40", m5CommandPacket(CMD_SENSATION, -40)},
      {"sensation_100", m5CommandPacket(CMD_SENSATION, 100)},
      {"sensation_-100", m5CommandPacket(CMD_SENSATION, -100)},
      {"pattern_engine_14", m5CommandPacket(CMD_PATTERN_ENGINE, 14)},
      {"pattern_engine_7", m5CommandPacket(CMD_PATTERN_ENGINE, 7)},
      {"pattern_legacy_2", m5CommandPacket(CMD_PATTERN, 2)},
      {"on", m5CommandPacket(CMD_ON, 0)},
      {"off", m5CommandPacket(CMD_OFF, 0)},
      {"setup_depth", m5CommandPacket(CMD_SETUP_D_I, 0)},
  };
  std::string path = std::string(dir) + "/remote_to_ossm.txt";
  FILE *f = fopen(path.c_str(), "w");
  fprintf(f, "# What the M5 remote sends (OSSM-M5-Remote test/host/remote_tests.cpp)\n");
  for (const Named &n : packets) fprintf(f, "%s %s\n", n.name, packetHex(n.packet).c_str());
  fclose(f);
}

static void testPacketLayout() {
  struct_message p = m5CommandPacket(CMD_PATTERN_ENGINE, 14);
  const uint8_t *b = (const uint8_t *)&p;
  // Everything but the command fields is zero, including the padding byte
  for (int i = 0; i < 20; i++) CHECK(b[i] == 0);
  CHECK(b[20] == 0 && b[21] == 1 && b[22] == 0 && b[23] == 0);
  CHECK(b[24] == 30 && b[25] == 0 && b[26] == 0 && b[27] == 0);
  float value;
  memcpy(&value, b + 28, 4);
  CHECK(value == 14.0f);
  CHECK(b[32] == OSSM_ID && b[33] == 0);

  struct_message h = m5HeartbeatPacket();
  CHECK(h.esp_command == CMD_HEARTBEAT && h.esp_heartbeat && h.esp_target == OSSM_ID);

  struct_message out;
  CHECK(!m5Decode(b, 35, &out));
  CHECK(!m5Decode(b, 37, &out));
  CHECK(!m5Decode(nullptr, 36, &out));
  CHECK(m5Decode(b, 36, &out) && out.esp_command == CMD_PATTERN_ENGINE);
}

// ---- The ESP-NOW link with a fake radio ----

struct Sent {
  uint8_t mac[6];
  struct_message packet;
};
static std::vector<Sent> sent;
static std::vector<std::pair<std::string, std::string>> peerChanges;
static bool radioUp = true;

static const uint8_t OSSM_MAC[6] = {0x24, 0x6f, 0x28, 0x11, 0x22, 0x33};
static const uint8_t OTHER_OSSM[6] = {0x24, 0x6f, 0x28, 0x44, 0x55, 0x66};
static const uint8_t BROADCAST_MAC[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

static bool fakeSend(const uint8_t mac[6], const uint8_t *data, size_t len) {
  // OSSM-Stroke and older ossm-rs would misread anything else
  CHECK(len == sizeof(struct_message));
  if (!radioUp || len != sizeof(struct_message)) return false;
  Sent s;
  memcpy(s.mac, mac, 6);
  memcpy(&s.packet, data, len);
  sent.push_back(s);
  return true;
}

static bool fakeReplacePeer(const uint8_t from[6], const uint8_t to[6]) {
  peerChanges.push_back({hex(from, 6), hex(to, 6)});
  return true;
}

static void freshRemote() {
  espNowLinkResetForTest();
  espNowLinkBegin(EspNowRadio{fakeSend, fakeReplacePeer, nullptr});
  sent.clear();
  peerChanges.clear();
  radioUp = true;
}

static void receive(const uint8_t mac[6], const std::vector<uint8_t> &bytes, uint32_t now) {
  espNowLinkReceive(mac, bytes.data(), (int)bytes.size(), now);
}

static std::vector<uint8_t> bytesOf(const struct_message &p) {
  const uint8_t *b = (const uint8_t *)&p;
  return std::vector<uint8_t>(b, b + sizeof(p));
}

// The heartbeat of an ossm-rs before the device link: value 0
static std::vector<uint8_t> olderHeartbeat(const std::map<std::string, std::vector<uint8_t>> &ossm) {
  struct_message p;
  CHECK(m5Decode(ossm.at("heartbeat").data(), (int)ossm.at("heartbeat").size(), &p));
  p.esp_value = 0;
  return bytesOf(p);
}

static void testLink(const std::map<std::string, std::vector<uint8_t>> &ossm) {
  const std::vector<uint8_t> heartbeat = olderHeartbeat(ossm);
  const std::vector<uint8_t> &ackOn = ossm.at("ack_on");
  const std::vector<uint8_t> &ackOff = ossm.at("ack_off");

  // Start: nothing paired, commands are not sent, the heartbeat task searches
  freshRemote();
  CHECK(!espNowLinkPaired());
  CHECK(!espNowLinkSend(CMD_SPEED, 100));
  CHECK(sent.empty());
  espNowLinkHeartbeat();
  CHECK(sent.size() == 1 && memcmp(sent[0].mac, BROADCAST_MAC, 6) == 0);
  CHECK(sent[0].packet.esp_command == CMD_HEARTBEAT && sent[0].packet.esp_target == OSSM_ID);
  CHECK(!espNowLinkTakeConnected(1000));

  // The OSSM answers with its heartbeat: paired, confirmed, limits known
  sent.clear();
  receive(OSSM_MAC, heartbeat, 2000);
  CHECK(espNowLinkPaired());
  CHECK(peerChanges.size() == 1 && peerChanges[0].first == "ffffffffffff" && peerChanges[0].second == hex(OSSM_MAC, 6));
  CHECK(sent.size() == 1 && memcmp(sent[0].mac, OSSM_MAC, 6) == 0 && sent[0].packet.esp_command == CMD_HEARTBEAT);
  CHECK(espNowLinkMaxSpeed() == 600.0f);
  CHECK(espNowLinkTravel() == 180.0f);
  CHECK(espNowLinkPairingSpeed() == 600.0f && espNowLinkPairingTravel() == 180.0f);
  // ossm-rs marks its heartbeat
  CHECK(espNowLinkHeartbeatKind() == EspNowHeartbeat::OssmRs);
  CHECK(espNowLinkConnected(2000));
  CHECK(espNowLinkTakeConnected(2000));   // once: the remote sends its settings
  CHECK(espNowLinkTakeResync());
  CHECK(!espNowLinkTakeConnected(2100) && !espNowLinkTakeResync());
  // No device link: only 36-byte packets, also from its timer (fakeSend checks)
  espNowLinkTick(2100);
  CHECK(!espNowLinkDevice(2100).link && sent.size() == 1);
  CHECK(espNowLinkCommand(CMD_ON, 0, 0, 2100) == 0 && sent.size() == 1);

  // Commands and heartbeats now go to the OSSM only
  sent.clear();
  CHECK(espNowLinkSend(CMD_SPEED, 150));
  espNowLinkHeartbeat();
  CHECK(sent.size() == 2 && memcmp(sent[0].mac, OSSM_MAC, 6) == 0 && memcmp(sent[1].mac, OSSM_MAC, 6) == 0);
  CHECK(packetHex(sent[0].packet) == packetHex(m5CommandPacket(CMD_SPEED, 150)));
  espNowLinkSearch();  // the Connect button does nothing once paired
  CHECK(sent.size() == 2);
  radioUp = false;
  CHECK(!espNowLinkSend(CMD_SPEED, 160));
  radioUp = true;

  // On/off from the OSSM's acks
  CHECK(!espNowLinkOssmOn());
  receive(OSSM_MAC, ackOn, 3000);
  CHECK(espNowLinkOssmOn());
  receive(OSSM_MAC, ackOff, 3100);
  CHECK(!espNowLinkOssmOn());
  receive(OSSM_MAC, ackOn, 3200);

  // Ignored: another OSSM, a broken packet, another remote's packet for the OSSM
  receive(OTHER_OSSM, ackOff, 3300);
  CHECK(espNowLinkOssmOn());
  std::vector<uint8_t> shortPacket(ackOff.begin(), ackOff.end() - 1);
  receive(OSSM_MAC, shortPacket, 3300);
  CHECK(espNowLinkOssmOn());
  receive(OTHER_OSSM, bytesOf(m5CommandPacket(CMD_OFF, 0)), 3300);
  CHECK(espNowLinkOssmOn());
  // ... and they do not count as the OSSM being there
  receive(OTHER_OSSM, heartbeat, 14000);
  CHECK(!espNowLinkConnected(3200 + ESPNOW_LINK_TIMEOUT_MS));

  // Weeks later it is still gone
  for (uint32_t days : {1u, 24u, 26u, 40u, 49u}) CHECK(!espNowLinkConnected(3200 + days * 86400000u));

  // The OSSM is gone (off, restarting, out of range): shown, and off
  CHECK(!espNowLinkTakeConnected(3200 + ESPNOW_LINK_TIMEOUT_MS));
  CHECK(!espNowLinkOssmOn());
  // Still paired: heartbeats keep going to it, so it finds the remote again
  sent.clear();
  espNowLinkHeartbeat();
  CHECK(sent.size() == 1 && memcmp(sent[0].mac, OSSM_MAC, 6) == 0);
  // Back (e.g. restarted and re-added the remote): settings are sent again
  receive(OSSM_MAC, heartbeat, 20000);
  CHECK(espNowLinkTakeConnected(20000) && espNowLinkTakeResync());
  CHECK(peerChanges.size() == 1);  // no second pairing

  // A remote that restarts finds the OSSM by its regular heartbeat, without
  // pressing Connect
  freshRemote();
  receive(OSSM_MAC, heartbeat, 500);
  CHECK(espNowLinkPaired() && espNowLinkTakeConnected(500));

  // Pairing needs a packet for a remote: an ack counts, junk does not
  freshRemote();
  receive(OSSM_MAC, bytesOf(m5HeartbeatPacket()), 100);  // another remote searching
  CHECK(!espNowLinkPaired());
  receive(OSSM_MAC, ackOff, 100);
  CHECK(espNowLinkPaired());

  // Limits that make no sense are ignored
  freshRemote();
  struct_message weird;
  m5Decode(heartbeat.data(), (int)heartbeat.size(), &weird);
  weird.esp_speed = NAN;
  weird.esp_depth = -5;
  receive(OSSM_MAC, bytesOf(weird), 100);
  CHECK(espNowLinkPaired() && espNowLinkMaxSpeed() == 0 && espNowLinkTravel() == 0);
}

// ---- Which firmware: detection and what each mode sends ----

// A heartbeat as the original protocol sends it: the remote's own struct with
// CMD_HEARTBEAT, filled like 2.2.0 read it at pairing
static struct_message strokeHeartbeat(float speed, float depth) {
  struct_message p = m5CommandPacket(CMD_HEARTBEAT, 0, M5_ID);
  p.esp_speed = speed;
  p.esp_depth = depth;
  p.esp_pattern = 2;
  return p;
}

static void testFirmware(const std::map<std::string, std::vector<uint8_t>> &ossm) {
  // Detection
  using F = OssmFirmware;
  using H = EspNowHeartbeat;
  CHECK(ossmDetectFirmware(H::OssmRs, false, F::Stroke) == F::OssmRs);
  CHECK(ossmDetectFirmware(H::OssmRs, false, F::Unknown) == F::OssmRs);
  CHECK(ossmDetectFirmware(H::Plain, false, F::OssmRs) == F::Stroke);
  CHECK(ossmDetectFirmware(H::Plain, true, F::Stroke) == F::OssmRs);  // older ossm-rs: its BLE service
  CHECK(ossmDetectFirmware(H::None, false, F::Unknown) == F::Unknown);
  CHECK(ossmDetectFirmware(H::None, false, F::OssmRs) == F::OssmRs);  // remembered until heard
  CHECK(ossmDetectFirmware(H::None, false, F::Stroke) == F::Stroke);
  CHECK(ossmDetectFirmware(H::None, true, F::Unknown) == F::OssmRs);

  // ossm-rs: engine list by index, named fourth value, no Stroke screens
  const OssmFirmwareProfile &rs = ossmFirmwareProfile(F::OssmRs);
  CHECK(rs.patternCommand == CMD_PATTERN_ENGINE && rs.initialPattern == 0);
  CHECK_EQ_STR(rs.patterns, T_PATTERN_OPTIONS);
  CHECK(!rs.torqueSetup && !rs.depthSetup && !rs.reboot);
  CHECK(rs.namedSensation && rs.resyncOnConnect && rs.limitsFromHeartbeat);
  // OSSM-Stroke and unknown: exactly 2.2.0
  for (F f : {F::Stroke, F::Unknown}) {
    const OssmFirmwareProfile &st = ossmFirmwareProfile(f);
    CHECK(st.patternCommand == CMD_PATTERN && st.initialPattern == 2);
    CHECK_EQ_STR(st.patterns, "SimpleStroke\nTeasingPounding\nRoboStroke\nHalfnHalf\nDeeper\nStopNGo\nInsist\nKnot");
    CHECK(st.torqueSetup && st.depthSetup && st.reboot);
    CHECK(!st.namedSensation && !st.resyncOnConnect && !st.limitsFromHeartbeat);
  }
  // 2.2.0's speed limit: 300 if the OSSM sends more than the current limit
  CHECK(ossmStrokeSpeedLimit(300, 600) == 300);
  CHECK(ossmStrokeSpeedLimit(300, 250) == 250);
  CHECK(ossmStrokeSpeedLimit(250, 250) == 250);
  CHECK(ossmStrokeSpeedLimit(300, NAN) == 300);

  // On air: a Stroke OSSM pairs with a plain heartbeat
  freshRemote();
  receive(OSSM_MAC, bytesOf(strokeHeartbeat(1000, 250)), 100);
  CHECK(espNowLinkPaired() && espNowLinkHeartbeatKind() == H::Plain);
  CHECK(espNowLinkPairingSpeed() == 1000 && espNowLinkPairingTravel() == 250);
  F f = ossmDetectFirmware(espNowLinkHeartbeatKind(), false, F::Unknown);
  CHECK(f == F::Stroke);
  // ... and gets the pattern as 2.2.0 sent it: CMD_PATTERN with the roller index
  sent.clear();
  CHECK(espNowLinkSend(ossmFirmwareProfile(f).patternCommand, 2));
  CHECK(sent.size() == 1 && sent[0].packet.esp_command == CMD_PATTERN && sent[0].packet.esp_value == 2.0f);
  // Never the device link, whatever happens for a minute
  for (uint32_t now = 100; now < 60000; now += ESPNOW_TICK_MS) {
    if (now % 5000 == 0) espNowLinkHeartbeat();
    if (now % 20000 == 0) receive(OSSM_MAC, bytesOf(strokeHeartbeat(1000, 250)), now);
    if (now == 30000) espNowLinkStop(now);
    espNowLinkTick(now);
    espNowLinkTakeConnected(now);
    CHECK(!espNowLinkDevice(now).link);
  }
  int offs = 0;
  for (const Sent &s : sent) offs += s.packet.esp_command == CMD_OFF;
  CHECK(offs == 1);
  receive(OSSM_MAC, bytesOf(strokeHeartbeat(1000, 250)), 200);
  // Once paired, the OSSM's acks count whatever their target (as in 2.2.0)
  receive(OSSM_MAC, bytesOf(m5CommandPacket(CMD_ON, 0, 0)), 200);
  CHECK(espNowLinkOssmOn());
  // An ack before the first heartbeat says nothing about the firmware
  freshRemote();
  receive(OSSM_MAC, ossm.at("ack_on"), 100);
  CHECK(espNowLinkPaired() && espNowLinkHeartbeatKind() == H::None);
  receive(OSSM_MAC, olderHeartbeat(ossm), 200);
  CHECK(ossmDetectFirmware(espNowLinkHeartbeatKind(), false, F::Stroke) == F::OssmRs);
  sent.clear();
  CHECK(espNowLinkSend(ossmFirmwareProfile(F::OssmRs).patternCommand, 14));
  CHECK(sent.size() == 1 && sent[0].packet.esp_command == CMD_PATTERN_ENGINE);
}

// ---- Bluetooth: WiFi payload, status, viewer address, pattern list ----

static void writePayloads(const char *dir) {
  uint8_t out[OSSM_WIFI_PAYLOAD_MAX];
  std::string path = std::string(dir) + "/remote_wifi_payloads.txt";
  FILE *f = fopen(path.c_str(), "w");
  fprintf(f, "# WiFi settings the M5 remote writes (OSSM-M5-Remote test/host/remote_tests.cpp)\n");
  size_t n = ossmWifiPayload(false, "", "", out, sizeof(out));
  fprintf(f, "direct %s\n", hex(out, n).c_str());
  n = ossmWifiPayload(true, "MyNetwork", "secret123", out, sizeof(out));
  fprintf(f, "home %s\n", hex(out, n).c_str());
  n = ossmWifiPayload(true, "Open Cafe", "", out, sizeof(out));
  fprintf(f, "home_open %s\n", hex(out, n).c_str());
  std::string ssid(32, 'S'), password(64, 'p');
  n = ossmWifiPayload(true, ssid.c_str(), password.c_str(), out, sizeof(out));
  fprintf(f, "home_longest %s\n", hex(out, n).c_str());
  n = ossmWifiPayload(true, "Caf\xc3\xa9 \xe2\x98\x95", "p\xc3\xa4ssw\xc3\xb6rd", out, sizeof(out));
  fprintf(f, "home_utf8 %s\n", hex(out, n).c_str());
  fclose(f);

  path = std::string(dir) + "/remote_ble_uuids.txt";
  f = fopen(path.c_str(), "w");
  fprintf(f, "# The OSSM service as the M5 remote uses it (OSSM-M5-Remote src/ossm_link_codec.h)\n");
  fprintf(f, "service %s\npattern_list %s\npattern_names %s\nwifi_config %s\nwifi_status %s\ncontrol_code %s\naccess_key %s\n",
          OSSM_SERVICE_UUID, OSSM_PATTERN_LIST_UUID, OSSM_PATTERN_NAMES_UUID, OSSM_WIFI_CONFIG_UUID, OSSM_WIFI_STATUS_UUID,
          OSSM_CONTROL_CODE_UUID, OSSM_ACCESS_KEY_UUID);
  fclose(f);
}

static void testBluetooth() {
  uint8_t out[OSSM_WIFI_PAYLOAD_MAX];
  CHECK(ossmWifiPayload(false, "x", "y", out, sizeof(out)) == 2 && out[0] == 1 && out[1] == 0);
  size_t n = ossmWifiPayload(true, "MyNetwork", "secret123", out, sizeof(out));
  CHECK(n == 4 + 9 + 9);
  CHECK(hex(out, n) == "010109" + hex((const uint8_t *)"MyNetwork", 9) + "09" + hex((const uint8_t *)"secret123", 9));
  std::string ssid(32, 'S'), password(64, 'p');
  CHECK(ossmWifiPayload(true, ssid.c_str(), password.c_str(), out, sizeof(out)) == 100);
  CHECK(ossmWifiPayload(true, (ssid + "S").c_str(), "", out, sizeof(out)) == 0);
  CHECK(ossmWifiPayload(true, "a", (password + "p").c_str(), out, sizeof(out)) == 0);
  CHECK(ossmWifiPayload(true, "", "password", out, sizeof(out)) == 0);
  CHECK(ossmWifiPayload(true, "a", "b", out, 4) == 0);

  char text[48];
  ossmStatusText("direct", text, sizeof(text));
  CHECK_EQ_STR(text, "OSSM: direct");
  ossmStatusText("home:connecting", text, sizeof(text));
  CHECK_EQ_STR(text, "OSSM: joining WiFi");
  ossmStatusText("home:unavailable", text, sizeof(text));
  CHECK_EQ_STR(text, "OSSM: no WiFi, direct");
  ossmStatusText("home:192.168.178.123", text, sizeof(text));
  CHECK_EQ_STR(text, "OSSM:\n192.168.178.123");
  ossmStatusText("", text, sizeof(text));
  CHECK_EQ_STR(text, "OSSM: no answer");
  CHECK(ossmStatusAddress("home:10.0.0.2") == "10.0.0.2");
  CHECK(ossmStatusAddress("home:connecting").empty() && ossmStatusAddress("direct").empty());

  // The longest viewer address fits: 15-character IP, 43-character key, 8-digit code
  std::string key(43, 'k');
  char url[112];
  CHECK(ossmViewerUrl("255.255.255.255", key, "12345678", url, sizeof(url)));
  CHECK_EQ_STR(url, "http://255.255.255.255/#key=" + key + "&code=12345678");
  CHECK(ossmViewerUrl("", key, "042137", url, sizeof(url)));
  CHECK_EQ_STR(url, "http://ossm.local/#key=" + key + "&code=042137");
  CHECK(ossmViewerUrl("10.0.0.2", "", "", url, sizeof(url)));
  CHECK_EQ_STR(url, "http://10.0.0.2/");
  CHECK(!ossmViewerUrl("10.0.0.2", key, "1", url, 40) && url[0] == '\0');
}

// get_legacy_patterns_json() of ble-remote
static std::string patternJson(const std::vector<std::string> &names) {
  std::string json = "[";
  for (size_t i = 0; i < names.size(); i++) {
    if (i > 0) json += ",";
    json += "{\"name\":\"" + names[i] + "\",\"idx\":" + std::to_string(i) + "}";
  }
  return json + "]";
}

static std::vector<std::string> split(const std::string &text, char sep) {
  std::vector<std::string> out;
  std::string item;
  std::istringstream in(text);
  while (std::getline(in, item, sep)) {
    if (!item.empty()) out.push_back(item);
  }
  return out;
}

static void testPatterns(const std::string &ossmPatterns, const std::string &ossmJson) {
  std::vector<std::string> fallback = split(T_PATTERN_OPTIONS, '\n');
  CHECK(fallback.size() == 21);
  for (size_t i = 0; i < fallback.size(); i++) CHECK(patternExperimental(fallback[i].c_str()) == (i >= 15));
  if (!ossmPatterns.empty()) {
    // The remote's copy is the OSSM's list, in its order
    std::vector<std::string> engine = split(ossmPatterns, '\n');
    CHECK(engine == fallback);
  }

  char names[512];
  const std::string compact = ossmPatterns.empty() ? std::string(T_PATTERN_OPTIONS) + "\n" : ossmPatterns;
  CHECK(ossmParsePatternNames(compact, names, sizeof(names)));
  CHECK_EQ_STR(names, T_PATTERN_OPTIONS);
  // Cut off, empty or too long: the JSON is used instead
  strcpy(names, "kept");
  CHECK(!ossmParsePatternNames("", names, sizeof(names)));
  CHECK(!ossmParsePatternNames("A\nB", names, sizeof(names)));
  CHECK(!ossmParsePatternNames("A\n\nB\n", names, sizeof(names)));
  CHECK(!ossmParsePatternNames(std::string("A\0B\n", 4), names, sizeof(names)));
  CHECK(!ossmParsePatternNames(std::string(32, 'x') + "\n", names, sizeof(names)));
  CHECK(!ossmParsePatternNames(compact, names, compact.size() - 1));
  CHECK_EQ_STR(names, "kept");

  // The JSON carries the first 18, with the same indices
  fallback.resize(18);
  std::string json = ossmJson.empty() ? patternJson(fallback) : ossmJson;
  ossmParsePatterns(json, names, sizeof(names));
  CHECK(split(names, '\n') == fallback);
  // The roller keeps the OSSM's indices: a name that does not fit ends the list
  char small[20];
  ossmParsePatterns(json, small, sizeof(small));
  CHECK_EQ_STR(small, "Simple Stroke");
  ossmParsePatterns("[]", names, sizeof(names));
  CHECK(names[0] == '\0');
  ossmParsePatterns("[{\"name\":\"A\",\"idx\":0},{\"name\":\"B", names, sizeof(names));
  CHECK_EQ_STR(names, "A");
}

// ---- Firmware updates ----

static std::string appImage(const std::string &body) {
  std::string image(32, '\0');
  image[0] = (char)0xE9;
  image += std::string("\x32\x54\xCD\xAB", 4);
  return image + body;
}

static UpdateImageCheck checked(const std::string &file, size_t piece) {
  UpdateImageCheck check("OSSM-M5-REMOTE-FW:m5stack-cores3:2.4.0;");
  for (size_t i = 0; i < file.size(); i += piece) {
    check.feed((const uint8_t *)file.data() + i, std::min(piece, file.size() - i));
  }
  return check;
}

static void testUpdate() {
  const std::string mine = "OSSM-M5-REMOTE-FW:m5stack-cores3:2.10.1;";
  for (size_t piece : {1, 7, 4096}) {
    UpdateImageCheck good = checked(appImage("abc" + mine + "def"), piece);
    CHECK(good.ok());
    CHECK_EQ_STR(good.version(), "2.10.1");
    // The start of the marker again right before it, and an unfinished one
    CHECK(checked(appImage("OSSM-M5-REMOSSM-M5-OSSM-M5-REMOTE-FW:m5stack-cores3:2.x" + mine), piece).ok());
    CHECK(!checked(appImage("OSSM-M5-REMOTE-FW:m5stack-core2:2.10.1;"), piece).ok());
    CHECK(!checked(appImage("another ESP32 program"), piece).ok());
    CHECK(!checked(appImage("OSSM-M5-REMOTE-FW:m5stack-cores3:2.10.1"), piece).ok());
    // The full image for USB: starts with the bootloader
    CHECK(checked("\xE9" + std::string(100, 'x') + appImage(mine), piece).badHeader());
    CHECK(checked(std::string(100, '\xFF') + mine, piece).badHeader());
    CHECK(!checked("", piece).ok());
  }

  CHECK(updateIsNewer("V2.4.1", "2.4.0") && updateIsNewer("2.10.0", "2.9.9") && updateIsNewer("v3.0.0", "2.9.9"));
  CHECK(!updateIsNewer("V2.4.0", "2.4.0") && !updateIsNewer("V2.3.9", "2.4.0") && !updateIsNewer("beta", "2.4.0"));

  char tag[UPDATE_VERSION_SIZE], url[224];
  CHECK(updateTagFromLocation("https://github.com/a/b/releases/tag/V2.4.0", tag, sizeof(tag)));
  CHECK_EQ_STR(tag, "V2.4.0");
  CHECK(!updateTagFromLocation("https://github.com/a/b/releases", tag, sizeof(tag)));
  CHECK(!updateTagFromLocation("https://github.com/a/b/releases/tag/V2.4.0/../x", tag, sizeof(tag)));
  CHECK(updateAssetUrl("a/b", "V2.4.0", "OSSM-M5-Remote", "m5stack-cores3", 100, url, sizeof(url)));
  CHECK_EQ_STR(url, "https://github.com/a/b/releases/download/V2.4.0/OSSM-M5-Remote_m5stack-cores3_2-4-0_charge-100mA-ota.bin");
  CHECK(!updateAssetUrl("a/b", "V2.4.0", "OSSM-M5-Remote", "m5stack-cores3", 100, url, 40));
}

// ---- The fourth value, against the viewer ----

static void testSensation(const char *expectationsPath) {
  CHECK_EQ_STR(sensationName("Torque"), "Force");
  CHECK_EQ_STR(sensationName("Stutter"), "Steps & vibration");
  CHECK_EQ_STR(sensationName("Something new"), "Sensation");
  CHECK(sensationInert("Simple Stroke") && sensationInert("None") && !sensationInert("Knot"));
  char v[32];
  sensationValue("Torque", -100, v, sizeof(v));
  CHECK_EQ_STR(v, "0%");
  sensationValue("Torque", 1, v, sizeof(v));
  CHECK_EQ_STR(v, "50.5%");
  sensationValue("Deeper", 0, v, sizeof(v));
  CHECK_EQ_STR(v, "12 steps");
  sensationValue("Stop'n'Go", 100, v, sizeof(v));
  CHECK_EQ_STR(v, "10.0 s");
  sensationValue("Half'n'Half", -30, v, sizeof(v));
  CHECK_EQ_STR(v, "-30%, out faster");
  const struct { const char *pattern; int x; const char *shown; } NEW[] = {
      {"Random", 0, "60-100%"}, {"Random", -100, "100%"}, {"Random", 100, "20-100%"}, {"Echo", 100, "65%"}, {"Black Hole", 0, "7 steps"},
      {"Teleport", 0, "22%"}, {"Pinball", -100, "35%"}, {"Heartbeat", 100, "1.40 s"}};
  for (const auto &n : NEW) {
    sensationValue(n.pattern, n.x, v, sizeof(v));
    CHECK_EQ_STR(v, n.shown);
  }
  // Every pattern of the OSSM has a name for it
  for (const std::string &p : split(T_PATTERN_OPTIONS, '\n')) CHECK(strcmp(sensationName(p.c_str()), "Sensation") != 0);

  if (expectationsPath == nullptr) return;
  // "pattern<TAB>value<TAB>name<TAB>shown" from the viewer's own table (run.sh)
  std::istringstream in(readFile(expectationsPath));
  std::string line;
  int compared = 0;
  while (std::getline(in, line)) {
    std::vector<std::string> f;
    std::string item;
    std::istringstream fields(line);
    while (std::getline(fields, item, '\t')) f.push_back(item);
    if (f.size() < 3) continue;
    int x = atoi(f[1].c_str());
    CHECK_EQ_STR(sensationName(f[0].c_str()), f[2]);
    if (f.size() == 4) {
      sensationValue(f[0].c_str(), x, v, sizeof(v));
      CHECK_EQ_STR(v, f[3]);
    } else {
      CHECK(sensationInert(f[0].c_str()));
    }
    compared++;
  }
  CHECK(compared > 1000);
  printf("sensation: %d values compared with the viewer\n", compared);
}

// Firmware for the OSSM: version, file and image
static void testOssmUpdate() {
  CHECK(updateIsNewerOssm("2.5.0", "2.5.0-test.4") && updateIsNewerOssm("2.5.1", "2.5.0") && updateIsNewerOssm("2.10.0", "2.9.9"));
  CHECK(!updateIsNewerOssm("2.2.16", "2.5.0-test.4") && !updateIsNewerOssm("2.5.0", "2.5.0") && !updateIsNewerOssm("2.5.0", ""));
  std::string a(64, 'a'), b(64, 'b');
  std::string sums = a + "  ossm-v2.5.0-ossm-alt.bin\n" + b + "  ossm-v2.5.0-ossm-alt-ota.bin\n" + a + "  x-ossm-v2.5.0-ossm-alt-ota.bin.txt";
  char sum[65] = "";
  CHECK(updateFindSum(sums.c_str(), "ossm-v2.5.0-ossm-alt-ota.bin", sum) && b == sum);
  CHECK(!updateFindSum(sums.c_str(), "ossm-v2.5.0-waveshare-ota.bin", sum) && !updateFindSum("", "x", sum));
  std::vector<uint8_t> image(200, 0);
  image[0] = 0xE9;
  image[12] = 9;
  image[32] = 0x32, image[33] = 0x54, image[34] = 0xCD, image[35] = 0xAB;
  memcpy(&image[48], "2.5.0", 5);
  memcpy(&image[80], "ossm-alt", 8);
  CHECK(updateIsOssmImage(image.data(), image.size(), "ossm-alt", "2.5.0"));
  CHECK(!updateIsOssmImage(image.data(), image.size(), "ossm", "2.5.0") && !updateIsOssmImage(image.data(), image.size(), "waveshare", "2.5.0"));
  CHECK(!updateIsOssmImage(image.data(), image.size(), "ossm-alt", "2.5.1") && !updateIsOssmImage(image.data(), 100, "ossm-alt", "2.5.0"));
  image[12] = 0;
  CHECK(!updateIsOssmImage(image.data(), image.size(), "ossm-alt", "2.5.0"));
}

static OstState ostState(const char *json) {
  OstState state;
  CHECK(ostParse(json, &state));
  return state;
}

// The Streaming screen: what OST sends to a paired phone
static void testStreaming() {
  static const char PLAYING[] = R"({"hold":null,"stopState":"","startupHoming":false,"depthPreview":null,
    "machine":{"inControl":true,"homing":"homed","motor":"moving","engine":"playing"},"toys":{"route":"ossm","ready":false},
    "current":{"name":"Caf\u00e9 \ud83d\udd25","remaining":32},"queue":[{"id":1,"message":"x"},{"id":2}],"queueSeconds":130,
    "obs":{"connected":true,"canSwitch":true,"scene":"Close-up","scenes":["Wide","Close-up"]},"menu":[{"tokens":5}],
    "voteReady":{"seconds":60},"vote":{"closed":true},"wheel":null,"device":{"role":"control"}})";
  char line[80];
  OstState s = ostState(PLAYING);
  CHECK(s.valid && !s.held && s.inControl && s.homed && !s.motorOff && !s.idle && !s.moderator);
  CHECK(strcmp(s.current, "Cafe") == 0 && s.remaining == 32 && s.queue == 2);
  CHECK(s.canSwitch && ostSceneIndex(s) == 1 && strcmp(s.scenes, "Wide\nClose-up") == 0);
  CHECK(s.voteReady && !s.voteOpen && !s.wheel);
  CHECK(!ostCanStart(s));  // it already runs
  ostSummary(s, line, sizeof(line));
  CHECK(strcmp(line, "Active, 2 waiting (2:10)") == 0);

  // Start, as start-control.js in OST
  s.held = true;
  CHECK(ostCanStart(s) && !ostNeedsHoming(s));
  s.motorOff = true;
  CHECK(ostCanStart(s) && ostNeedsHoming(s));
  s.stopUnconfirmed = true;
  CHECK(!ostCanStart(s));
  s.stopUnconfirmed = false;
  s.inControl = false;
  CHECK(!ostCanStart(s));
  s.toysOnly = true;
  CHECK(!ostCanStart(s) && !ostNeedsHoming(s));
  s.toysReady = true;
  CHECK(ostCanStart(s));
  s.homing = true;
  CHECK(!ostCanStart(s));

  // An empty snapshot is safe: nothing to start
  CHECK(!s.mayLimit && s.limits[OST_MAX_SPEED] == -1);
  s = ostState(R"({"machine":{},"queue":[],"device":{"role":"control","limits":true},"limits":{"maxSpeed":0.29,"maxDepth":0.7,"minDepth":0,"maxStroke":1}})");
  CHECK(s.mayLimit && s.limits[OST_MAX_SPEED] == 29 && s.limits[OST_MAX_DEPTH] == 70 && s.limits[OST_MIN_DEPTH] == 0 && s.limits[OST_MAX_STROKE] == 100);
  CHECK(ostLimitClamp(s.limits, OST_MIN_DEPTH, 100) == 69 && ostLimitClamp(s.limits, OST_MAX_DEPTH, 0) == 10);
  CHECK(ostLimitClamp(s.limits, OST_MAX_SPEED, 0) == 5 && ostLimitClamp(s.limits, OST_MAX_SPEED, 101) == 100);
  s = ostState(R"({"machine":{},"queue":[]})");
  CHECK(s.valid && !s.held && !ostCanStart(s) && ostSceneIndex(s) == -1);
  CHECK(!ostParse("{}", &s) && !s.valid);
  CHECK(!ostParse("{\"machine\":{", &s));

  // More scenes than fit: whole names only
  std::string many = R"({"machine":{},"queue":[],"obs":{"canSwitch":true,"scene":"x","scenes":[)";
  for (int i = 0; i < 100; i++) many += (i ? ",\"" : "\"") + std::string(40, 'a') + std::to_string(100 + i) + "\"";
  s = ostState((many + "]}}").c_str());
  size_t scenes = std::count(s.scenes, s.scenes + strlen(s.scenes), '\n') + 1;
  CHECK(strlen(s.scenes) < sizeof(s.scenes) && strlen(s.scenes) == scenes * 44 - 1);

  char plain[8];
  ostPlainText("  \xF0\x9F\x94\xA5 Ol\xC3\xA9 tip long", plain, sizeof(plain));
  CHECK(strcmp(plain, "Ole") == 0 || strncmp(plain, "Ole", 3) == 0);
  ostPlainText("\xC3", plain, sizeof(plain));  // half a sign at the end
  CHECK(plain[0] == '\0');

  // Links that are pasted on the remote's page
  OstLink link;
  CHECK(ostParseLink(" http://192.168.1.20:4851/pair.html#AbC_d-12345678901234567 \n", &link));
  CHECK(strcmp(link.host, "192.168.1.20") == 0 && link.port == 4851 && strcmp(link.code, "AbC_d-12345678901234567") == 0);
  CHECK(!ostParseLink("http://8.8.8.8:4851/pair.html#AbC_d-12345678901234567", &link));  // not at home
  CHECK(!ostParseLink("http://evil.example:4851/pair.html#AbC_d-12345678901234567", &link));
  CHECK(!ostParseLink("http://192.168.1.20:99999/pair.html#AbC_d-12345678901234567", &link));
  CHECK(!ostParseLink("http://192.168.1.20:4851/pair.html#", &link));
  CHECK(!ostParseLink("http://192.168.1.20:4851/pair.html#AbC_d-123456789012\r\nX: y", &link));
  OssmAccess access;
  std::string key(43, 'k');
  CHECK(ossmParseLink(("http://192.168.1.42/#key=" + key + "&code=042137").c_str(), &access));
  CHECK(strcmp(access.host, "192.168.1.42") == 0 && access.key == key && strcmp(access.code, "042137") == 0);
  CHECK(ossmParseLink(("http://ossm.local/#key=" + key + "&code=042137").c_str(), &access) && !access.host[0]);
  CHECK(ossmParseLink(("key=" + key + "&code=042137").c_str(), &access) && !access.host[0]);
  CHECK(!ossmParseLink(("http://ossm.local.evil.example/#key=" + key + "&code=042137").c_str(), &access));
  CHECK(!ossmParseLink(("http://192.168.1.42/#key=" + key + "k&code=042137").c_str(), &access));
  CHECK(!ossmParseLink(("http://192.168.1.42/#key=" + key + "&code=04213").c_str(), &access));
}

// The Torque profiles must stay those of the live viewer
static void testTorque(const std::string &viewer) {
  if (viewer.empty()) return;
  static const char *const NAMES[] = {"Soft", "Balanced", "Firm", "Persistent"};
  CHECK(std::count(viewer.begin(), viewer.end(), '\n') == TORQUE_PROFILE_COUNT);
  for (int i = 0; i < TORQUE_PROFILE_COUNT; i++) {
    const TorqueProfile &p = TORQUE_PROFILES[i];
    char line[128];
    snprintf(line, sizeof(line), "%s %d %d %d %d %d %s %s %d %d\n", NAMES[i], p.give, p.hold, p.attempts, p.gspeed, p.rspeed, p.rforce, p.after, p.creep, p.detect);
    CHECK(viewer.find(line) != std::string::npos);
  }
}

static void testBootTune(const std::string &out) {
  std::vector<int16_t> tune(BOOT_TUNE_SAMPLES);
  bootTuneFill(tune.data());
  int loudest = 0, step = 0;
  for (size_t i = 1; i < tune.size(); i++) {
    loudest = std::max(loudest, abs(tune[i]));
    step = std::max(step, abs(tune[i] - tune[i - 1]));
  }
  // Heard, never clipped or wrapped around, and silent at both ends
  CHECK(loudest > 6000 && loudest < 30000);
  CHECK(step < 14000);  // 24000 high at 1 kHz is 10000; a wrap 65000
  CHECK(tune.front() == 0 && abs(tune.back()) < 50);
  std::ofstream(out + "/boot_tune.raw", std::ios::binary).write((const char *)tune.data(), tune.size() * 2);
}

static void testBatteryFull() {
  // `readings` the same; how often it told
  auto feed = [](BatteryFull &b, int readings, int level, bool charging, bool plugged) {
    int told = 0;
    for (int i = 0; i < readings; i++) told += b.add(level, charging, plugged);
    return told;
  };
  BatteryFull b;
  CHECK(feed(b, 100, 80, true, true) == 0 && !b.full());
  CHECK(feed(b, 20, 100, true, true) == 0);
  CHECK(feed(b, 500, 100, true, true) == 1 && b.full());   // the gauge, while it still trickles
  CHECK(feed(b, 500, 100, false, true) == 0);              // not again when the charger stops
  CHECK(feed(b, 500, 97, true, true) == 0 && b.full());    // nor for topping up
  CHECK(feed(b, 1, 97, false, false) == 0 && !b.full());
  CHECK(feed(b, 500, 100, false, true) == 0 && b.full());  // plugged in while full
  b = BatteryFull();
  feed(b, 50, 96, true, true);
  CHECK(feed(b, 3, 97, false, true) == 0);                 // a short dip is not the end
  CHECK(feed(b, 3, 97, true, true) == 0);
  CHECK(feed(b, 50, 97, false, true) == 1);                // the charger stopped
  b = BatteryFull();
  feed(b, 50, 97, true, true);
  CHECK(feed(b, 50, 97, false, false) == 0);               // unplugged just before
  b = BatteryFull();
  feed(b, 50, 60, true, true);
  CHECK(feed(b, 500, 60, false, true) == 0);               // stopped, but not full (too hot)
  std::vector<int16_t> tune(FULL_TUNE_SAMPLES);
  fullTuneFill(tune.data());
  int loudest = 0;
  for (int16_t one : tune) loudest = std::max(loudest, abs(one));
  CHECK(loudest > 12000 && loudest < 32000 && abs(tune.back()) < 50);
}

static void testPowerHold() {
  // Held from 1000 on: every 20 ms, as in loop()
  auto hold = [](PowerHold &p, uint32_t from, uint32_t to) {
    uint32_t offAt = 0;
    for (uint32_t t = from; t <= to; t += 20) if (p.update(false, false, t)) offAt = t;
    return offAt;
  };
  PowerHold p;
  CHECK(hold(p, 0, 20000) == 0 && !p.shown(20000));  // never pressed
  p = PowerHold();
  CHECK(!p.update(true, false, 1000) && !p.shown(1240) && p.shown(1250) && p.left(1000) == 6000 && p.left(4000) == 3000);
  CHECK(hold(p, 1020, 20000) == 7000);               // once, at 6 seconds
  CHECK(!p.shown(7000) && p.left(7000) == 0);
  p = PowerHold();
  p.update(true, false, 1000);
  CHECK(hold(p, 1020, 6980) == 0 && !p.update(false, true, 6990) && !p.shown(6990));
  CHECK(hold(p, 7000, 30000) == 0);                  // let go just in time
  p.update(true, false, 30000);
  CHECK(hold(p, 30020, 40000) == 36000);             // and all over again
  p = PowerHold();
  CHECK(!p.update(true, true, 1000) && hold(p, 1020, 20000) == 0);  // pressed and let go in between
  p.update(true, false, 20000);
  CHECK(!p.update(true, true, 24000) && hold(p, 24020, 40000) == 30000);  // let go and pressed again
  p = PowerHold();
  p.update(true, false, 1000);
  CHECK(!p.update(false, true, 9000));               // loop() was late: it was let go
  p = PowerHold();
  p.update(true, false, 0xFFFFF000u);                // the clock starts again
  CHECK(!p.update(false, false, 0xFFFFF000u + 5999) && p.update(false, false, 0xFFFFF000u + 6000));
}

static void testResistance() {
  ResistanceMeter m;
  // Free at 400 mm/s: 4 mm per message, the drive 30 ms behind
  for (int i = 0; i < 100; i++) CHECK(m.add(4 * i, 4 * (i > 3 ? i - 3 : 0), 6) == 0);
  // Blocked: the rod stays, the command goes on
  m.reset();
  int seen = 0;
  for (int i = 0; i < 20; i++) seen = m.add(100 + i, 100, 6);
  CHECK(seen == 100);
  // Pushed 3 mm away while still: half
  m.reset();
  for (int i = 0; i < 10; i++) seen = m.add(50, 47, 6);
  CHECK(seen == 50);
  // Let go: back to nothing within a second
  for (int i = 0; i < 100; i++) seen = m.add(50, 50, 6);
  CHECK(seen == 0);
  CHECK(m.add(NAN, 50, 6) == 0 && m.add(50, 40, 0) == 0);
  // The OSSM's own value, from 2.5: the highest of the last half second
  m.reset();
  CHECK(m.given(20, 1000) == 20 && m.given(64, 1010) == 64 && m.given(5, 1500) == 64 && m.given(5, 1520) == 5);
  CHECK(m.given(130, 1600) == 100 && m.given(NAN, 9000) == 100 && m.given(0, 9001) == 0);
}

static void testSelfStop() {
  SelfStop s;
  uint32_t t = 5000;
  auto run = [&](int ms, bool on, bool known, bool playing, bool off, bool fault = false) {
    int seen = 0;
    for (int i = 0; i < ms; i += 20) seen += s.add(on, known, playing, off, fault, t += 20);
    return seen;
  };
  // Plays, and a START that is answered before the OSSM tells it plays
  CHECK(run(5000, true, true, true, false) == 0);
  CHECK(run(800, true, true, false, false) == 0 && run(500, true, true, true, false) == 0);
  // Unknown is not stopped: STOP stays
  CHECK(run(9000, true, false, false, false) == 0 && !s.guards(t));
  // Paused itself, once; the caller then no longer thinks it runs
  CHECK(run(1000, true, true, false, false) == 1 && s.guards(t));
  CHECK(run(500, false, true, false, false) == 0 && s.guards(t));
  CHECK(run(600, false, true, false, false) == 0 && !s.guards(t));
  // The motor is off while the pattern plays: START may still be switching it on
  run(100, true, true, true, false);
  CHECK(run(2900, true, true, true, true) == 0 && run(200, true, true, true, true) == 1);
  // Not with an error
  run(100, true, true, true, false);
  CHECK(run(900, true, true, true, true, true) == 0 && run(200, true, true, true, true, true) == 1);
}

static void testImprov() {
  ImprovPacket packet;
  ImprovCredentials credentials{};
  auto rpc = [](const std::string &name, const std::string &password) {
    std::vector<uint8_t> bytes = {1, (uint8_t)(2 + name.size() + password.size()), (uint8_t)name.size()};
    bytes.insert(bytes.end(), name.begin(), name.end());
    bytes.push_back((uint8_t)password.size());
    bytes.insert(bytes.end(), password.begin(), password.end());
    uint8_t sum = 0;
    for (auto b : bytes) sum += b;
    bytes.push_back(sum);
    return bytes;
  };
  std::string name(32, 's'), pass(64, 'p');
  auto frame = rpc(name, pass);
  for (size_t split = 1; split < frame.size(); ++split) {
    CHECK(packet.feed(frame.data(), split, credentials) == ImprovPacket::More);
    CHECK(packet.feed(frame.data() + split, frame.size() - split, credentials) == ImprovPacket::Complete);
    CHECK(name == credentials.ssid && pass == credentials.password);
  }
  for (size_t i = 0; i < frame.size(); i += 20) {
    CHECK(packet.feed(frame.data() + i, std::min<size_t>(20, frame.size() - i), credentials) ==
          (i + 20 < frame.size() ? ImprovPacket::More : ImprovPacket::Complete));
  }
  uint8_t payload[OSSM_WIFI_PAYLOAD_MAX];
  CHECK(ossmWifiPayload(true, credentials.ssid, credentials.password, payload, sizeof(payload)) == sizeof(payload));
  CHECK(!memcmp(payload + 2, frame.data() + 2, sizeof(payload) - 2));
  frame.back() ^= 1;
  CHECK(packet.feed(frame.data(), frame.size(), credentials) == ImprovPacket::Invalid);
  for (auto bad : {rpc("", ""), rpc("bad", "short"), rpc(std::string("x\0y", 3), ""), rpc(name + "s", ""), rpc("x", pass + "p")})
    CHECK(packet.feed(bad.data(), bad.size(), credentials) == ImprovPacket::Invalid);
  uint8_t other[] = {2, 0, 2};
  CHECK(packet.feed(other, sizeof(other), credentials) == ImprovPacket::Unsupported);
  auto open = rpc("Open WiFi", "");
  CHECK(packet.feed(open.data(), open.size(), credentials) == ImprovPacket::Complete);
  CHECK(!strcmp(credentials.ssid, "Open WiFi") && !credentials.password[0]);
  CHECK(ossmNeedsWifiWrite("home:10.0.1.4", true, true));
  CHECK(!ossmNeedsWifiWrite("home:192.168.0.4", true, false));
  CHECK(ossmNeedsWifiWrite("home:unavailable", true, false));
  CHECK(ossmNeedsWifiWrite("direct", true, false));
  CHECK(ossmNeedsWifiWrite("home:connecting", false, false));
  CHECK(!ossmNeedsWifiWrite("direct", false, true));
}

int main(int argc, char **argv) {
  if (argc < 3) {
    fprintf(stderr, "usage: %s <out dir> <what the OSSM sends> [OSSM pattern names] [viewer expectations]\n", argv[0]);
    return 2;
  }
  writeRemoteVectors(argv[1]);
  writePayloads(argv[1]);
  testImprov();
  testPacketLayout();

  // What the OSSM sends: its own test's output, or the copy in test/vectors
  std::map<std::string, std::vector<uint8_t>> ossm = readVectors(argc > 2 ? readFile(argv[2]) : "");
  CHECK(ossm.count("heartbeat") && ossm.count("ack_on") && ossm.count("ack_off"));
  if (ossm.count("heartbeat") && ossm.count("ack_on") && ossm.count("ack_off")) {
    testLink(ossm);
    testFirmware(ossm);
    testDeviceLink(readFile("test/vectors/device_link_frames.txt"), ossm);
  }

  testWifi();
  testApps();
  testStart();

  testBluetooth();
  std::string ossmPatterns = argc > 3 && argv[3][0] ? readFile(argv[3]) : "";
  testUpdate();
  testOssmUpdate();
  testStreaming();
  testTorque(argc > 6 ? readFile(argv[6]) : "");
  testResistance();
  testBatteryFull();
  testPowerHold();
  testSelfStop();
  testBootTune(argv[1]);
  testPatterns(ossmPatterns, argc > 5 && argv[5][0] ? readFile(argv[5]) : "");
  testSensation(argc > 4 && argv[4][0] ? argv[4] : nullptr);

  printf("%d checks, %d failed\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
