#include "espnow_link.h"

#include <atomic>
#include <math.h>
#include <string.h>

static const uint8_t BROADCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

static EspNowRadio radio = {nullptr, nullptr};
// The OSSM's address once paired; written once by the WiFi task before
// `paired` is set
static uint8_t ossm[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static std::atomic<bool> paired{false};
static std::atomic<uint32_t> lastMessage{0};
static std::atomic<bool> heard{false};
static std::atomic<bool> ossmOn{false};
static std::atomic<float> maxSpeed{0.0f};
static std::atomic<float> travel{0.0f};
static std::atomic<float> pairingSpeed{0.0f};
static std::atomic<float> pairingTravel{0.0f};
static std::atomic<EspNowHeartbeat> heartbeatKind{EspNowHeartbeat::None};
// What the UI loop saw last
static bool wasConnected = false;

void espNowLinkBegin(const EspNowRadio &r) { radio = r; }

static bool sendPacket(const uint8_t mac[6], const struct_message &packet) {
  return radio.send != nullptr && radio.send(mac, (const uint8_t *)&packet, sizeof(packet));
}

static bool valid(float value) { return isfinite(value) && value > 0.0f; }

void espNowLinkReceive(const uint8_t mac[6], const uint8_t *data, int len, uint32_t nowMs) {
  struct_message packet;
  // Only whole packets; pairing only on a packet for a remote, then only
  // packets from that OSSM (whatever their target, as remote 2.2.0 took acks)
  if (!m5Decode(data, len, &packet)) return;
  if (paired ? memcmp(mac, ossm, 6) != 0 : packet.esp_target != M5_ID) return;

  if (!paired) {
    if (radio.replacePeer == nullptr || !radio.replacePeer(BROADCAST, mac)) return;
    memcpy(ossm, mac, 6);
    pairingSpeed = packet.esp_speed;
    pairingTravel = packet.esp_depth;
    paired = true;
    // Confirm, so the OSSM knows this remote
    sendPacket(ossm, m5HeartbeatPacket());
  }

  lastMessage = nowMs;
  heard = true;

  switch (packet.esp_command) {
    case CMD_ON: ossmOn = true; break;
    case CMD_OFF: ossmOn = false; break;
    case CMD_HEARTBEAT:
    case CMD_PATTERN_ENGINE:
      // ossm-rs marks its heartbeat (ossm_firmware.h)
      heartbeatKind = packet.esp_command == CMD_PATTERN_ENGINE ? EspNowHeartbeat::OssmRs : EspNowHeartbeat::Plain;
      // The limits can change, e.g. once the OSSM measured its travel when homing
      if (valid(packet.esp_speed)) maxSpeed = packet.esp_speed;
      if (valid(packet.esp_depth)) travel = packet.esp_depth;
      break;
    default: break;
  }
}

void espNowLinkHeartbeat() {
  sendPacket(paired ? ossm : BROADCAST, m5HeartbeatPacket());
}

void espNowLinkSearch() {
  if (!paired) sendPacket(BROADCAST, m5HeartbeatPacket());
}

bool espNowLinkSend(int32_t command, float value) {
  if (!paired) return false;
  return sendPacket(ossm, m5CommandPacket(command, value));
}

bool espNowLinkPaired() { return paired; }

bool espNowLinkConnected(uint32_t nowMs) {
  return paired && heard && nowMs - lastMessage < ESPNOW_LINK_TIMEOUT_MS;
}

bool espNowLinkTakeConnected(uint32_t nowMs) {
  bool connected = espNowLinkConnected(nowMs);
  bool found = connected && !wasConnected;
  if (!connected && wasConnected) {
    // The OSSM pauses when it loses the remote, and may restart
    ossmOn = false;
  }
  wasConnected = connected;
  return found;
}

bool espNowLinkOssmOn() { return ossmOn; }
float espNowLinkMaxSpeed() { return maxSpeed; }
float espNowLinkTravel() { return travel; }
float espNowLinkPairingSpeed() { return pairingSpeed; }
float espNowLinkPairingTravel() { return pairingTravel; }
EspNowHeartbeat espNowLinkHeartbeatKind() { return heartbeatKind; }

#ifdef M5_HOST_TEST
// A fresh remote, for test/
void espNowLinkResetForTest() {
  memset(ossm, 0xFF, sizeof(ossm));
  paired = false;
  lastMessage = 0;
  heard = false;
  ossmOn = false;
  maxSpeed = 0.0f;
  travel = 0.0f;
  pairingSpeed = 0.0f;
  pairingTravel = 0.0f;
  heartbeatKind = EspNowHeartbeat::None;
  wasConnected = false;
}
#endif
