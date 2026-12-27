// The device link: every example frame of the contract (docs/device-link.md in
// ossm-rs), and the remote's side of it against a small machine that follows
// that page. Part of remote_tests, see test/run.sh.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "device_link.h"
#include "espnow_link.h"
#include "limit_tries.h"
#include "machine_settings.h"
#include "machine_view.h"
#include "sha256.h"

void espNowLinkResetForTest();
extern int failures;
extern int checks;

#define CHECK(cond)                                                       \
  do {                                                                    \
    checks++;                                                             \
    if (!(cond)) {                                                        \
      failures++;                                                         \
      fprintf(stderr, "%s:%d: FAILED: %s\n", __FILE__, __LINE__, #cond); \
    }                                                                     \
  } while (0)
#define CHECK_STR(a, b) CHECK(std::string(a) == std::string(b))

using Bytes = std::vector<uint8_t>;
using S = MachineSetting;

// ---- The example frames ----

struct Frame {
  Bytes bytes;
  std::map<std::string, double> fields;
};

static std::map<std::string, Frame> readFrames(const std::string &text) {
  std::map<std::string, Frame> out;
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') continue;
    std::istringstream words(line);
    std::string name, data, field;
    words >> name >> data;
    Frame frame;
    for (size_t i = 0; i + 1 < data.size(); i += 2) {
      frame.bytes.push_back((uint8_t)strtol(data.substr(i, 2).c_str(), nullptr, 16));
    }
    while (words >> field) {
      size_t is = field.find('=');
      frame.fields[field.substr(0, is)] = atof(field.substr(is + 1).c_str());
    }
    out[name] = frame;
  }
  return out;
}

static void testFrames(const std::map<std::string, Frame> &frames) {
  int hellos = 0, commands = 0, statuses = 0, notes = 0;
  for (const auto &entry : frames) {
    const Frame &f = entry.second;
    auto field = [&](const char *name) {
      CHECK(f.fields.count(name) == 1);
      return f.fields.count(name) ? f.fields.at(name) : -1e9;
    };
    DeviceStatus s;
    bool decoded = deviceLinkDecodeStatus(f.bytes.data(), (int)f.bytes.size(), &s);
    int kind = (int)field("kind");
    CHECK(decoded == (kind == 3));
    CHECK(f.bytes.size() != sizeof(struct_message));
    if (kind == 1) {
      hellos++;
      uint8_t out[DEVICE_HELLO_SIZE];
      deviceLinkHello((uint32_t)field("nonce"), out);
      CHECK(f.fields.size() == 3);
      // The others are of older remotes
      CHECK((Bytes(out, out + sizeof(out)) == f.bytes) == (entry.first == "hello_take_over"));
      CHECK((field("features") == DEVICE_FEATURES_REMOTE) == (entry.first == "hello_take_over"));
    } else if (kind == 2) {
      commands++;
      const bool proven = f.fields.count("proof") == 1;
      if ((int)field("command") == DEVICE_CMD_RENAME) {
        uint8_t out[DEVICE_RENAME_SIZE];
        CHECK(f.fields.size() == (proven ? 7u : 6u));
        CHECK(deviceLinkRename((uint32_t)field("session"), (uint32_t)field("counter"), field("named") ? "Bedroom" : "", out));
        if (proven) {
          std::vector<uint8_t> key;
          for (int i = 0; i < 32; i++) key.push_back((uint8_t)i);
          const uint8_t id[6] = {0x24, 0x58, 0x7c, 0x7c, 0x42, 0xab};
          uint8_t data[DEVICE_RENAME_DATA_SIZE];
          deviceLinkRenameData(id, out, data);
          const std::vector<uint8_t> proof = hmacSha256(key, data, sizeof(data));
          memcpy(out + DEVICE_COMMAND_SIZE, proof.data(), DEVICE_PROOF_SIZE);
        }
        CHECK(Bytes(out, out + sizeof(out)) == f.bytes);
        continue;
      }
      uint8_t out[DEVICE_PROVEN_COMMAND_SIZE];
      deviceLinkCommand((uint32_t)field("session"), (uint32_t)field("counter"), (int32_t)field("command"),
                        (float)field("value"), out);
      CHECK(f.fields.size() == (proven ? 6u : 5u));
      CHECK(deviceLinkNeedsProof((int32_t)field("command")) == proven);
      if (proven) {
        // The access key of the examples
        std::vector<uint8_t> key;
        for (int i = 0; i < 32; i++) key.push_back((uint8_t)i);
        const uint8_t id[6] = {0x24, 0x58, 0x7c, 0x7c, 0x42, 0xab};
        uint8_t data[DEVICE_PROOF_DATA_SIZE];
        deviceLinkProofData(id, out, data);
        const std::vector<uint8_t> proof = hmacSha256(key, data, sizeof(data));
        memcpy(out + DEVICE_COMMAND_SIZE, proof.data(), DEVICE_PROOF_SIZE);
      }
      CHECK(Bytes(out, out + (proven ? DEVICE_PROVEN_COMMAND_SIZE : DEVICE_COMMAND_SIZE)) == f.bytes);
    } else if (kind == 4 || kind == 5) {
      notes++;
      DeviceNote n;
      CHECK(f.bytes.size() == DEVICE_NOTE_SIZE && deviceLinkDecodeNote(f.bytes.data(), (int)f.bytes.size(), &n));
      CHECK(n.app == (kind == 5) && n.session == field("session") && n.seq == field("seq") && n.number == field("number"));
      CHECK_STR(n.name, n.number ? "OST on laptop" : "");
      if (n.app) {
        CHECK(n.place == field("place") && n.count == field("count") && n.minutes == field("minutes"));
        CHECK(n.connected + 2 * n.mayControl == field("flags") && f.fields.size() == 8);
      } else {
        CHECK(n.code == field("code") && (int)n.ask == field("ask") && n.seconds == field("seconds"));
        CHECK(n.window == field("window") && (int)n.last == field("last") && f.fields.size() == 9);
      }
      std::vector<uint8_t> key;
      for (int i = 0; i < 32; i++) key.push_back((uint8_t)i);
      const uint8_t id[6] = {0x24, 0x58, 0x7c, 0x7c, 0x42, 0xab};
      uint8_t data[DEVICE_NOTE_DATA_SIZE];
      deviceLinkNoteData(id, f.bytes.data(), data);
      const std::vector<uint8_t> proof = hmacSha256(key, data, sizeof(data));
      CHECK(memcmp(proof.data(), &f.bytes[DEVICE_NOTE_SIZE - DEVICE_PROOF_SIZE], DEVICE_PROOF_SIZE) == 0);
      CHECK(!deviceLinkDecodeNote(f.bytes.data(), DEVICE_NOTE_SIZE - 1, &n));
    } else if (decoded) {
      statuses++;
      // Every field of the file is one of these
      const bool wifi = f.fields.count("channel");
      const bool named = f.fields.count("named");
      CHECK(f.fields.size() == 19u + 2 * wifi + named);
      CHECK_STR(s.name, named && field("named") ? "Bedroom" : "");
      CHECK(f.bytes.size() == (named ? DEVICE_NAMED_STATUS_SIZE : entry.first == "status_longer" ? 60 : DEVICE_STATUS_SIZE));
      CHECK(s.channel == (wifi ? field("channel") : 0) && s.network == (wifi ? field("network") : 0));
      const uint8_t id[6] = {0x24, 0x58, 0x7c, 0x7c, 0x42, 0xab};
      CHECK(memcmp(s.deviceId, id, 6) == 0);
      CHECK(s.features == field("features") && (int)s.state == field("state") && (int)s.fault == field("fault"));
      CHECK(s.boot == field("boot") && s.nonce == field("nonce") && s.session == field("session"));
      CHECK(s.seq == field("seq") && s.ack == field("ack") && (int)s.result == field("result"));
      CHECK((int)s.op == field("operator") && s.flags == field("flags") && s.pattern == field("pattern"));
      CHECK(s.maxSpeed == field("max_speed") && s.travel == field("travel") && s.speed == field("speed"));
      CHECK(s.depth == field("depth") && s.stroke == field("stroke") && s.sensation == field("sensation"));
    }
  }
  CHECK(hellos == 3 && commands == 23 && statuses >= 16 && notes == 7);

  // Not a status: too short, another magic, version or kind
  DeviceStatus s;
  Bytes good = frames.at("status_first").bytes;
  CHECK(!deviceLinkDecodeStatus(good.data(), DEVICE_STATUS_SIZE - 1, &s));
  CHECK(!deviceLinkDecodeStatus(nullptr, DEVICE_STATUS_SIZE, &s));
  for (int at : {0, 3, 4, 5}) {
    Bytes bad = good;
    bad[at]++;
    CHECK(!deviceLinkDecodeStatus(bad.data(), (int)bad.size(), &s));
  }
  // A name: not when half of it is missing, or it has what the screen has not
  Bytes called = frames.at("status_named").bytes;
  CHECK(deviceLinkDecodeStatus(called.data(), (int)called.size() - 1, &s) && !s.name[0]);
  for (uint8_t odd : {0x01, 0x22, 0x5c, 0xc3}) {
    called[DEVICE_STATUS_SIZE + 3] = odd;
    CHECK(deviceLinkDecodeStatus(called.data(), (int)called.size(), &s) && !s.name[0]);
  }
  memset(&called[DEVICE_STATUS_SIZE], 'W', DEVICE_OWN_NAME_SIZE);
  CHECK(deviceLinkDecodeStatus(called.data(), (int)called.size(), &s) && strlen(s.name) == DEVICE_OWN_NAME_MAX);
  char full[DEVICE_FULL_NAME_SIZE];
  deviceLinkFullName(s.deviceId, s.name, full);
  CHECK_STR(full, "WWWWWWWWWWWWWWWWWWWW \u2022 42AB");
  deviceLinkFullName(s.deviceId, "", full);
  CHECK_STR(full, "OSSM 42AB");
  // Codes of later firmware
  Bytes later = good;
  later[14] = 9;
  later[15] = 77;
  later[37] = 42;
  CHECK(deviceLinkDecodeStatus(later.data(), (int)later.size(), &s));
  CHECK(s.state == MachineState::Unknown && s.op == MachineOperator::App);
  CHECK(machineFaultText(s.fault)[0] != '\0');
}

// ---- A machine that follows the contract ----

struct Command {
  uint32_t session, counter;
  int32_t command;
  float value;
  uint32_t at;
};

static const uint8_t MAC[6] = {0x24, 0x58, 0x7c, 0x7c, 0x42, 0xab};
static Bytes heartbeatBytes;
static uint32_t now;
static std::vector<Command> commands;   // as they were sent
static Bytes lastRename;
static std::vector<uint32_t> hellos;    // their nonces
static int legacyCommands;              // 36-byte ones that are no heartbeat
static int legacyHeartbeats;
static bool radioUp;     // the remote can queue packets
static bool toMachine;   // they arrive
static bool toRemote;
static uint32_t nextRandom;

static uint32_t get32(const uint8_t *b) { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }
static void put(Bytes &b, size_t at, uint32_t v, int size) {
  for (int i = 0; i < size; i++) b[at + i] = (uint8_t)(v >> (8 * i));
}

struct Machine {
  uint32_t boot = 100, session = 0, nonce = 0, seq = 0, ack = 0, lastSession = 500;
  uint8_t result = 0, state = 1, fault = 0, op = 0;
  uint16_t flags = 2;
  int pattern = 4, maxSpeed = 600, travel = 1836;
  int safeSpeed = 100000;  // its safety limit
  int speed = 1500, depth = 1346, stroke = 900, sensation = -400;
  bool obeysOff = true;
  bool full = false;  // no room for another session
  std::vector<int32_t> applied;
  uint32_t statusAt = 0;

  Bytes status() {
    Bytes b(DEVICE_STATUS_SIZE, 0);
    memcpy(b.data(), "OSSM", 4);
    b[4] = 1;
    b[5] = 3;
    put(b, 6, 31, 2);
    memcpy(&b[8], MAC, 6);
    b[14] = state;
    b[15] = fault;
    put(b, 16, boot, 4);
    put(b, 20, nonce, 4);
    put(b, 24, session, 4);
    put(b, 28, session ? ++seq : 0, 4);
    put(b, 32, ack, 4);
    b[36] = result;
    b[37] = op;
    put(b, 38, flags, 2);
    b[40] = (uint8_t)pattern;
    put(b, 44, (uint32_t)maxSpeed, 2);
    put(b, 46, (uint32_t)travel, 2);
    put(b, 48, (uint32_t)speed, 2);
    put(b, 50, (uint32_t)depth, 2);
    put(b, 52, (uint32_t)stroke, 2);
    put(b, 54, (uint32_t)sensation, 2);
    return b;
  }
  void send() {
    statusAt = now;
    Bytes b = status();
    if (toRemote) espNowLinkReceive(MAC, b.data(), (int)b.size(), now);
  }
  void hello(uint32_t n) {
    if (full) return send();
    if (session == 0 || n != nonce) {
      session = ++lastSession;
      nonce = n;
      seq = ack = 0;
      result = 0;
    }
    send();
  }
  void command(const Command &c) {
    if (c.command == CMD_OFF && obeysOff) {
      applied.push_back(CMD_OFF);
      if (state == 2 || state == 3) state = 4;
      flags &= ~1;
    }
    if (session == 0 || c.session != session) {
      result = 1;
      send();
      return;
    }
    if (c.counter <= ack) return;
    ack = c.counter;
    result = 0;
    if (c.command != CMD_OFF) applied.push_back(c.command);
    int tenths = (int)(c.value * 10);
    switch (c.command) {
      case CMD_ON: state = 3; op = 1; flags |= 5; break;
      // Rounding on the way through the engine
      case CMD_SPEED:
        speed = tenths > 0 ? tenths - 1 : 0;
        if (speed > safeSpeed) speed = safeSpeed;
        break;
      case CMD_DEPTH: depth = tenths > 0 ? tenths - 1 : 0; break;
      case CMD_STROKE: stroke = tenths + 1; break;
      case CMD_SENSATION: sensation = tenths; break;
      case CMD_PATTERN_ENGINE: pattern = (int)c.value; break;
    }
    send();
  }
  void restart() {
    boot++;
    session = nonce = seq = ack = 0;
    lastSession += 1000;
    state = 1;
    op = 0;
    flags = 2;
    applied.clear();
  }
};
static Machine machine;

static bool send(const uint8_t mac[6], const uint8_t *data, size_t len) {
  if (!radioUp) return false;
  if (len == sizeof(struct_message)) {
    struct_message p;
    memcpy(&p, data, len);
    if (p.esp_command == CMD_HEARTBEAT) legacyHeartbeats++;
    else legacyCommands++;
    return true;
  }
  CHECK(memcmp(mac, MAC, 6) == 0);
  if (data[5] == 1) {
    CHECK(len == DEVICE_HELLO_SIZE);
    hellos.push_back(get32(data + 8));
    if (toMachine) machine.hello(hellos.back());
  } else {
    CHECK(data[5] == 2 && (len == DEVICE_COMMAND_SIZE || (len == DEVICE_RENAME_SIZE && get32(data + 16) == DEVICE_CMD_RENAME)));
    if (len == DEVICE_RENAME_SIZE) lastRename = Bytes(data, data + len);
    Command c;
    c.session = get32(data + 8);
    c.counter = get32(data + 12);
    c.command = (int32_t)get32(data + 16);
    memcpy(&c.value, data + 20, 4);
    c.at = now;
    commands.push_back(c);
    if (toMachine) machine.command(c);
  }
  return true;
}
static bool replacePeer(const uint8_t *, const uint8_t *) { return true; }
static uint32_t testRandom() { return nextRandom++; }

static void begin(const char *what) {
  if (getenv("VERBOSE")) printf("device link: %s\n", what);
  espNowLinkResetForTest();
  espNowLinkBegin(EspNowRadio{send, replacePeer, testRandom});
  machine = Machine();
  commands.clear();
  hellos.clear();
  legacyCommands = legacyHeartbeats = 0;
  radioUp = toMachine = toRemote = true;
  now = 1000;
}

static void heartbeat() { espNowLinkReceive(MAC, heartbeatBytes.data(), (int)heartbeatBytes.size(), now); }

// Time passes as in the remote's task; the machine reports every second
static void run(uint32_t ms) {
  for (uint32_t end = now + ms; now < end;) {
    now += ESPNOW_TICK_MS;
    if (machine.session != 0 && now - machine.statusAt >= 1000) machine.send();
    if (now % 5000 == 0) {
      espNowLinkHeartbeat();
      if (toRemote) heartbeat();
    }
    espNowLinkTick(now);
  }
}

static void connect(const char *what) {
  begin(what);
  heartbeat();
  run(100);
  CHECK(espNowLinkDevice(now).known);
}

static EspNowDevice dev() { return espNowLinkDevice(now); }
static uint32_t command(int32_t c, float v = 0) { return espNowLinkCommand(c, v, dev().generation, now); }
static int count(int32_t c) {
  int n = 0;
  for (const Command &sent : commands) n += sent.command == c;
  return n;
}

static void testHello() {
  begin("hello");
  nextRandom = 0;  // 0 is no nonce
  CHECK(!dev().link);
  toMachine = false;
  heartbeat();
  CHECK(dev().link && !dev().known && hellos.empty());
  CHECK(command(CMD_SPEED, 100) == 0 && commands.empty());
  CHECK(!espNowLinkSend(CMD_SPEED, 100) && legacyCommands == 0);
  // The same nonce every second until the machine answers
  run(3000);
  CHECK(hellos.size() == 3 && hellos[0] != 0 && hellos[0] == hellos[1] && hellos[1] == hellos[2]);
  toMachine = true;
  run(500);
  CHECK(hellos.size() == 4 && dev().known && dev().generation == 1);
  // Then with each heartbeat
  hellos.clear();
  legacyHeartbeats = 0;
  run(20000);
  CHECK(hellos.size() == 4 && legacyHeartbeats == 4 && dev().generation == 1 && dev().known);
  // It never resyncs its own settings
  CHECK(espNowLinkTakeConnected(now) && !espNowLinkTakeResync());

  // Commands count from 1
  CHECK(command(CMD_SPEED, 150) == 1 && command(CMD_DEPTH, 135) == 2);
  CHECK(commands[0].session == machine.session && commands[1].counter == 2 && commands[1].value == 135);
  // Not queued: not counted
  radioUp = false;
  CHECK(command(CMD_SPEED, 160) == 0);
  radioUp = true;
  CHECK(command(CMD_SPEED, 170) == 3);
  // A name counts along, with zeros for the proof this remote cannot give
  CHECK(espNowLinkRename("Bedroom", dev().generation, now) == 4);
  CHECK(lastRename.size() == DEVICE_RENAME_SIZE && !memcmp(&lastRename[DEVICE_PROVEN_COMMAND_SIZE], "Bedroom\0", 8));
  for (int i = 0; i < DEVICE_PROOF_SIZE; i++) CHECK(lastRename[DEVICE_COMMAND_SIZE + i] == 0);
  CHECK(espNowLinkRename("not \"this\"", dev().generation, now) == 0);
  CHECK(espNowLinkRename("Bedroom", dev().generation - 1, now) == 0);
  CHECK(command(CMD_SPEED, 180) == 5);
  // One meant for another session is dropped
  CHECK(espNowLinkCommand(CMD_ON, 0, dev().generation - 1, now) == 0);
  CHECK(legacyCommands == 0);
}

static void testNoRoom() {
  // Too many remotes: every hello is answered with "no session"
  begin("no room");
  machine.full = true;
  heartbeat();
  run(5000);
  CHECK(hellos.size() >= 5 && hellos.size() <= 6 && !dev().known);
  // Stop works anyway
  machine.state = 3;
  espNowLinkStop(now);
  CHECK(machine.state == 4);
  machine.full = false;
  run(1100);
  CHECK(dev().known && !dev().stopping);
}

static void testStatusOrder() {
  connect("order of statuses");
  run(100);
  toRemote = false;
  machine.speed = 1000;
  Bytes first = machine.status();
  machine.speed = 2000;
  Bytes second = machine.status();
  auto receive = [](const Bytes &b) { espNowLinkReceive(MAC, b.data(), (int)b.size(), now); };
  receive(second);
  CHECK(dev().status.speed == 2000);
  receive(first);  // overtaken
  CHECK(dev().status.speed == 2000);
  receive(second);  // twice: says nothing new, also not about the time
  now += DEVICE_STATUS_TIMEOUT_MS;
  CHECK(dev().known);
  receive(second);
  now += 1;
  CHECK(!dev().known);
  // Another remote's status, another OSSM's, or a broken one
  connect("statuses for others");
  uint32_t speed = dev().status.speed;
  machine.speed = 3000;
  Bytes other = machine.status();
  Bytes nonce = other;
  nonce[20]++;
  receive(nonce);
  const uint8_t otherMac[6] = {1, 2, 3, 4, 5, 6};
  espNowLinkReceive(otherMac, other.data(), (int)other.size(), now);
  espNowLinkReceive(MAC, other.data(), DEVICE_STATUS_SIZE - 1, now);
  CHECK(dev().status.speed == speed);
  // Longer than this remote knows
  other.resize(80);
  receive(other);
  CHECK(dev().status.speed == 3000);
}

static void testLossAndRestart() {
  connect("lost and back");
  uint32_t nonce = hellos.back(), session = machine.session;
  toRemote = toMachine = false;
  uint32_t lastStatus = machine.statusAt;
  // Known for 3 seconds after the last status, then unknown and no commands
  now = lastStatus + DEVICE_STATUS_TIMEOUT_MS;
  CHECK(dev().known);
  now++;
  CHECK(!dev().known && command(CMD_SPEED, 200) == 0);
  run(5000);
  CHECK(!dev().known && commands.empty());
  CHECK(hellos.back() != nonce);
  // Late packets of the old session do not bring it back
  machine.speed = 4000;
  Bytes late = machine.status();
  espNowLinkReceive(MAC, late.data(), (int)late.size(), now);
  CHECK(!dev().known);
  toRemote = toMachine = true;
  run(1100);
  CHECK(dev().known && dev().generation == 2 && machine.session != session);
  // Nothing was kept for later
  CHECK(commands.empty() && machine.applied.empty());
  CHECK(command(CMD_SPEED, 210) == 1);

  // The machine restarts and says so to the next command
  connect("machine restart, noticed by a command");
  CHECK(command(CMD_SPEED, 150) == 1);
  machine.restart();
  command(CMD_ON);
  CHECK(commands.back().command == CMD_ON);
  CHECK(machine.applied.empty() && machine.state == 1);
  CHECK(!dev().known);
  run(100);
  CHECK(dev().known && dev().generation == 2 && dev().status.boot == machine.boot);
  CHECK(machine.applied.empty());
  CHECK(command(CMD_ON) == 1 && machine.state == 3);

  // ... or to the hello with a heartbeat: another boot, the same nonce
  connect("machine restart, noticed by a hello");
  command(CMD_SPEED, 150);
  machine.restart();
  uint32_t oldNonce = hellos.back();
  machine.hello(oldNonce);
  CHECK(dev().known && dev().generation == 2 && dev().status.nonce == oldNonce);
  CHECK(command(CMD_SPEED, 120) == 1);
  // A status from before the restart comes late
  Bytes before = machine.status();
  put(before, 16, machine.boot - 1, 4);
  put(before, 24, machine.lastSession - 1001, 4);
  put(before, 28, 99, 4);
  espNowLinkReceive(MAC, before.data(), (int)before.size(), now);
  CHECK(dev().status.boot == machine.boot && dev().generation == 2);

  // The remote restarts: a new nonce, so counting starts again
  connect("remote restart");
  command(CMD_SPEED, 150);
  command(CMD_SPEED, 151);
  uint32_t before2 = machine.session;
  espNowLinkResetForTest();
  heartbeat();
  run(100);
  CHECK(dev().known && machine.session != before2);
  CHECK(command(CMD_SPEED, 100) == 1 && machine.speed == 999);

  // Another firmware was flashed: 36-byte commands again, no new frames
  connect("firmware without the device link");
  struct_message old;
  memcpy(&old, heartbeatBytes.data(), sizeof(old));
  old.esp_value = 0;
  espNowLinkReceive(MAC, (const uint8_t *)&old, sizeof(old), now);
  hellos.clear();
  CHECK(!dev().link && espNowLinkSend(CMD_SPEED, 100) && legacyCommands == 1);
  now += 60;
  espNowLinkHeartbeat();
  espNowLinkTick(now + 5000);
  CHECK(hellos.empty() && commands.empty());
}

static void testStop() {
  connect("stop");
  command(CMD_ON);
  CHECK(machine.state == 3);
  espNowLinkStop(now);
  CHECK(count(CMD_OFF) == 1 && machine.state == 4 && !dev().stopping);
  run(2000);
  CHECK(count(CMD_OFF) == 1);

  // Whether it runs, for what must wait: the last that is known, until it is gone
  connect("runs");
  CHECK(!espNowLinkRunning(now));
  command(CMD_ON);
  CHECK(espNowLinkRunning(now));
  toRemote = false;
  run(5000);
  CHECK(!dev().known && espNowLinkRunning(now));
  run(ESPNOW_LINK_TIMEOUT_MS);
  CHECK(!espNowLinkRunning(now));

  // The confirmation is lost: every 200 ms until it comes
  connect("stop, status lost");
  command(CMD_ON);
  toRemote = false;
  espNowLinkStop(now);
  run(1000);
  CHECK(count(CMD_OFF) >= 5 && count(CMD_OFF) <= 6);
  for (size_t i = 2; i < commands.size(); i++) {
    CHECK(commands[i].counter == commands[i - 1].counter + 1 && commands[i].at - commands[i - 1].at == 200);
  }
  CHECK(dev().stopping && !dev().stopNotConfirmed);
  CHECK(command(CMD_ON) == 0);  // not while a stop is pending
  toRemote = true;
  run(200);
  CHECK(!dev().stopping && machine.state == 4);

  // The machine stands still, but in a status from before the stop
  connect("stop, old status");
  toMachine = false;
  espNowLinkStop(now);
  machine.send();
  CHECK(dev().known && dev().status.state == MachineState::Ready && dev().stopping);
  toMachine = true;
  run(200);
  CHECK(!dev().stopping);

  // Confirmed only when it stopped: a machine that brakes, or does not stop
  connect("stop, keeps moving");
  command(CMD_ON);
  machine.obeysOff = false;
  espNowLinkStop(now);
  run(1900);
  CHECK(dev().stopping && !dev().stopNotConfirmed && dev().status.ack >= 2);
  run(200);
  CHECK(dev().stopNotConfirmed);
  run(8000);
  int sent = count(CMD_OFF);
  CHECK(sent >= 48 && sent <= 52);
  run(3000);
  CHECK(count(CMD_OFF) == sent && dev().stopNotConfirmed);  // gave up, still warns
  // Pressed again: repeats again
  espNowLinkStop(now);
  run(1000);
  CHECK(count(CMD_OFF) >= sent + 5 && dev().stopNotConfirmed);
  run(12000);
  machine.state = 5;  // a fault hides whether it moves; the flag says it does
  machine.flags |= 1;
  machine.send();
  CHECK(dev().stopNotConfirmed);
  machine.flags &= ~1;
  machine.send();
  CHECK(!dev().stopping && !dev().stopNotConfirmed);

  // Pressed while there is no session: sent at once anyway, and again
  connect("stop without a session");
  command(CMD_ON);
  toRemote = false;
  run(4000);
  CHECK(!dev().known);
  commands.clear();
  machine.applied.clear();
  espNowLinkStop(now);
  CHECK(commands.size() == 1 && commands[0].command == CMD_OFF && machine.state == 4);
  run(2200);
  CHECK(count(CMD_OFF) >= 10 && dev().stopNotConfirmed);
  toRemote = true;
  run(1200);
  CHECK(dev().known && !dev().stopping);

  // Pressed while the machine is out of reach for a few seconds
  connect("stop out of reach");
  command(CMD_ON);
  toRemote = toMachine = false;
  run(4000);
  espNowLinkStop(now);
  run(5000);
  CHECK(machine.state == 3 && dev().stopNotConfirmed && !dev().known);
  toRemote = toMachine = true;
  run(1100);
  CHECK(machine.state == 4 && dev().known && !dev().stopping);

  // The machine restarts while stopping
  connect("stop and restart");
  command(CMD_ON);
  machine.obeysOff = false;
  espNowLinkStop(now);
  machine.restart();
  run(400);
  CHECK(dev().known && !dev().stopping && dev().generation == 2);

  // An Off that could not be sent is not confirmed by the next command
  connect("stop not queued");
  radioUp = false;
  espNowLinkStop(now);
  radioUp = true;
  CHECK(commands.empty() && command(CMD_SPEED, 100) == 1);
  CHECK(dev().status.ack == 1 && dev().stopping);
  run(ESPNOW_TICK_MS);
  CHECK(count(CMD_OFF) == 1 && !dev().stopping);

  // The old way in, SendCommand(CMD_OFF)
  connect("stop by espNowLinkSend");
  command(CMD_ON);
  CHECK(espNowLinkSend(CMD_OFF, 0) && machine.state == 4 && legacyCommands == 0);
}

// ---- Limits ----

static void testLimitTries() {
  LimitTries t;
  uint32_t at = 0xFFFFF000;  // over the end of the clock
  // Turning on and on is one try
  CHECK(t.push(1, at) == LimitTry::Explain);
  for (int i = 0; i < 20; i++) CHECK(t.push(1, at += 100) == LimitTry::None);
  // Letting go and turning again: the question
  CHECK(t.push(1, at += LIMIT_PUSH_GAP_MS) == LimitTry::Ask);
  // Kept: said, but not asked again for a while
  t.kept(1, at);
  for (int i = 0; i < 5; i++) CHECK(t.push(1, at += 1000) == LimitTry::Explain);
  // Another limit has its own two tries
  CHECK(t.push(2, at += 100) == LimitTry::Explain && t.push(2, at += 1000) == LimitTry::Ask);
  at += LIMIT_KEPT_MS;
  CHECK(t.push(1, at) == LimitTry::Explain && t.push(1, at += 1000) == LimitTry::Ask);
  // Long after each other: nothing to do with each other
  CHECK(t.push(1, at += 1000) == LimitTry::Explain && t.push(1, at += LIMIT_TRIES_MS + 1) == LimitTry::Explain);
  // Not letting go at all counts as well
  CHECK(t.push(3, at) == LimitTry::Explain);
  LimitTry last = LimitTry::None;
  for (int i = 0; i < 25 && last == LimitTry::None; i++) last = t.push(3, at += 100);
  CHECK(last == LimitTry::Ask);
  CHECK(limitRaised(60) == 70 && limitRaised(91) == 100 && limitRaised(90) == 100 && limitRaised(5) == 15);
  // As the live viewer: 12-50% motor output
  CHECK(forceSpeedPercent(1) == 34 && forceSpeedPercent(100) == 70 && forceSpeedPercent(40) == 51);
}

// ---- Settings ----

static void testSettings() {
  connect("settings");
  MachineSettings s(espNowLinkCommand);
  // Unknown: knobs change nothing
  CHECK(!s.turn(S::Speed, 5, now) && !s.set(S::Pattern, 3, now) && commands.empty());
  // A new session: everything from the machine, whole numbers, once
  CHECK(s.follow(dev(), 0, now) && !s.follow(dev(), 0, now));
  CHECK(s.known() && s.maxSpeed() == 600 && s.travel() == 183);
  CHECK(s.value(S::Speed) == 150 && s.value(S::Depth) == 135 && s.value(S::Stroke) == 90);
  CHECK(s.value(S::Sensation) == -40 && s.value(S::Pattern) == 4);
  CHECK(commands.empty());

  // A knob: one step, whatever the machine rounds, and following sends nothing
  for (int i = 1; i <= 20; i++) {
    CHECK(s.turn(S::Speed, 1, now));
    s.follow(dev(), 0, now);
    CHECK(s.value(S::Speed) == 150 + i && machine.speed == (150 + i) * 10 - 1);
    CHECK(s.turn(S::Stroke, -1, now));
    s.follow(dev(), 0, now);
    CHECK(s.value(S::Stroke) == 90 - i);
  }
  size_t sent = commands.size();
  CHECK(sent == 40);
  for (int i = 0; i < 100; i++) {
    run(ESPNOW_TICK_MS);
    s.follow(dev(), 0, now);
  }
  CHECK(commands.size() == sent);
  // A slider that is touched but not moved
  CHECK(!s.set(S::Speed, 170, now) && commands.size() == sent);

  // Limits: only what changes is sent, also when the machine is over them
  CHECK(s.turn(S::Depth, 1000, now) && commands.back().value == 183);
  CHECK(!s.turn(S::Depth, 1, now));
  CHECK(s.set(S::Speed, -5, now) && commands.back().value == 0);
  CHECK(s.set(S::Sensation, -400, now) && commands.back().value == -100);
  sent = commands.size();
  machine.depth = machine.travel;  // 183.6 mm
  machine.speed = 9000;
  machine.maxSpeed = 600;
  machine.send();
  s.follow(dev(), 0, now);
  CHECK(s.value(S::Depth) == 183 && s.value(S::Speed) == 600 && commands.size() == sent);
  machine.travel = 1000;
  machine.send();
  s.follow(dev(), 0, now);
  CHECK(s.travel() == 100 && s.value(S::Depth) == 100 && commands.size() == sent);

  // Depth and stroke linked: the shallowest point stays put
  connect("depth and stroke");
  s = MachineSettings(espNowLinkCommand);
  s.follow(dev(), 0, now);
  CHECK(s.turnDepthAndStroke(5, now) && s.value(S::Depth) == 140 && s.value(S::Stroke) == 95);
  CHECK(commands.size() == 2 && commands[0].command == CMD_DEPTH && commands[1].command == CMD_STROKE);
  CHECK(s.turnDepthAndStroke(100, now) && s.value(S::Depth) == 183 && s.value(S::Stroke) == 138);
  CHECK(s.turnDepthAndStroke(-183, now) && s.value(S::Depth) == 0 && s.value(S::Stroke) == 0);

  // The viewer changes settings: followed, except the slider being dragged
  connect("viewer");
  s = MachineSettings(espNowLinkCommand);
  s.follow(dev(), 0, now);
  machine.speed = 3000;
  machine.depth = 1000;
  machine.pattern = 9;
  machine.sensation = -996;
  machine.send();
  s.follow(dev(), MACHINE_SETTING_BIT(S::Speed), now);
  CHECK(s.value(S::Speed) == 150 && s.value(S::Depth) == 100 && s.value(S::Pattern) == 9);
  CHECK(s.value(S::Sensation) == -100 && commands.empty());
  CHECK(s.set(S::Speed, 160, now));  // the finger moves it
  s.follow(dev(), 0, now);
  CHECK(s.value(S::Speed) == 160 && commands.size() == 1);

  // An own change is shown until the machine confirms it, for at most a second
  connect("own change");
  s = MachineSettings(espNowLinkCommand);
  s.follow(dev(), 0, now);
  toMachine = false;
  CHECK(s.set(S::Speed, 200, now) && s.set(S::Pattern, 7, now));
  machine.depth = 500;
  machine.send();
  uint32_t changed = now;
  s.follow(dev(), 0, now);
  CHECK(s.value(S::Speed) == 200 && s.value(S::Pattern) == 7 && s.value(S::Depth) == 50);
  s.follow(dev(), 0, changed + MACHINE_SETTING_CONFIRM_MS - 1);
  CHECK(s.value(S::Speed) == 200);
  s.follow(dev(), 0, changed + MACHINE_SETTING_CONFIRM_MS);
  CHECK(s.value(S::Speed) == 150 && s.value(S::Pattern) == 4);
  // Not sent: not shown either
  radioUp = false;
  CHECK(!s.set(S::Speed, 220, now) && s.value(S::Speed) == 150);
  radioUp = true;

  // Back after a loss: the machine's settings, nothing of what the knobs did
  connect("no replay");
  s = MachineSettings(espNowLinkCommand);
  s.follow(dev(), 0, now);
  CHECK(s.set(S::Speed, 200, now));
  toMachine = toRemote = false;
  const uint32_t speedSlider = MACHINE_SETTING_BIT(S::Speed);
  run(4000);
  s.follow(dev(), speedSlider, now);
  CHECK(!s.known() && !s.turn(S::Speed, 10, now) && !s.set(S::Speed, 500, now) && !s.turn(S::Depth, 3, now));
  machine.speed = 800;  // someone turned it down meanwhile
  toMachine = toRemote = true;
  run(1100);
  sent = commands.size();
  CHECK(s.follow(dev(), speedSlider, now));
  CHECK(s.value(S::Speed) == 80);
  // A finger that was on the slider all the time has to let go first
  CHECK(!s.set(S::Speed, 500, now));
  s.follow(dev(), speedSlider, now);
  CHECK(!s.set(S::Speed, 500, now) && commands.size() == sent && machine.speed == 800);
  s.follow(dev(), 0, now);
  s.follow(dev(), speedSlider, now);
  CHECK(s.set(S::Speed, 90, now) && commands.size() == sent + 1);

  // The user's own limits: for what is set here, not for what others set
  connect("own limits");
  s = MachineSettings(espNowLinkCommand);
  s.setCaps(20, 50);  // 120 mm/s, 91 mm
  s.follow(dev(), 0, now);
  CHECK(s.limit(S::Speed) == 120 && s.limit(S::Depth) == 91 && s.limit(S::Stroke) == 91);
  CHECK(s.value(S::Speed) == 150 && s.value(S::Depth) == 135 && commands.empty());
  CHECK(!s.turn(S::Speed, 1, now) && !s.turn(S::Depth, 1, now) && commands.empty());
  // A start brings them down first, and only what is above
  CHECK(s.lowerToLimits(now) && commands.size() == 2);
  CHECK(commands[0].command == CMD_SPEED && commands[0].value == 120);
  CHECK(commands[1].command == CMD_DEPTH && commands[1].value == 91);
  CHECK(s.lowerToLimits(now) && commands.size() == 2);
  CHECK(s.turn(S::Speed, -200, now) && s.set(S::Speed, 500, now) && commands.back().value == 120);
  machine.speed = 3000;
  machine.send();
  s.follow(dev(), 0, now);
  sent = commands.size();
  radioUp = false;
  CHECK(!s.lowerToLimits(now) && s.value(S::Speed) == 300);  // not sent: no start
  radioUp = true;

  // What was in the way
  connect("held by a limit");
  s = MachineSettings(espNowLinkCommand);
  MachineSetting which;
  SettingLimit by;
  s.setCaps(50, 100);  // 300 mm/s
  CHECK(!s.turn(S::Speed, 1, now) && !s.takeHeld(&which, &by));  // unknown: nothing to say
  s.follow(dev(), 0, now);
  CHECK(s.turn(S::Speed, 1000, now) && s.value(S::Speed) == 300 && !s.takeHeld(&which, &by));  // reached
  CHECK(!s.turn(S::Speed, 1, now) && s.takeHeld(&which, &by) && which == S::Speed && by == SettingLimit::Own);
  CHECK(!s.takeHeld(&which, &by));
  CHECK(s.turn(S::Speed, -1, now) && !s.takeHeld(&which, &by));
  CHECK(s.turn(S::Depth, 1000, now) && !s.turnDepthAndStroke(1, now) && s.takeHeld(&which, &by) && which == S::Depth &&
        by == SettingLimit::Machine);
  CHECK(s.turn(S::Sensation, 1000, now) && !s.turn(S::Sensation, 2, now) && !s.takeHeld(&which, &by));
  // The safety limits in the OSSM: the lowest of the two counts, and says so
  s.setOssmLimits(40, 60, 100);
  CHECK(s.limit(S::Speed) == 240 && s.limitPercent(S::Speed) == 40 && s.limitedBy(S::Speed) == SettingLimit::Ossm);
  CHECK(s.limit(S::Depth) == 109 && s.limitedBy(S::Depth) == SettingLimit::Ossm && s.limitedBy(S::Stroke) == SettingLimit::Machine);
  s.setOssmLimits(70, -1, -1);
  CHECK(s.limit(S::Speed) == 300 && s.limitedBy(S::Speed) == SettingLimit::Own && s.limit(S::Depth) == 183);
  CHECK(s.limitPercent(S::Sensation) == 100 && s.limit(S::Sensation) == 100);
  s.hold(S::Speed);
  CHECK(s.takeHeld(&which, &by) && by == SettingLimit::Own);
  // Somebody else operates it: that is the reason then
  s.lock(true);
  s.set(S::Speed, 300, now);
  s.takeRefused();
  CHECK(!s.turn(S::Depth, 1, now) && s.takeRefused() && !s.takeHeld(&which, &by));
  s.lock(false);
  // Not known, but it answers with less than was asked
  connect("held by the OSSM");
  s = MachineSettings(espNowLinkCommand);
  s.follow(dev(), 0, now);
  machine.safeSpeed = 1600;
  CHECK(s.turn(S::Speed, 5, now));
  s.follow(dev(), 0, now);
  CHECK(s.value(S::Speed) == 155 && !s.takeHeld(&which, &by));
  CHECK(s.turn(S::Speed, 20, now));
  s.follow(dev(), 0, now);
  CHECK(s.value(S::Speed) == 160 && s.takeHeld(&which, &by) && which == S::Speed && by == SettingLimit::Ossm);
  // Turned down elsewhere, or no answer: no limit
  machine.speed = 500;
  machine.send();
  s.follow(dev(), 0, now);
  CHECK(!s.takeHeld(&which, &by));
  toMachine = false;
  CHECK(s.turn(S::Speed, 20, now));
  s.follow(dev(), 0, now + MACHINE_SETTING_CONFIRM_MS);
  CHECK(s.value(S::Speed) == 50 && !s.takeHeld(&which, &by));
  toMachine = true;

  // Pulled out: depth and stroke are 0 at the OSSM, and stay here
  connect("pulled out");
  s = MachineSettings(espNowLinkCommand);
  s.follow(dev(), 0, now);
  s.keepRange();
  machine.depth = machine.stroke = 0;
  machine.send();
  s.follow(dev(), 0, now);
  CHECK(s.keepsRange() && s.value(S::Depth) == 135 && s.value(S::Stroke) == 90);
  CHECK(s.turn(S::Depth, -5, now) && s.turnDepthAndStroke(-5, now) && commands.empty());
  CHECK(s.value(S::Depth) == 125 && s.value(S::Stroke) == 85 && machine.depth == 0);
  CHECK(s.turn(S::Speed, 1, now) && commands.size() == 1);
  radioUp = false;
  CHECK(!s.restoreRange(now) && s.keepsRange());
  radioUp = true;
  CHECK(s.restoreRange(now) && !s.keepsRange() && commands.size() == 3);
  CHECK(commands[1].command == CMD_DEPTH && commands[1].value == 125);
  CHECK(commands[2].command == CMD_STROKE && commands[2].value == 85);
  s.follow(dev(), 0, now);
  CHECK(s.value(S::Depth) == 125 && s.restoreRange(now) && commands.size() == 3);
  // Nothing of it survives a new session, or giving it up
  s.keepRange();
  machine.depth = machine.stroke = 0;
  machine.send();
  s.follow(dev(), 0, now);
  s.dropRange();
  s.follow(dev(), 0, now + MACHINE_SETTING_CONFIRM_MS);
  CHECK(s.value(S::Depth) == 0 && s.restoreRange(now) && commands.size() == 3);
  machine.depth = 1000;
  machine.send();
  s.follow(dev(), 0, now);
  s.keepRange();
  machine.restart();
  machine.depth = 200;
  run(4000);
  CHECK(s.follow(dev(), 0, now) && !s.keepsRange() && s.value(S::Depth) == machine.depth / 10);
  sent = commands.size();
  CHECK(s.restoreRange(now) && commands.size() == sent);

  // The session changed after the last look at it: dropped
  machine.restart();
  machine.hello(hellos.back());
  sent = commands.size();
  CHECK(!s.set(S::Speed, 300, now) && commands.size() == sent);
}

// ---- What is shown ----

static void testView() {
  EspNowDevice d = {};
  d.link = true;
  d.status.state = MachineState::Ready;  // left over: must not show
  CHECK(machineState(d) == MachineState::Unknown);
  CHECK_STR(machineOperatorText(d), "");
  CHECK(machineConnection(d, true, true) == Connection::Reconnecting);
  CHECK(machineConnection(d, false, true) == Connection::Offline);
  d.known = true;
  CHECK(machineConnection(d, true, false) == Connection::Direct);
  CHECK(machineConnection(d, true, true) == Connection::HomeWifi);

  struct { MachineOperator op; uint16_t flags; const char *text; } operators[] = {
      {MachineOperator::Free, 0, "Free"},       {MachineOperator::M5, DEVICE_FLAG_YOU, "This remote"},
      {MachineOperator::M5, 0, "Other remote"}, {MachineOperator::Ble, 0, "Bluetooth"},
      {MachineOperator::Viewer, 0, "Viewer"},   {MachineOperator::Ost, 0, "OST"},
      {MachineOperator::App, 0, "App"},
  };
  for (const auto &o : operators) {
    d.status.op = o.op;
    d.status.flags = o.flags;
    CHECK_STR(machineOperatorText(d), o.text);
  }

  using M = MachineState;
  struct { M state; const char *text; bool starts; } states[] = {
      {M::Unknown, "Unknown", false}, {M::Ready, "Ready", true},   {M::Homing, "Homing", false},
      {M::Active, "Active", false},   {M::Paused, "Paused", true}, {M::Fault, "Fault", false},
  };
  for (const auto &s : states) {
    StartStopButton button;
    d.status.state = s.state;
    CHECK_STR(machineStateText(s.state), s.text);
    button.update(d, 1000);
    CHECK(button.saysStart() == s.starts);
    CHECK(!button.pressStarts(1000 + START_SHOWN_MS - 1));
    CHECK(button.pressStarts(1000 + START_SHOWN_MS) == s.starts);
  }
  // A press meant as Stop, just when the machine stopped
  StartStopButton button;
  d.status.state = M::Active;
  button.update(d, 5000);
  d.status.state = M::Paused;
  button.update(d, 5100);
  CHECK(button.saysStart() && !button.pressStarts(5400) && button.pressStarts(6100));
  // A stop is not confirmed, or the machine is gone: Stop
  d.stopping = true;
  button.update(d, 7000);
  CHECK(!button.saysStart());
  d.stopping = false;
  d.known = false;
  button.update(d, 9000);
  CHECK(!button.saysStart() && !button.pressStarts(20000));

  // A start was sent, and the status is late or lost: a second press stops
  d.known = true;
  d.status.ack = 6;
  button.update(d, 30000);
  CHECK(button.pressStarts(31000));
  button.started(0, 31000);  // it was dropped
  CHECK(button.saysStart());
  button.started(7, 31000);
  CHECK(!button.saysStart() && !button.pressStarts(31000));
  button.update(d, 32500);
  CHECK(!button.saysStart() && !button.pressStarts(32500));
  // Carried out, but the state follows a moment later
  d.status.ack = 7;
  button.update(d, 32600);
  CHECK(!button.saysStart());
  d.status.state = M::Homing;
  button.update(d, 32700);
  CHECK(!button.saysStart());
  d.status.state = M::Ready;
  button.update(d, 32800);
  CHECK(button.saysStart());
  // Lost, or refused: Start again
  button.started(8, 40000);
  button.update(d, 40000 + START_PENDING_MS - 1);
  CHECK(!button.saysStart());
  button.update(d, 40000 + START_PENDING_MS);
  CHECK(button.saysStart() && !button.pressStarts(40000 + START_PENDING_MS));
  button.started(9, 50000);
  d.status.ack = 9;
  d.status.result = CommandResult::Rejected;
  button.update(d, 50100);
  CHECK(button.saysStart());

  // A failed homing can be tried again, once nothing moves; other faults can not
  d.status.result = CommandResult::Ok;
  d.status.state = M::Fault;
  d.status.fault = MachineFault::HomingFailed;
  d.status.flags = 0;
  button.update(d, 60000);
  CHECK(button.saysStart());
  d.status.flags = DEVICE_FLAG_MOVING;
  button.update(d, 60100);
  CHECK(!button.saysStart());
  d.status.flags = 0;
  d.status.fault = MachineFault::Tracking;
  button.update(d, 60200);
  CHECK(!button.saysStart());
}

// Someone else operates it: no settings from here, and START asks first
static void testTakeOver() {
  using S = MachineSetting;
  connect("operated by someone else");
  MachineSettings s(espNowLinkCommand);
  s.follow(dev(), 0, now);
  const int before = s.value(S::Speed);
  s.lock(true);
  CHECK(!s.set(S::Speed, before, now) && !s.takeRefused());  // no change: nothing to tell
  CHECK(!s.turn(S::Speed, 5, now) && s.takeRefused() && !s.takeRefused());
  CHECK(!s.turnDepthAndStroke(-3, now) && !s.lowerToLimits(now) && s.value(S::Speed) == before && commands.empty());
  s.keepRange();
  CHECK(!s.restoreRange(now) && s.keepsRange() && commands.empty());
  s.lock(false);
  CHECK(s.restoreRange(now) && s.turn(S::Speed, -5, now) && commands.size() == 3);

  EspNowDevice d = {};
  CHECK(!machineHeldByOther(d));
  CHECK_STR(machineFitText(d), "");
  d.link = true;
  CHECK(!machineHeldByOther(d));
  CHECK_STR(machineFitText(d), "The OSSM does not answer.");
  d.known = true;
  d.generation = 4;
  d.status.op = MachineOperator::Ost;
  d.status.features = DEVICE_FEATURE_MACHINE | DEVICE_FEATURE_OPERATOR;
  CHECK(!machineHeldByOther(d));  // an older OSSM: this remote just counts
  CHECK_STR(machineFitText(d), "Works. The remote is newer: update the OSSM.");
  d.status.features |= DEVICE_FEATURE_TAKE_OVER;
  CHECK(machineHeldByOther(d));
  CHECK_STR(machineFitText(d), "Works. The remote is newer: update the OSSM.");
  d.status.features |= DEVICE_FEATURE_NAME;
  CHECK_STR(machineFitText(d), "The remote and the OSSM fit together.");
  d.status.features |= 512;
  CHECK(machineHeldByOther(d));
  CHECK_STR(machineFitText(d), "Works. The OSSM is newer: update the remote.");
  d.status.op = MachineOperator::Free;
  CHECK(!machineHeldByOther(d));
  d.status.op = MachineOperator::M5;
  CHECK(machineHeldByOther(d));  // another remote
  d.status.flags = DEVICE_FLAG_YOU;
  CHECK(!machineHeldByOther(d));
  d.status.flags = 0;

  using R = TakeOver::Result;
  TakeOver t;
  CHECK(!t.waiting() && t.update(d, 0) == R::None);
  t.sent(0, 4, 100);  // dropped
  CHECK(t.update(d, 100) == R::NoAnswer && !t.waiting());
  t.sent(7, 4, 0xFFFFFF00u);  // the clock starts over meanwhile
  d.status.ack = 6;
  CHECK(t.waiting() && t.update(d, 100) == R::None);
  d.known = false;
  CHECK(t.update(d, 200) == R::None);
  d.known = true;
  d.status.ack = 7;
  d.status.flags = DEVICE_FLAG_YOU;
  CHECK(t.update(d, 300) == R::Done && t.update(d, 300) == R::None);
  t.sent(8, 4, 1000);
  d.status.ack = 9;
  d.status.flags = 0;
  CHECK(t.update(d, 1100) == R::Refused);
  t.sent(10, 4, 1000);
  CHECK(t.update(d, 1000 + TAKE_OVER_WAIT_MS - 1) == R::None && t.update(d, 1000 + TAKE_OVER_WAIT_MS) == R::NoAnswer);
  t.sent(10, 4, 1000);
  d.generation = 5;
  CHECK(t.update(d, 1100) == R::NoAnswer);
  t.sent(10, 5, 1000);
  t.cancel();
  CHECK(!t.waiting() && t.update(d, 9000) == R::None);
}

void testDeviceLink(const std::string &text, const std::map<std::string, Bytes> &ossm) {
  std::map<std::string, Frame> frames = readFrames(text);
  CHECK(frames.count("status_first") == 1);
  if (frames.count("status_first")) testFrames(frames);
  heartbeatBytes = ossm.at("heartbeat");
  struct_message p;
  CHECK(m5Decode(heartbeatBytes.data(), (int)heartbeatBytes.size(), &p));
  CHECK(p.esp_command == CMD_PATTERN_ENGINE && p.esp_value == 1.0f);
  nextRandom = 1000;
  testHello();
  testNoRoom();
  testStatusOrder();
  testLossAndRestart();
  testStop();
  testSettings();
  testLimitTries();
  testView();
  testTakeOver();
}
