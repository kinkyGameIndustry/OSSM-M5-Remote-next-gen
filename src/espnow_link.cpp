#include "espnow_link.h"

#include <atomic>
#include <math.h>
#include <mutex>
#include <string.h>

static const uint8_t BROADCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

static EspNowRadio radio = {};
// The OSSM's address once paired, or the only one to pair with (`expected`).
// Another one is written to the next place first, as other tasks may be
// sending to this one.
static uint8_t addresses[8][6];
static std::atomic<uint8_t> address{0};
static std::atomic<bool> expected{false};
static const uint8_t *ossm() { return addresses[address]; }
static void setOssm(const uint8_t mac[6]) {
  uint8_t next = (address + 1) % 8;
  memcpy(addresses[next], mac, 6);
  address = next;
}
static std::atomic<uint32_t> messages{0};
// Who answered; written by the WiFi task
static EspNowCandidate candidates[ESPNOW_CANDIDATES];
static int candidateCount = 0;
static std::mutex candidateLock;
static std::atomic<bool> paired{false};
static std::atomic<uint32_t> lastMessage{0};
static std::atomic<bool> heard{false};
static std::atomic<bool> ossmOn{false};
static std::atomic<float> maxSpeed{0.0f};
static std::atomic<float> travel{0.0f};
static std::atomic<float> pairingSpeed{0.0f};
static std::atomic<float> pairingTravel{0.0f};
static std::atomic<EspNowHeartbeat> heartbeatKind{EspNowHeartbeat::None};
// A heartbeat since the OSSM was found: `heartbeatKind` and the device link are
// those of the firmware it runs now
static std::atomic<bool> heartbeatSince{false};
// What the UI loop saw last
static bool wasConnected = false;
static bool resyncDue = false;

// The device link. `deviceLock` guards `device` and is never held while calling
// the radio: that may wait for the WiFi task, which takes this lock in
// espNowLinkReceive. `sendLock` keeps the commands in the order of their
// counters and is never taken in the WiFi task.
struct Stop {
  bool active;      // not confirmed yet
  bool repeating;   // false once it gave up
  bool due;         // send now
  bool warned;
  uint32_t since;   // the first press
  uint32_t pressed; // the last press
  uint32_t sentAt;
  uint32_t counter; // the first Off of this session, 0 for none
};
struct Device {
  bool link;
  uint32_t nonce;    // 0: pick a new one
  bool helloDue;     // send now
  uint32_t helloAt;
  uint32_t session;  // 0: none
  uint32_t counter;  // of the last command in this session
  uint32_t generation;
  DeviceStatus status;
  uint32_t statusAt;
  // The session before this one: its late statuses are not a new session
  uint32_t oldSession;
  uint32_t oldBoot;
  Stop stop;
};
// Notes that wait for the UI loop: a full list loses the oldest, as every one
// is sent more than once. With deviceLock.
static const int NOTES = 4;
static uint8_t notes[NOTES][DEVICE_NOTE_SIZE];
static int noteAt = 0, noteCount = 0;
static std::atomic<uint32_t> tickAt{0};
static Device device = {};
static std::mutex deviceLock;
static std::mutex sendLock;

void espNowLinkBegin(const EspNowRadio &r) { radio = r; }

static bool sendPacket(const uint8_t mac[6], const struct_message &packet) {
  return radio.send != nullptr && radio.send(mac, (const uint8_t *)&packet, sizeof(packet));
}

// Milliseconds from `then` to `now`. Tasks read the clock at slightly other
// moments: `then` may be a little later. More than that is a long time ago.
static uint32_t elapsed(uint32_t now, uint32_t then) {
  uint32_t ms = now - then;
  return ms > UINT32_MAX - 1000 ? 0 : ms;
}

// Forgets the session; the next hello gets a new nonce. With deviceLock.
static void dropSession() {
  if (device.session != 0) {
    device.oldSession = device.session;
    device.oldBoot = device.status.boot;
  }
  device.session = 0;
  device.counter = 0;
  device.nonce = 0;
  device.helloDue = true;
  noteCount = 0;
  // A pending stop goes on in the next session
  device.stop.counter = 0;
}

static bool deviceFresh(uint32_t nowMs) {
  return device.link && device.session != 0 && elapsed(nowMs, device.statusAt) <= DEVICE_STATUS_TIMEOUT_MS;
}

// Whether a heartbeat says the OSSM knows the device link
static void updateDeviceLink(const struct_message &packet) {
  if (packet.esp_command != CMD_HEARTBEAT && packet.esp_command != CMD_PATTERN_ENGINE) return;
  bool link = packet.esp_command == CMD_PATTERN_ENGINE && packet.esp_value >= 1.0f;
  std::lock_guard<std::mutex> lock(deviceLock);
  if (link == device.link) return;
  // Also when another firmware was flashed: back to the 36-byte commands
  dropSession();
  device.link = link;
}

static bool confirmedStill(const DeviceStatus &status) {
  switch (status.state) {
    case MachineState::Ready:
    case MachineState::Paused: return true;
    // Hides whether the rod still moves
    case MachineState::Fault: return !(status.flags & DEVICE_FLAG_MOVING);
    default: return false;
  }
}

// A status from the OSSM (WiFi task)
static void receiveStatus(const DeviceStatus &status, uint32_t nowMs) {
  std::lock_guard<std::mutex> lock(deviceLock);
  if (!device.link) return;
  if (status.nonce == 0 && status.session == 0) {
    // The OSSM has no session for this remote: say hello at once. Without one
    // already it stays once a second: an OSSM with no room for another remote
    // answers every hello like this.
    if (device.session != 0) dropSession();
    return;
  }
  if (status.nonce == 0 || status.nonce != device.nonce || status.session == 0) return;
  if (status.session == device.session && status.boot == device.status.boot) {
    if ((int32_t)(status.seq - device.status.seq) <= 0) return;  // overtaken, or twice
  } else {
    if (status.session == device.oldSession && status.boot == device.oldBoot) return;
    // A new session: the answer to a new nonce, or the OSSM restarted
    if (device.session != 0) {
      device.oldSession = device.session;
      device.oldBoot = device.status.boot;
    }
    device.session = status.session;
    device.counter = status.ack;  // 0
    device.generation++;
    device.stop.counter = 0;
    device.stop.due = true;
  }
  device.status = status;
  device.statusAt = nowMs;
  Stop &stop = device.stop;
  if (stop.active && confirmedStill(status) &&
      (!stop.repeating || (stop.counter != 0 && status.ack >= stop.counter))) {
    stop = {};
  }
}

static void addCandidate(const uint8_t mac[6], uint32_t nowMs) {
  std::lock_guard<std::mutex> lock(candidateLock);
  int at = 0, oldest = 0;
  for (; at < candidateCount && memcmp(candidates[at].mac, mac, 6) != 0; at++) {
    if (elapsed(nowMs, candidates[at].heardAt) > elapsed(nowMs, candidates[oldest].heardAt)) oldest = at;
  }
  if (at == ESPNOW_CANDIDATES) at = oldest;
  else if (at == candidateCount) candidateCount++;
  memcpy(candidates[at].mac, mac, 6);
  candidates[at].heardAt = nowMs;
}

int espNowLinkCandidates(EspNowCandidate out[ESPNOW_CANDIDATES], uint32_t nowMs) {
  std::lock_guard<std::mutex> lock(candidateLock);
  int count = 0;
  for (int i = 0; i < candidateCount; i++) {
    if (elapsed(nowMs, candidates[i].heardAt) < ESPNOW_CANDIDATE_MS) out[count++] = candidates[i];
  }
  return count;
}

static bool valid(float value) { return isfinite(value) && value > 0.0f; }

void espNowLinkReceive(const uint8_t mac[6], const uint8_t *data, int len, uint32_t nowMs) {
  DeviceStatus status;
  if (deviceLinkDecodeStatus(data, len, &status)) {
    if (!paired || memcmp(mac, ossm(), 6) != 0) return;
    addCandidate(mac, nowMs);
    lastMessage = nowMs;
    heard = true;
    messages++;
    receiveStatus(status, nowMs);
    return;
  }

  DeviceNote note;
  if (deviceLinkDecodeNote(data, len, &note)) {
    if (!paired || memcmp(mac, ossm(), 6) != 0) return;
    std::lock_guard<std::mutex> lock(deviceLock);
    if (device.session == 0 || note.session != device.session) return;
    if (noteCount == NOTES) {
      noteAt = (noteAt + 1) % NOTES;
      noteCount--;
    }
    memcpy(notes[(noteAt + noteCount++) % NOTES], data, DEVICE_NOTE_SIZE);
    return;
  }

  struct_message packet;
  // Only whole packets; pairing only on a packet for a remote, then only
  // packets from that OSSM (whatever their target, as remote 2.2.0 took acks)
  if (!m5Decode(data, len, &packet)) return;
  if (packet.esp_target == M5_ID) addCandidate(mac, nowMs);
  if ((paired || expected) && memcmp(mac, ossm(), 6) != 0) return;
  if (!paired && packet.esp_target != M5_ID) return;

  if (!paired) {
    if (radio.replacePeer == nullptr || !radio.replacePeer(BROADCAST, mac)) return;
    if (!expected) setOssm(mac);
    pairingSpeed = packet.esp_speed;
    pairingTravel = packet.esp_depth;
    // Before `paired`: from then on commands can be sent
    updateDeviceLink(packet);
    paired = true;
    // Confirm, so the OSSM knows this remote
    sendPacket(mac, m5HeartbeatPacket());
  } else {
    updateDeviceLink(packet);
  }

  lastMessage = nowMs;
  heard = true;
  messages++;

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
      heartbeatSince = true;
      break;
    default: break;
  }
}

static bool hasDeviceLink() {
  std::lock_guard<std::mutex> lock(deviceLock);
  return device.link;
}

static void sendHello(uint32_t nonce) {
  uint8_t frame[DEVICE_HELLO_SIZE];
  deviceLinkHello(nonce, frame);
  if (radio.send != nullptr) radio.send(ossm(), frame, sizeof(frame));
}

// Not a broadcast when it is known who should answer: another OSSM would take
// this remote for one of its own
static const uint8_t *searched() { return paired || expected ? ossm() : BROADCAST; }

void espNowLinkHeartbeat() {
  sendPacket(searched(), m5HeartbeatPacket());
  uint32_t nonce;
  {
    std::lock_guard<std::mutex> lock(deviceLock);
    // Without a session espNowLinkTick says hello
    nonce = device.link && device.session != 0 ? device.nonce : 0;
  }
  if (nonce != 0) sendHello(nonce);
}

// Off, in the session if there is one: the OSSM obeys it anyway
static void sendOff(uint32_t nowMs) {
  std::lock_guard<std::mutex> order(sendLock);
  uint32_t session, counter = 0;
  {
    std::lock_guard<std::mutex> lock(deviceLock);
    session = device.session;
    if (session != 0) {
      counter = device.counter + 1;
      // Before sending: the answer may come first
      if (device.stop.counter == 0) device.stop.counter = counter;
    }
  }
  uint8_t frame[DEVICE_COMMAND_SIZE];
  deviceLinkCommand(session, counter, CMD_OFF, 0.0f, frame);
  bool queued = radio.send != nullptr && radio.send(ossm(), frame, sizeof(frame));
  std::lock_guard<std::mutex> lock(deviceLock);
  bool same = session != 0 && device.session == session;
  if (!queued) {
    // Again at the next tick. Its counter goes to the next command, which must
    // not confirm this stop.
    if (same && device.stop.counter == counter) device.stop.counter = 0;
    return;
  }
  if (same) device.counter = counter;
  device.stop.due = false;
  device.stop.sentAt = nowMs;
}

static uint32_t newNonce() {
  uint32_t nonce = radio.random != nullptr ? radio.random() : 0;
  static uint32_t last = 0;
  // Never 0, and never the one it had
  while (nonce == 0 || nonce == last) nonce++;
  last = nonce;
  return nonce;
}

void espNowLinkTick(uint32_t nowMs) {
  tickAt = nowMs;
  if (!paired) return;
  uint32_t hello = 0;
  bool off = false, plainOff = false;
  {
    std::lock_guard<std::mutex> lock(deviceLock);
    Stop &stop = device.stop;
    if (!device.link) {
      // Another firmware now: it knows the 36-byte Off only
      plainOff = stop.active;
      stop = {};
    } else {
      if (device.session != 0 && !deviceFresh(nowMs)) dropSession();
      if (device.session == 0 && (device.helloDue || elapsed(nowMs, device.helloAt) >= DEVICE_HELLO_INTERVAL_MS)) {
        if (device.nonce == 0) device.nonce = newNonce();
        hello = device.nonce;
        device.helloDue = false;
        device.helloAt = nowMs;
      }
      if (stop.active) {
        if (elapsed(nowMs, stop.since) >= DEVICE_STOP_WARNING_MS) stop.warned = true;
        if (elapsed(nowMs, stop.pressed) >= DEVICE_STOP_GIVE_UP_MS) stop.repeating = false;
        off = stop.repeating && (stop.due || elapsed(nowMs, stop.sentAt) >= DEVICE_STOP_REPEAT_MS);
      }
    }
  }
  if (plainOff) sendPacket(ossm(), m5CommandPacket(CMD_OFF, 0.0f));
  if (off) sendOff(nowMs);
  if (hello != 0) sendHello(hello);
}

void espNowLinkStop(uint32_t nowMs) {
  if (!paired) return;
  bool link;
  {
    std::lock_guard<std::mutex> lock(deviceLock);
    link = device.link;
    if (link) {
      Stop &stop = device.stop;
      if (!stop.active) {
        stop = {};
        stop.active = true;
        stop.since = nowMs;
      }
      stop.repeating = true;
      stop.due = true;
      stop.pressed = nowMs;
    }
  }
  if (link) sendOff(nowMs);
  else sendPacket(ossm(), m5CommandPacket(CMD_OFF, 0.0f));
}

// One command in the session: `build` makes its frame and says how long it is
template <typename Build>
static uint32_t sendInSession(uint32_t generation, uint32_t nowMs, bool starts, Build build) {
  if (!paired) return 0;
  std::lock_guard<std::mutex> order(sendLock);
  uint32_t session, counter;
  uint8_t id[6];
  {
    std::lock_guard<std::mutex> lock(deviceLock);
    if (!deviceFresh(nowMs) || device.generation != generation) return 0;
    if (starts && device.stop.active) return 0;
    session = device.session;
    counter = device.counter + 1;
    memcpy(id, device.status.deviceId, sizeof(id));
  }
  uint8_t frame[DEVICE_RENAME_SIZE];
  const size_t len = build(session, counter, id, frame);
  if (len == 0 || radio.send == nullptr || !radio.send(ossm(), frame, len)) return 0;
  std::lock_guard<std::mutex> lock(deviceLock);
  if (device.session != session) return 0;
  device.counter = counter;
  return counter;
}

uint32_t espNowLinkCommand(int32_t command, float value, uint32_t generation, uint32_t nowMs) {
  return sendInSession(generation, nowMs, command == CMD_ON || command == DEVICE_CMD_TAKE_OVER,
                       [&](uint32_t session, uint32_t counter, const uint8_t *id, uint8_t *frame) -> size_t {
    deviceLinkCommand(session, counter, command, value, frame);
    if (!deviceLinkNeedsProof(command) || radio.prove == nullptr) return DEVICE_COMMAND_SIZE;
    uint8_t data[DEVICE_PROOF_DATA_SIZE];
    deviceLinkProofData(id, frame, data);
    return radio.prove(data, sizeof(data), frame + DEVICE_COMMAND_SIZE) ? DEVICE_PROVEN_COMMAND_SIZE : DEVICE_COMMAND_SIZE;
  });
}

uint32_t espNowLinkRename(const char *name, uint32_t generation, uint32_t nowMs) {
  return sendInSession(generation, nowMs, false, [&](uint32_t session, uint32_t counter, const uint8_t *id, uint8_t *frame) -> size_t {
    if (!deviceLinkRename(session, counter, name, frame)) return 0;
    uint8_t data[DEVICE_RENAME_DATA_SIZE], proof[DEVICE_PROOF_SIZE];
    deviceLinkRenameData(id, frame, data);
    if (radio.prove != nullptr && radio.prove(data, sizeof(data), proof)) memcpy(frame + DEVICE_COMMAND_SIZE, proof, sizeof(proof));
    return DEVICE_RENAME_SIZE;
  });
}

bool espNowLinkTakeNote(uint8_t note[DEVICE_NOTE_SIZE]) {
  std::lock_guard<std::mutex> lock(deviceLock);
  if (noteCount == 0) return false;
  memcpy(note, notes[noteAt], DEVICE_NOTE_SIZE);
  noteAt = (noteAt + 1) % NOTES;
  noteCount--;
  return true;
}

EspNowDevice espNowLinkDevice(uint32_t nowMs) {
  std::lock_guard<std::mutex> lock(deviceLock);
  EspNowDevice out = {};
  out.link = device.link;
  out.known = deviceFresh(nowMs);
  out.generation = device.generation;
  if (out.known) out.status = device.status;
  if (device.link) {
    out.stopping = device.stop.active;
    out.stopNotConfirmed = device.stop.active && device.stop.warned;
  }
  return out;
}

void espNowLinkSearch() {
  if (!paired) sendPacket(searched(), m5SearchPacket());
}

void espNowLinkSearchAll() { sendPacket(BROADCAST, m5SearchPacket()); }

void espNowLinkProbe(uint32_t nowMs) {
  uint32_t nonce = 0;
  if (paired) {
    std::lock_guard<std::mutex> lock(deviceLock);
    if (device.link) {
      if (device.nonce == 0) device.nonce = newNonce();
      nonce = device.nonce;
      device.helloDue = false;
      device.helloAt = nowMs;
    }
  }
  // Also with a hello: an OSSM that got other firmware only answers this
  sendPacket(searched(), m5SearchPacket());
  if (nonce != 0) sendHello(nonce);
}

uint32_t espNowLinkMessages() { return messages; }

static bool addPeer(const uint8_t from[6], const uint8_t to[6]) {
  return radio.replacePeer != nullptr && radio.replacePeer(from, to);
}

void espNowLinkExpect(const uint8_t *mac) {
  if (paired || mac == nullptr || !addPeer(BROADCAST, mac)) return;
  setOssm(mac);
  expected = true;
}

bool espNowLinkIdentity(uint8_t mac[6]) {
  if (!paired && !expected) return false;
  memcpy(mac, ossm(), 6);
  return true;
}

void espNowLinkPair(const uint8_t *mac) {
  uint8_t before[6];
  if (espNowLinkIdentity(before)) {
    if (mac != nullptr && memcmp(mac, before, 6) == 0) {
      espNowLinkProbe(tickAt);
      return;
    }
    addPeer(before, BROADCAST);
  }
  // Nothing of the one before may count for the next
  paired = false;
  expected = false;
  heard = false;
  ossmOn = false;
  heartbeatSince = false;
  heartbeatKind = EspNowHeartbeat::None;
  maxSpeed = travel = pairingSpeed = pairingTravel = 0.0f;
  {
    std::lock_guard<std::mutex> lock(deviceLock);
    uint32_t generation = device.generation;
    device = {};
    device.generation = generation;
    noteCount = 0;
  }
  espNowLinkExpect(mac);
  espNowLinkSearch();
}

bool espNowLinkSend(int32_t command, float value) {
  if (!paired) return false;
  if (hasDeviceLink()) {
    if (command != CMD_OFF) return false;
    espNowLinkStop(tickAt);
    return true;
  }
  return sendPacket(ossm(), m5CommandPacket(command, value));
}

bool espNowLinkPaired() { return paired; }

bool espNowLinkConnected(uint32_t nowMs) {
  return paired && heard && elapsed(nowMs, lastMessage) < ESPNOW_LINK_TIMEOUT_MS;
}

bool espNowLinkTakeConnected(uint32_t nowMs) {
  bool connected = espNowLinkConnected(nowMs);
  bool found = connected && !wasConnected;
  if (!connected && wasConnected) {
    // The OSSM pauses when it loses the remote, and may restart
    ossmOn = false;
    heartbeatSince = false;
    resyncDue = false;
  }
  if (found) resyncDue = true;
  wasConnected = connected;
  return found;
}

bool espNowLinkTakeResync() {
  if (!resyncDue || !heartbeatSince) return false;
  resyncDue = false;
  return !hasDeviceLink();
}

bool espNowLinkOssmOn() { return ossmOn; }
void espNowLinkOssmStopped() { ossmOn = false; }

bool espNowLinkRunning(uint32_t nowMs) {
  std::unique_lock<std::mutex> lock(deviceLock);
  if (!device.link) return ossmOn;
  const DeviceStatus &last = device.status;
  bool runs = device.stop.active || last.state == MachineState::Active || last.state == MachineState::Homing ||
              (last.flags & DEVICE_FLAG_MOVING);
  lock.unlock();
  return runs && espNowLinkConnected(nowMs);
}
float espNowLinkMaxSpeed() { return maxSpeed; }
float espNowLinkTravel() { return travel; }
float espNowLinkPairingSpeed() { return pairingSpeed; }
float espNowLinkPairingTravel() { return pairingTravel; }
EspNowHeartbeat espNowLinkHeartbeatKind() { return heartbeatKind; }

#ifdef M5_HOST_TEST
// A fresh remote, for test/
void espNowLinkResetForTest() {
  memset(addresses, 0xFF, sizeof(addresses));
  address = 0;
  expected = false;
  messages = 0;
  candidateCount = 0;
  paired = false;
  lastMessage = 0;
  heard = false;
  ossmOn = false;
  maxSpeed = 0.0f;
  travel = 0.0f;
  pairingSpeed = 0.0f;
  pairingTravel = 0.0f;
  heartbeatKind = EspNowHeartbeat::None;
  heartbeatSince = false;
  wasConnected = false;
  resyncDue = false;
  device = {};
  noteCount = 0;
  tickAt = 0;
}
#endif
