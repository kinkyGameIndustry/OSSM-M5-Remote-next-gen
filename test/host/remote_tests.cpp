// Host tests of the remote's link code (no M5Stack needed): the ESP-NOW packet
// and link state machine, the Bluetooth payloads, the pattern list and the
// fourth value's names. Run test/run.sh, which also checks them against the
// ossm-rs firmware's own code when it finds it.
//
//   remote_tests <out dir> <what the OSSM sends> [OSSM pattern names] [viewer expectations]
//                [OSSM pattern list JSON]

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "espnow_link.h"
#include "language.h"
#include "m5_protocol.h"
#include "ossm_firmware.h"
#include "ossm_link_codec.h"
#include "sensation.h"

void espNowLinkResetForTest();

static int failures = 0;
static int checks = 0;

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
  espNowLinkBegin(EspNowRadio{fakeSend, fakeReplacePeer});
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

static void testLink(const std::map<std::string, std::vector<uint8_t>> &ossm) {
  const std::vector<uint8_t> &heartbeat = ossm.at("heartbeat");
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
  CHECK(!espNowLinkTakeConnected(2100));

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

  // The OSSM is gone (off, restarting, out of range): shown, and off
  CHECK(!espNowLinkTakeConnected(3200 + ESPNOW_LINK_TIMEOUT_MS));
  CHECK(!espNowLinkOssmOn());
  // Still paired: heartbeats keep going to it, so it finds the remote again
  sent.clear();
  espNowLinkHeartbeat();
  CHECK(sent.size() == 1 && memcmp(sent[0].mac, OSSM_MAC, 6) == 0);
  // Back (e.g. restarted and re-added the remote): settings are sent again
  receive(OSSM_MAC, heartbeat, 20000);
  CHECK(espNowLinkTakeConnected(20000));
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
  // Once paired, the OSSM's acks count whatever their target (as in 2.2.0)
  receive(OSSM_MAC, bytesOf(m5CommandPacket(CMD_ON, 0, 0)), 200);
  CHECK(espNowLinkOssmOn());
  // An ack before the first heartbeat says nothing about the firmware
  freshRemote();
  receive(OSSM_MAC, ossm.at("ack_on"), 100);
  CHECK(espNowLinkPaired() && espNowLinkHeartbeatKind() == H::None);
  receive(OSSM_MAC, ossm.at("heartbeat"), 200);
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
  fprintf(f, "service %s\npattern_list %s\nwifi_config %s\nwifi_status %s\ncontrol_code %s\naccess_key %s\n",
          OSSM_SERVICE_UUID, OSSM_PATTERN_LIST_UUID, OSSM_WIFI_CONFIG_UUID, OSSM_WIFI_STATUS_UUID,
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

// get_all_patterns_json() of ble-remote, for the engine's list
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
  CHECK(fallback.size() == 16);
  if (!ossmPatterns.empty()) {
    // The remote's copy is the OSSM's list, in its order
    std::vector<std::string> engine = split(ossmPatterns, '\n');
    CHECK(engine == fallback);
  }

  char names[512];
  std::string json = ossmJson.empty() ? patternJson(fallback) : ossmJson;
  ossmParsePatterns(json, names, sizeof(names));
  CHECK_EQ_STR(names, T_PATTERN_OPTIONS);
  // The roller keeps the OSSM's indices: a name that does not fit ends the list
  char small[20];
  ossmParsePatterns(json, small, sizeof(small));
  CHECK_EQ_STR(small, "Simple Stroke");
  ossmParsePatterns("[]", names, sizeof(names));
  CHECK(names[0] == '\0');
  ossmParsePatterns("[{\"name\":\"A\",\"idx\":0},{\"name\":\"B", names, sizeof(names));
  CHECK_EQ_STR(names, "A");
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

int main(int argc, char **argv) {
  if (argc < 3) {
    fprintf(stderr, "usage: %s <out dir> <what the OSSM sends> [OSSM pattern names] [viewer expectations]\n", argv[0]);
    return 2;
  }
  writeRemoteVectors(argv[1]);
  writePayloads(argv[1]);
  testPacketLayout();

  // What the OSSM sends: its own test's output, or the copy in test/vectors
  std::map<std::string, std::vector<uint8_t>> ossm = readVectors(argc > 2 ? readFile(argv[2]) : "");
  CHECK(ossm.count("heartbeat") && ossm.count("ack_on") && ossm.count("ack_off"));
  if (ossm.count("heartbeat") && ossm.count("ack_on") && ossm.count("ack_off")) {
    testLink(ossm);
    testFirmware(ossm);
  }

  testBluetooth();
  std::string ossmPatterns = argc > 3 && argv[3][0] ? readFile(argv[3]) : "";
  testPatterns(ossmPatterns, argc > 5 && argv[5][0] ? readFile(argv[5]) : "");
  testSensation(argc > 4 && argv[4][0] ? argv[4] : nullptr);

  printf("%d checks, %d failed\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
