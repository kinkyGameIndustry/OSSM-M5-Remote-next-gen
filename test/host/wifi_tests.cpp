// Finding the OSSM's channel and changing the WiFi as one action, in a small
// world: an OSSM that follows docs/device-link.md (ossm-rs), access points on
// their own channels, and a remote that only hears the channel it is on. The
// remote's own espnow_link.cpp, channel_follow.cpp and wifi_flow.cpp run here;
// what home_wifi.cpp, ossm_link.cpp and main.cpp do with the radio is imitated.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "channel_follow.h"
#include "espnow_link.h"
#include "sha256.h"
#include "wifi_flow.h"

void espNowLinkResetForTest();
extern int failures;
extern int checks;

#define CHECK(cond)                                                                            \
  do {                                                                                         \
    checks++;                                                                                  \
    if (!(cond)) {                                                                             \
      failures++;                                                                              \
      fprintf(stderr, "%s:%d: FAILED (%s): %s\n", __FILE__, __LINE__, scenario.c_str(), #cond); \
    }                                                                                          \
  } while (0)

using Bytes = std::vector<uint8_t>;
static std::string scenario;
static uint32_t now;

static uint32_t get32(const uint8_t *b) { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }
static void put(Bytes &b, size_t at, uint32_t v, int size) {
  for (int i = 0; i < size; i++) b[at + i] = (uint8_t)(v >> (8 * i));
}

struct AccessPoint {
  std::string ssid, password;
  int channel;
  bool up = true;
  bool remoteHears = true, ossmHears = true;
};
static std::vector<AccessPoint> air;

struct Choice {
  std::string ssid, password;
  bool home = false;
  bool operator==(const Choice &o) const { return ssid == o.ssid && password == o.password && home == o.home; }
};

static const AccessPoint *findAp(const std::string &ssid, const std::string &password, bool remote, int channel = 0) {
  for (const auto &ap : air)
    if (ap.up && ap.ssid == ssid && ap.password == password && (remote ? ap.remoteHears : ap.ossmHears) && (!channel || channel == ap.channel)) return &ap;
  return nullptr;
}
static bool nameInAir(const std::string &ssid) {
  for (const auto &ap : air) if (ap.up && ap.ssid == ssid && ap.remoteHears) return true;
  return false;
}

// ---- The OSSM ----

struct Ossm {
  enum Mode { Off, Booting, Direct, Setup, Trial, Joining, Home, Unavailable };
  uint8_t mac[6] = {0x24, 0x58, 0x7c, 0x7c, 0x42, 0xab};
  std::vector<uint8_t> key = std::vector<uint8_t>(32, 7);
  Choice flash;            // survives switching off
  Choice trying;
  Mode mode = Off;
  uint32_t since = 0;
  int channel = 0;
  bool bluetooth = false;
  bool intoSetup = false;  // the next start
  bool switchedOn = false;
  uint32_t bootAt = 0;
  uint32_t boot = 50;
  bool modern = true, link = true, pairing = true, fixedKey = false;
  uint8_t state = 1;
  uint16_t moving = 0;
  bool restartAfterHome = false;
  uint32_t restartAt = 0, homeAt = 0;
  uint32_t session = 0, nonce = 0, seq = 0, ack = 0, lastSession = 900;
  uint8_t result = 0;
  uint32_t statusAt = 0;
  bool peer = false;       // knows the remote
  int pendingCommand = 0;
  uint32_t commandAt = 0;
  std::string bleStatus = "direct";
  uint32_t trialEnd = 0, failedAt = 0;
  std::vector<int> commands;
  int loseAnswers = 0;

  void to(Mode m) { mode = m; since = now; }
  void on(bool byUser = true) {
    boot++;
    switchedOn = byUser;
    session = nonce = seq = ack = 0;
    peer = bluetooth = restartAfterHome = false;
    restartAt = pendingCommand = 0;
    channel = 0;
    bootAt = now;
    to(Booting);
  }
  void off() { to(Off); channel = 0; bluetooth = false; }
  bool locked() const { return (mode == Home || mode == Joining) && !(switchedOn && now - bootAt < 120000); }
  uint16_t tag() const {
    const std::string &name = mode == Trial ? trying.ssid : flash.ssid;
    return deviceLinkNetworkTag(name.c_str());
  }
  void act(int command) {
    switch (command) {
      case 48: key[0]++; // and on as 40
        [[fallthrough]];
      case 40:
        if (mode == Home || mode == Joining || mode == Unavailable) {
          if (bluetooth) { channel = 1; to(Setup); }
          else { intoSetup = true; on(false); }
        } else since = now;
        break;
      case 41: flash.home = false; channel = 1; bluetooth = true; to(Direct); break;
      case 43: flash = Choice(); channel = 1; bluetooth = true; to(Direct); break;
      case 42:
        if (flash.ssid.empty()) { to(Direct); channel = 1; break; }
        flash.home = true;
        restartAfterHome = bluetooth;
        channel = 0;
        to(Joining);
        break;
    }
  }
  void step() {
    if (pendingCommand && now >= commandAt) {
      int command = pendingCommand;
      pendingCommand = 0;
      act(command);
    }
    switch (mode) {
      case Booting:
        if (now - since < 2500) break;
        if (!flash.home) { bluetooth = true; channel = 1; to(Direct); }
        else if (intoSetup) { bluetooth = true; channel = 1; to(Setup); }
        else to(Joining);
        intoSetup = false;
        break;
      case Joining:
        if (const AccessPoint *ap = findAp(flash.ssid, flash.password, false)) {
          if (now - since > 4000) { channel = ap->channel; homeAt = now; to(Home); }
        } else if (now - since > 30000) { channel = 1; bluetooth = true; to(Unavailable); }
        break;
      case Home:
        if (!findAp(flash.ssid, flash.password, false, channel)) { channel = 0; to(Joining); }
        else if (restartAfterHome && now - homeAt > 5000 && !moving) on(false);
        break;
      case Unavailable:
        if (now - since > 120000) { channel = 0; to(Joining); restartAfterHome = false; }
        break;
      case Trial:
        if (failedAt) {
          if (now - failedAt > 3000) { failedAt = 0; bleStatus = "direct"; to(flash.home ? Setup : Direct); }
          break;
        }
        if (const AccessPoint *ap = findAp(trying.ssid, trying.password, false)) {
          if (now - since > 5000) {
            channel = ap->channel;
            flash = trying;
            flash.home = true;
            bleStatus = "home:192.168.1.42";
            restartAfterHome = true;
            homeAt = now;
            to(Home);
          }
        } else if (now - since > 40000) { failedAt = now; channel = 1; bleStatus = "home:unavailable"; }
        break;
      case Setup:
        if (now - since > 180000) act(42);
        break;
      default: break;
    }
    if (session && channel && now - statusAt >= 1000) sendStatus();
  }
  void deliver(const Bytes &b);
  void sendStatus() {
    statusAt = now;
    Bytes b(DEVICE_STATUS_SIZE, 0);
    memcpy(b.data(), "OSSM", 4);
    b[4] = 1;
    b[5] = 3;
    put(b, 6, modern ? pairing ? 127 : 63 : 31, 2);
    memcpy(&b[8], mac, 6);
    b[14] = state;
    put(b, 16, boot, 4);
    put(b, 20, nonce, 4);
    put(b, 24, session, 4);
    put(b, 28, session ? ++seq : 0, 4);
    put(b, 32, ack, 4);
    b[36] = result;
    uint16_t flags = 2 | moving;
    if (mode == Home) flags |= DEVICE_FLAG_HOME_WIFI;
    if (modern) {
      if (bluetooth) flags |= DEVICE_FLAG_BLUETOOTH;
      if (mode == Home || mode == Joining || mode == Unavailable || (mode == Trial && !failedAt)) flags |= DEVICE_FLAG_WANTS_WIFI;
      b[41] = (uint8_t)channel;
      put(b, 42, tag(), 2);
    }
    put(b, 38, flags, 2);
    put(b, 44, 600, 2);
    put(b, 46, 1800, 2);
    deliver(b);
  }
  void receive(const Bytes &b, bool broadcast) {
    if (b.size() == sizeof(struct_message)) {
      struct_message p;
      memcpy(&p, b.data(), sizeof(p));
      if (!peer || ((broadcast || p.esp_value == 1.0f) && modern)) heartbeat();
      peer = true;
      return;
    }
    if (!link) return;
    peer = true;
    if (b[5] == 1) {
      uint32_t n = get32(&b[8]);
      if (session == 0 || n != nonce) { session = ++lastSession; nonce = n; seq = ack = 0; result = 0; }
      sendStatus();
      return;
    }
    uint32_t counter = get32(&b[12]);
    int command = (int)get32(&b[16]);
    if (session == 0 || get32(&b[8]) != session) { result = 1; sendStatus(); return; }
    if (counter <= ack) return;
    ack = counter;
    result = 0;
    commands.push_back(command);
    if (command >= 40) {
      if (!modern || (command == 48 && !pairing)) result = 4;
      else if (state != 1 || moving || (command == 42 && flash.ssid.empty() && mode != Trial) || (command == 48 && fixedKey)) result = 2;
      else if (command == 48 || (command != 42 && locked())) {
        uint8_t data[DEVICE_PROOF_DATA_SIZE];
        deviceLinkProofData(mac, b.data(), data);
        std::vector<uint8_t> proof = hmacSha256(key, data, sizeof(data));
        if (b.size() < 40 || memcmp(&b[24], proof.data(), 16) != 0) result = 7;
      }
      if (result == 0) { pendingCommand = command; commandAt = now + 400; }
    }
    if (loseAnswers > 0) { loseAnswers--; return; }
    sendStatus();
  }
  void heartbeat() {
    struct_message p = m5HeartbeatPacket();
    p.esp_target = M5_ID;
    p.esp_command = CMD_PATTERN_ENGINE;
    p.esp_value = link ? 1.0f : 0.0f;
    p.esp_speed = 600;
    p.esp_depth = 180;
    deliver(Bytes((uint8_t *)&p, (uint8_t *)&p + sizeof(p)));
  }
};
static Ossm ossm;
static Ossm other;  // of somebody else
static bool otherThere;

// ---- The remote ----

struct Remote : FollowRadio, WifiFlowHost {
  ChannelFollow follow{*this};
  WifiFlow flow{*this};
  int channel = 1;
  const AccessPoint *ap = nullptr;
  int preferred = 0;  // the channel of the access point it takes by itself
  // Stored
  Choice stored;
  Choice next;
  bool hasNext = false;
  bool hasKey = true;
  std::vector<uint8_t> key = ossm.key;
  bool mayReplace = false;
  uint8_t mac[6];
  bool knowsMac = false;
  // Now
  bool useNext_ = false, wanted = false;
  Choice joining;
  int joinState = 0;  // 1 joining
  int joinChannel = 0;
  uint32_t joinAt = 0;
  bool joinFailed = false;
  bool testing = false;
  uint32_t testAt = 0;
  Choice trial;
  FlowSend sending = FlowSend::Searching;
  uint32_t sendAt = 0;
  int sendStep = 0;
  bool stay = false, clientIsolation = false;
  int directSent = 0;
  uint32_t otherSince = 0;
  uint32_t offWifi = 0;  // ms without WiFi
  std::vector<int> tuned;

  const Choice &current() const { return useNext_ ? next : stored; }
  // The antenna is somewhere in between while it joins any network
  int listens() const { return ap ? ap->channel : (joinState && !joinChannel) || testing ? 0 : channel; }

  void tune(uint8_t c) override { ap = nullptr; channel = c; tuned.push_back(c); }
  void leave() override { ap = nullptr; joinState = 0; }
  void join(uint8_t c) override { ap = nullptr; joining = current(); joinState = 1; joinChannel = c; joinAt = now; joinFailed = false; }
  void probe() override { espNowLinkProbe(now); }

  void test(const char *ssid, const char *password) override {
    follow.park();
    ap = nullptr;
    trial = {ssid, password, true};
    testing = true;
    testAt = now;
  }
  FlowTest tested() override {
    if (now - testAt < 2500) return FlowTest::Running;
    if (findAp(trial.ssid, trial.password, true)) return FlowTest::Works;
    if (now - testAt < 6000) return FlowTest::Running;
    return nameInAir(trial.ssid) ? FlowTest::WrongPassword : FlowTest::NotFound;
  }
  void testEnd() override { testing = false; follow.release(now); }
  void search() override { follow.search(now); }
  void pin(uint8_t c) override { follow.pin(c, now); }
  void release() override { follow.release(now); }
  uint32_t command(int32_t c) override { return espNowLinkCommand(c, 0, espNowLinkDevice(now).generation, now); }
  void send(const uint8_t *to, const char *ssid, const char *password, uint32_t) override {
    CHECK(memcmp(to, ossm.mac, 6) == 0);
    trial = {ssid, password, true};
    sending = FlowSend::Searching;
    sendAt = now;
    sendStep = 1;
  }
  FlowSend sent() override { return sending; }
  void sendCancel() override { sendStep = 0; }
  void saveNext(const char *ssid, const char *password, const uint8_t *) override { next = {ssid, password, true}; hasNext = true; useNext_ = false; }
  void useNext() override { useNext_ = true; wanted = true; follow.search(now); }
  void commitNext() override {
    // Only what the OSSM is on right now
    CHECK(hasNext && ossm.mode == Ossm::Home && ossm.flash.ssid == next.ssid);
    stored = next;
    stored.home = true;
    hasNext = useNext_ = false;
    wanted = true;
    follow.joinSoon();
  }
  void dropNext() override { hasNext = false; if (useNext_) follow.search(now); useNext_ = false; wanted = stored.home; }
  void enable(bool home) override { stored.home = wanted = home; follow.joinSoon(); }
  void forget() override { stored = Choice(); wanted = false; dropNext(); }
  void sendDirect() override { directSent++; }
  void pair(const uint8_t *to) override { espNowLinkPair(to); knowsMac = false; }
  void paired(bool other) override { pairedWith += other ? 10 : 1; }
  void newKey() override { mayReplace = true; }
  int pairedWith = 0;

  void bluetooth() {
    if (!sendStep) return;
    const bool there = ossm.bluetooth && ossm.mode != Ossm::Off && ossm.mode != Ossm::Booting;
    if (sendStep == 1) {
      if (there && now - sendAt > 2000) { sendStep = 2; sendAt = now; sending = FlowSend::Connecting; }
      else if (now - sendAt > 25000) { sendStep = 0; sending = FlowSend::NotFound; }
    } else if (!there) {
      sendStep = 0;
      sending = sendStep == 2 ? FlowSend::NoConnection : FlowSend::Lost;
    } else if (sendStep == 2 && now - sendAt > 1500) {
      if (hasKey && key != ossm.key && !mayReplace) { sendStep = 0; sending = FlowSend::OtherKey; return; }
      hasKey = true;
      mayReplace = false;
      key = ossm.key;
      if (ossm.moving || ossm.mode == Ossm::Home || ossm.mode == Ossm::Joining) { sendStep = 0; sending = FlowSend::Refused; return; }
      ossm.trying = trial;
      ossm.failedAt = 0;
      ossm.channel = 0;
      ossm.bleStatus = "home:connecting";
      ossm.to(Ossm::Trial);
      sendStep = 3;
      sending = FlowSend::Joining;
    } else if (sendStep == 3) {
      if (ossm.bleStatus == "home:unavailable") { sendStep = 0; sending = FlowSend::Unavailable; }
      else if (ossm.bleStatus.rfind("home:1", 0) == 0) { sendStep = 0; sending = FlowSend::Online; }
    }
  }

  FlowInput input() {
    FlowInput in;
    in.connected = espNowLinkConnected(now);
    in.messages = espNowLinkMessages();
    in.device = espNowLinkDevice(now);
    in.identity = espNowLinkIdentity(in.mac);
    in.running = espNowLinkRunning(now);
    in.joined = ap != nullptr && follow.state() == Follow::Home;
    in.noAccessPoint = follow.noAccessPoint();
    in.viewer = in.joined && ossm.mode == Ossm::Home && ossm.flash.ssid == ap->ssid && !clientIsolation;
    return in;
  }

  void step() {
    if (ap && !ap->up) ap = nullptr;
    if (joinState) {
      const AccessPoint *found = findAp(joining.ssid, joining.password, true, joinChannel ? joinChannel : preferred);
      if (!found && !joinChannel) found = findAp(joining.ssid, joining.password, true);
      if (found && now - joinAt > 1500) { ap = found; joinState = 0; channel = found->channel; }
      else if (!found && joinChannel && now - joinAt > 250) joinFailed = true;
    }
    bluetooth();
    FlowInput in = input();
    flow.update(in, now);
    // As home_wifi.cpp after a power cut
    if (!flow.active() && hasNext && in.device.known) {
      if ((in.device.status.flags & DEVICE_FLAG_HOME_WIFI) && in.device.status.network == deviceLinkNetworkTag(next.ssid.c_str())) commitNext();
      else if (otherSince == 0) otherSince = now;
      else if (now - otherSince > 60000) dropNext();
    } else {
      otherSince = 0;
    }
    FollowInput f;
    f.wanted = wanted && !current().ssid.empty();
    f.joined = f.wanted && ap != nullptr;
    f.joinedChannel = ap ? (uint8_t)ap->channel : 0;
    f.joinFailed = joinFailed;
    f.messages = espNowLinkMessages();
    f.link = in.device.link;
    f.known = in.device.known;
    if (f.known) {
      f.wifiFields = in.device.status.features & DEVICE_FEATURE_WIFI;
      f.channel = in.device.status.channel;
      f.sameNetwork = (in.device.status.flags & DEVICE_FLAG_HOME_WIFI) && in.device.status.network == deviceLinkNetworkTag(current().ssid.c_str());
    }
    f.stay = stay;
    f.moving = in.running;
    follow.update(f, now);
    if (in.device.known && !knowsMac) knowsMac = espNowLinkIdentity(mac);
    if (!ap) offWifi += 10;
  }
};
static Remote *remote;

static bool leak;  // hears the neighbouring channel too
static bool reaches(int from, int to) { return from && to && (from == to || (leak && abs(from - to) == 1)); }

void Ossm::deliver(const Bytes &b) {
  if (remote && reaches(channel, remote->listens())) espNowLinkReceive(mac, b.data(), (int)b.size(), now);
}

static bool radioSend(const uint8_t mac[6], const uint8_t *data, size_t len) {
  const uint8_t everyone[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  const bool broadcast = memcmp(mac, everyone, 6) == 0;
  Bytes b(data, data + len);
  for (Ossm *o : {&ossm, &other}) {
    if (o == &other && !otherThere) continue;
    if ((broadcast || memcmp(mac, o->mac, 6) == 0) && reaches(remote->listens(), o->channel)) o->receive(b, broadcast);
  }
  return true;
}
static uint32_t nonces = 5000;
static uint32_t radioRandom() { return nonces++; }
static bool radioPeer(const uint8_t *, const uint8_t *) { return true; }
static bool radioProve(const uint8_t *data, size_t len, uint8_t out[DEVICE_PROOF_SIZE]) {
  if (!remote->hasKey) return false;
  std::vector<uint8_t> proof = hmacSha256(remote->key, data, len);
  memcpy(out, proof.data(), DEVICE_PROOF_SIZE);
  return true;
}

// Switching the remote on: only what is stored comes back
static void bootRemote() {
  Remote *before = remote;
  remote = new Remote();
  int last = 0;
  if (before) {
    remote->stored = before->stored;
    remote->next = before->next;
    remote->hasNext = before->hasNext;
    remote->hasKey = before->hasKey;
    remote->key = before->key;
    remote->knowsMac = before->knowsMac;
    remote->preferred = before->preferred;
    memcpy(remote->mac, before->mac, 6);
    last = before->follow.channel();
  }
  delete before;
  remote->wanted = remote->stored.home;
  espNowLinkResetForTest();
  espNowLinkBegin(EspNowRadio{radioSend, radioPeer, radioRandom, radioProve});
  if (remote->knowsMac) espNowLinkExpect(remote->mac);
  remote->follow.begin((uint8_t)last, now);
}

static void run(uint32_t ms) {
  for (uint32_t end = now + ms; now < end;) {
    now += 10;
    ossm.step();
    if (otherThere) other.step();
    if (now % 5000 == 0) {
      espNowLinkHeartbeat();
      if (ossm.peer && ossm.channel) ossm.heartbeat();
      if (otherThere && other.peer && other.channel) other.heartbeat();
    }
    if (now % ESPNOW_TICK_MS == 0) espNowLinkTick(now);
    remote->step();
  }
}

// Runs until the flow ended. How long it took
static uint32_t finish(uint32_t limit = 300000) {
  uint32_t start = now;
  while (remote->flow.active() && now - start < limit) {
    run(10);
    char title[48], body[192];
    remote->flow.text("OSSM 42AB", remote->input(), now, title, sizeof(title), body, sizeof(body));
    if (!title[0] || !body[0] || strlen(body) > 150) CHECK(!"every step has a text that fits");
  }
  CHECK(!remote->flow.active());
  return now - start;
}

static void world(const char *what) {
  scenario = what;
  if (getenv("VERBOSE")) printf("wifi: %s\n", what);
  now = 100000;
  air = {{"Home", "right-password", 6}, {"New", "new-password", 11}};
  ossm = Ossm();
  other = Ossm();
  other.mac[5] = 0x11;
  otherThere = leak = false;
  delete remote;
  remote = nullptr;
}

// Both on "Home" for a while
static void atHome(const char *what) {
  world(what);
  ossm.flash = {"Home", "right-password", true};
  ossm.on();
  bootRemote();
  remote->stored = ossm.flash;
  remote->wanted = true;
  run(200000);
  CHECK(ossm.mode == Ossm::Home && !ossm.bluetooth && ossm.locked());
  CHECK(remote->input().viewer && remote->knowsMac);
}

static void atDirect(const char *what) {
  world(what);
  ossm.on();
  bootRemote();
  run(10000);
  CHECK(ossm.mode == Ossm::Direct && espNowLinkDevice(now).known);
  CHECK(remote->follow.state() == Follow::Settled && remote->channel == 1);
}

static bool bothOn(const char *ssid, int channel) {
  return ossm.mode == Ossm::Home && ossm.flash.ssid == ssid && ossm.channel == channel && remote->stored.ssid == ssid && remote->stored.home &&
         !remote->hasNext && remote->ap && remote->ap->channel == channel && espNowLinkDevice(now).known;
}

static void testChannels() {
  // Where the OSSM is, it is found
  for (int channel = 1; channel <= 13; channel++) {
    world("found on every channel");
    air = {{"Home", "right-password", channel}};
    ossm.flash = {"Home", "right-password", true};
    ossm.on();
    bootRemote();  // no network, never saw this OSSM
    run(16000);
    CHECK(espNowLinkDevice(now).known && remote->channel == channel && !remote->ap);
    CHECK(remote->follow.state() == Follow::Settled);
    // Next time at once
    bootRemote();
    run(600);
    CHECK(espNowLinkDevice(now).known && remote->channel == channel);
    // A neighbour hears it as well, but the remote ends up on the right one
    leak = true;
    bootRemote();
    run(6000);
    CHECK(remote->channel == channel);
  }

  world("a mesh: the remote takes the OSSM's access point, not the strongest");
  air = {{"Mesh", "password1", 1}, {"Mesh", "password1", 11}};
  air[0].ossmHears = false;
  ossm.flash = {"Mesh", "password1", true};
  ossm.on();
  bootRemote();
  remote->preferred = 1;
  remote->stored = ossm.flash;
  remote->wanted = true;
  run(40000);
  CHECK(remote->ap && remote->ap->channel == 11 && espNowLinkDevice(now).known && remote->input().viewer);
  // The OSSM moves to the other access point
  air[0].ossmHears = true;
  air[1].ossmHears = false;
  run(30000);
  CHECK(ossm.channel == 1 && remote->ap && remote->ap->channel == 1 && espNowLinkDevice(now).known);

  // No access point here on its channel: in control, without WiFi
  air[1].ossmHears = true;
  air[0].ossmHears = air[1].remoteHears = false;
  run(40000);
  CHECK(ossm.channel == 11 && !remote->ap && remote->channel == 11 && espNowLinkDevice(now).known);
  CHECK(remote->follow.noAccessPoint());
  air[1].remoteHears = true;
  run(130000);
  CHECK(remote->input().viewer);

  atHome("the router restarts");
  air[0].up = false;
  run(10000);
  run(50000);  // the OSSM gives up after 30 s and works directly
  CHECK(ossm.mode == Ossm::Unavailable && espNowLinkDevice(now).known && remote->channel == 1 && !remote->ap);
  CHECK(espNowLinkDevice(now).status.flags & DEVICE_FLAG_WANTS_WIFI);
  air[0].up = true;
  run(200000);
  CHECK(remote->input().viewer && remote->ap->channel == 6);

  atHome("the OSSM is off: the WiFi stays usable");
  ossm.off();
  run(60000);
  remote->offWifi = 0;
  run(600000);
  CHECK(remote->offWifi < 60000);
  remote->stay = true;
  remote->offWifi = 0;
  run(600000);
  CHECK(remote->offWifi < 6000);
  ossm.on();
  run(15000);
  CHECK(remote->input().viewer);

  atDirect("the remote wants WiFi, the OSSM works directly");
  remote->stored = {"Home", "right-password", true};
  remote->wanted = true;
  bootRemote();
  run(60000);
  CHECK(!remote->ap && remote->channel == 1 && espNowLinkDevice(now).known);

  // Firmware without these fields
  for (bool link : {true, false}) {
    atHome("older firmware");
    ossm.modern = false;
    ossm.link = link;
    ossm.on();
    bootRemote();
    run(60000);
    CHECK(remote->ap && remote->ap->channel == 6 && espNowLinkConnected(now));
    air[0].up = false;
    run(100000);
    CHECK(remote->channel == 1 && espNowLinkConnected(now));
  }

  world("somebody else's OSSM");
  other.on();
  otherThere = true;
  ossm.on();
  bootRemote();
  remote->knowsMac = true;
  memcpy(remote->mac, ossm.mac, 6);
  bootRemote();
  ossm.off();
  run(30000);
  CHECK(!espNowLinkConnected(now) && !espNowLinkPaired());
  CHECK(!other.peer);  // it is not bothered either
  espNowLinkSearchAll();
  remote->follow.pin(1, now);
  espNowLinkSearchAll();
  run(100);
  EspNowCandidate found[ESPNOW_CANDIDATES];
  CHECK(espNowLinkCandidates(found, now) == 1 && memcmp(found[0].mac, other.mac, 6) == 0);
  espNowLinkPair(found[0].mac);
  remote->follow.release(now);
  run(3000);
  CHECK(espNowLinkDevice(now).known && memcmp(espNowLinkDevice(now).status.deviceId, other.mac, 6) == 0);
  // Back to its own
  ossm.on();
  run(5000);
  uint32_t generation = espNowLinkDevice(now).generation;
  espNowLinkPair(ossm.mac);
  remote->follow.search(now);
  run(3000);
  CHECK(espNowLinkDevice(now).known && memcmp(espNowLinkDevice(now).status.deviceId, ossm.mac, 6) == 0);
  CHECK(espNowLinkDevice(now).generation > generation);
}

static void testSetup() {
  WifiFlow *flow;
  atDirect("the first network, in one go");
  flow = &remote->flow;
  flow->setup("New", "new-password", false, now);
  uint32_t took = finish();
  CHECK(flow->step() == FlowStep::Done && flow->note() == FlowNote::None);
  CHECK(bothOn("New", 11) && !ossm.bluetooth);
  CHECK(took < 60000);
  if (getenv("VERBOSE")) printf("  took %u ms\n", (unsigned)took);

  // It stays, whichever is switched on first
  ossm.on();
  bootRemote();
  run(20000);
  CHECK(bothOn("New", 11) && remote->input().viewer);

  atHome("another network while the old one works");
  flow = &remote->flow;
  flow->setup("New", "new-password", false, now);
  took = finish();
  CHECK(flow->step() == FlowStep::Done && bothOn("New", 11) && took < 70000);
  if (getenv("VERBOSE")) printf("  took %u ms\n", (unsigned)took);

  atHome("a wrong password changes nothing");
  uint32_t boot = ossm.boot;
  flow = &remote->flow;
  flow->setup("New", "wrong", false, now);
  finish();
  CHECK(flow->step() == FlowStep::Failed && flow->error() == FlowError::WrongPassword);
  run(10000);
  CHECK(bothOn("Home", 6) && ossm.boot == boot && remote->input().viewer);
  flow->setup("Nowhere", "whatever1", false, now);
  finish();
  CHECK(flow->error() == FlowError::NetworkNotFound);
  // And then the right one
  flow->setup("New", "new-password", false, now);
  finish();
  CHECK(flow->step() == FlowStep::Done && bothOn("New", 11));

  atHome("the OSSM does not get on it: both go back");
  air[1].ossmHears = false;
  flow = &remote->flow;
  flow->setup("New", "new-password", false, now);
  finish();
  CHECK(flow->step() == FlowStep::Failed && flow->error() == FlowError::OssmWifi);
  CHECK((ossm.flash == Choice{"Home", "right-password", true}));
  run(45000);
  CHECK(bothOn("Home", 6) && remote->input().viewer);

  // Again right after the failure, and again: still home in the end
  flow->setup("New", "new-password", false, now);
  finish();
  flow->setup("New", "new-password", false, now);
  finish();
  CHECK(flow->error() == FlowError::OssmWifi);
  run(45000);
  CHECK(bothOn("Home", 6));

  atDirect("the first network fails for the OSSM");
  air[1].ossmHears = false;
  flow = &remote->flow;
  flow->setup("New", "new-password", false, now);
  finish();
  run(10000);
  CHECK(flow->error() == FlowError::OssmWifi && ossm.mode == Ossm::Direct && espNowLinkDevice(now).known);
  CHECK(remote->stored.ssid.empty() && !remote->hasNext);

  atHome("without the key: switch it off and on");
  remote->hasKey = false;
  flow = &remote->flow;
  flow->setup("New", "new-password", false, now);
  run(20000);
  CHECK(flow->step() == FlowStep::Restart && ossm.flash.ssid == "Home");
  ossm.off();
  run(3000);
  ossm.on();
  finish();
  CHECK(flow->step() == FlowStep::Done && bothOn("New", 11));

  atHome("nobody switches it off and on");
  remote->hasKey = false;
  flow = &remote->flow;
  flow->setup("New", "new-password", false, now);
  finish();
  CHECK(flow->error() == FlowError::NoAnswer);
  run(20000);
  CHECK(bothOn("Home", 6));

  atHome("answers get lost");
  ossm.loseAnswers = 3;
  flow = &remote->flow;
  flow->setup("New", "new-password", false, now);
  finish();
  CHECK(flow->step() == FlowStep::Done && bothOn("New", 11));

  atHome("it moves");
  ossm.moving = 1;
  ossm.state = 3;
  run(2000);
  flow = &remote->flow;
  flow->setup("New", "new-password", false, now);
  finish();
  CHECK(flow->error() == FlowError::Moving);
  run(10000);
  CHECK(bothOn("Home", 6));

  world("the OSSM is switched on later");
  bootRemote();
  flow = &remote->flow;
  flow->setup("New", "new-password", false, now);
  run(30000);
  ossm.on();
  finish();
  CHECK(flow->step() == FlowStep::Done && bothOn("New", 11));

  atDirect("a guest network");
  remote->clientIsolation = true;
  flow = &remote->flow;
  flow->setup("New", "new-password", false, now);
  finish();
  CHECK(flow->step() == FlowStep::Done && flow->note() == FlowNote::NoViewer && bothOn("New", 11));

  atDirect("a mesh during the setup");
  air = {{"New", "new-password", 1}, {"New", "new-password", 11}};
  air[0].ossmHears = false;
  remote->preferred = 1;
  flow = &remote->flow;
  flow->setup("New", "new-password", false, now);
  finish();
  CHECK(flow->step() == FlowStep::Done && flow->note() == FlowNote::None && bothOn("New", 11));

  atDirect("the remote is not near the OSSM's access point");
  air = {{"New", "new-password", 1}, {"New", "new-password", 11}};
  air[0].ossmHears = air[1].remoteHears = false;
  flow = &remote->flow;
  flow->setup("New", "new-password", false, now);
  finish();
  CHECK(flow->step() == FlowStep::Done && flow->note() == FlowNote::NoAccessPoint && espNowLinkDevice(now).known);
  {
    char title[64], body[200];
    flow->text("OSSM", remote->input(), now, title, sizeof(title), body, sizeof(body));
    CHECK(strstr(body, "closer to the access point") != nullptr);
    // Carried closer: the page tells how it is now
    air[1].remoteHears = true;
    run(130000);
    CHECK(bothOn("New", 11));
    flow->text("OSSM", remote->input(), now, title, sizeof(title), body, sizeof(body));
    CHECK(strstr(body, "Both use New") != nullptr);
  }

  scenario = "heard on a neighbouring channel";
  {
    struct FakeRadio : FollowRadio {
      int tuned = 0, joins = 0, joined = 0;
      void tune(uint8_t channel) override { tuned = channel; }
      void leave() override {}
      void join(uint8_t channel) override { joins++; joined = channel; }
      void probe() override {}
    } fake;
    ChannelFollow near(fake);
    FollowInput in;
    in.wanted = in.link = in.known = in.wifiFields = in.sameNetwork = true;
    in.channel = 5;
    uint32_t t = 1000;
    near.begin(6, t);
    in.messages = 1;
    near.update(in, t += 10);
    for (int i = 0; i < 20; i++) near.update(in, t += 10);
    CHECK(fake.joins == 0);
    in.messages = 2;
    near.update(in, t += 10);
    near.update(in, t += 10);
    CHECK(fake.tuned == 5 && fake.joins == 1 && fake.joined == 5);
  }

  // Firmware from before these commands
  for (bool link : {true, false}) {
    atDirect("older firmware, no WiFi yet");
    ossm.modern = false;
    ossm.link = link;
    ossm.on();
    run(15000);
    flow = &remote->flow;
    flow->setup("New", "new-password", false, now);
    finish();
    CHECK(flow->step() == FlowStep::Done && bothOn("New", 11) == link);
    CHECK(remote->stored.ssid == "New" && remote->ap && ossm.flash.ssid == "New");
    flow->setup("Home", "right-password", false, now);
    finish();
    CHECK(flow->error() == FlowError::OldFirmware);
    run(40000);
    CHECK(remote->stored.ssid == "New" && remote->ap);
  }
}

static void testInterrupted() {
  // Cancel, or the power of either goes, at any moment. Whatever happens: the
  // OSSM has one of the two networks complete, and both meet again.
  for (int what = 0; what < 4; what++) {
    for (bool home : {true, false}) {
      for (uint32_t at = 0; at <= 45000; at += 700) {
        std::string name = std::string(what == 0 ? "cancel" : what == 1 ? "the remote loses power" : what == 2 ? "the OSSM loses power" : "both lose power") +
                           (home ? ", from a network, " : ", from direct, ") + std::to_string(at);
        if (home) atHome(name.c_str());
        else atDirect(name.c_str());
        const Choice before = ossm.flash;
        remote->flow.setup("New", "new-password", false, now);
        run(at);
        if (what == 0) remote->flow.cancel(now);
        if (what == 1 || what == 3) bootRemote();
        if (what >= 2) { ossm.off(); run(2000); ossm.on(); }
        // The setup of the OSSM ends by itself after 3 minutes
        run(what == 1 ? 330000 : 240000);
        CHECK(ossm.flash == before || (ossm.flash.ssid == "New" && ossm.flash.password == "new-password"));
        CHECK(espNowLinkDevice(now).known);
        CHECK(!remote->flow.active());
        if (ossm.flash.ssid == "New") {
          CHECK(bothOn("New", 11));
        } else {
          CHECK(remote->stored.ssid == before.ssid);
          if (home) CHECK(remote->input().viewer);
          else CHECK(ossm.mode == Ossm::Direct);
        }
      }
    }
  }
}

static void testChanges() {
  WifiFlow *flow;
  atHome("directly, and back");
  flow = &remote->flow;
  flow->direct(now);
  finish();
  CHECK(flow->step() == FlowStep::Done && flow->note() == FlowNote::None);
  CHECK(ossm.mode == Ossm::Direct && ossm.flash.ssid == "Home" && remote->stored.ssid == "Home" && !remote->stored.home);
  CHECK(espNowLinkDevice(now).known && !remote->ap);
  ossm.on();
  bootRemote();
  run(10000);
  CHECK(ossm.mode == Ossm::Direct && espNowLinkDevice(now).known && !remote->ap);
  flow = &remote->flow;
  flow->home("Home", "right-password", now);
  finish();
  CHECK(flow->step() == FlowStep::Done && bothOn("Home", 6) && remote->input().viewer);

  // Already there
  flow->home("Home", "right-password", now);
  CHECK(finish() < 3000 && flow->step() == FlowStep::Done);

  // Erasing, on both
  flow->forget(now);
  finish();
  CHECK(flow->step() == FlowStep::Done && flow->note() == FlowNote::None);
  CHECK(ossm.flash.ssid.empty() && remote->stored.ssid.empty() && espNowLinkDevice(now).known);

  atDirect("the OSSM does not have the remote's network");
  remote->stored = {"New", "new-password", false};
  flow = &remote->flow;
  flow->home("New", "new-password", now);
  finish();
  CHECK(flow->step() == FlowStep::Done && bothOn("New", 11));

  atHome("directly without the key: the remote is, the OSSM stays");
  remote->hasKey = false;
  flow = &remote->flow;
  flow->direct(now);
  finish();
  CHECK(flow->step() == FlowStep::Done && flow->note() == FlowNote::OssmOnWifi);
  run(10000);
  CHECK(ossm.mode == Ossm::Home && !remote->ap && espNowLinkDevice(now).known);
  flow->forget(now);
  finish();
  CHECK(flow->note() == FlowNote::OssmRemembers && remote->stored.ssid.empty() && ossm.flash.ssid == "Home");

  atHome("the OSSM is off");
  ossm.off();
  run(15000);
  flow = &remote->flow;
  flow->reconnect(now);
  finish();
  CHECK(flow->error() == FlowError::NoAnswer);
  flow->direct(now);
  finish();
  CHECK(flow->error() == FlowError::NoAnswer && !remote->stored.home);
  ossm.on();
  run(20000);
  CHECK(espNowLinkDevice(now).known);
  flow->reconnect(now);
  CHECK(finish() < 3000 && flow->step() == FlowStep::Done);

  atHome("reconnecting while it runs is allowed, nothing else");
  ossm.moving = 1;
  ossm.state = 3;
  run(2000);
  flow = &remote->flow;
  flow->reconnect(now);
  finish();
  CHECK(flow->step() == FlowStep::Done);
  size_t sent = ossm.commands.size();
  flow->direct(now);
  finish();
  CHECK(flow->error() == FlowError::Moving && ossm.commands.size() == sent);
  flow->pair(other.mac, now);
  finish();
  uint8_t mac[6];
  CHECK(flow->error() == FlowError::Moving && espNowLinkIdentity(mac) && memcmp(mac, ossm.mac, 6) == 0);
  ossm.moving = 0;
  ossm.state = 1;
  run(2000);
  CHECK(flow->retry(now));
  finish();
  // The other one is off: nothing changes
  CHECK(flow->error() == FlowError::NoAnswer);
  run(20000);
  CHECK(espNowLinkIdentity(mac) && memcmp(mac, ossm.mac, 6) == 0 && remote->pairedWith == 0 && bothOn("Home", 6));

  atHome("another OSSM");
  otherThere = true;
  other.on();
  run(10000);
  flow = &remote->flow;
  espNowLinkSearchAll();
  flow->pair(other.mac, now);
  finish();
  CHECK(flow->step() == FlowStep::Done && remote->pairedWith == 10);
  CHECK(espNowLinkIdentity(mac) && memcmp(mac, other.mac, 6) == 0 && espNowLinkConnected(now));
  run(30000);
  CHECK(espNowLinkDevice(now).known && !remote->ap && remote->channel == 1);
  bootRemote();
  run(10000);
  CHECK(espNowLinkIdentity(mac) && memcmp(mac, other.mac, 6) == 0 && espNowLinkDevice(now).known);
  // Once more with the same one: only its key is read again
  flow = &remote->flow;
  flow->pair(other.mac, now);
  CHECK(finish() < 3000 && flow->step() == FlowStep::Done && remote->pairedWith == 1);
  flow->pair(ossm.mac, now);
  finish();
  CHECK(flow->step() == FlowStep::Done && remote->pairedWith == 11);
  run(20000);
  CHECK(bothOn("Home", 6));

  atDirect("trying again");
  flow = &remote->flow;
  flow->setup("New", "wrong-password", false, now);
  finish();
  CHECK(flow->error() == FlowError::WrongPassword && !flow->retry(now));
  flow->setup("New", "new-password", false, now);
  ossm.off();
  finish();
  CHECK(flow->error() == FlowError::NoAnswer);
  ossm.on();
  CHECK(flow->retry(now));
  finish();
  CHECK(flow->step() == FlowStep::Done && bothOn("New", 11));
}

static void testNewKey() {
  atHome("a new access key");
  WifiFlow *flow = &remote->flow;
  std::vector<uint8_t> old = ossm.key;
  flow->newKey("Home", "right-password", now);
  finish();
  CHECK(flow->step() == FlowStep::Done && bothOn("Home", 6) && remote->input().viewer);
  CHECK(ossm.key != old && remote->key == ossm.key && !remote->mayReplace);
  CHECK(ossm.commands.size() == 1 && ossm.commands[0] == 48);
  // It works from now on
  flow->direct(now);
  finish();
  CHECK(flow->step() == FlowStep::Done && flow->note() == FlowNote::None && ossm.mode == Ossm::Direct);

  atHome("a new access key, and the answer is lost");
  ossm.loseAnswers = 1;
  flow = &remote->flow;
  flow->newKey("Home", "right-password", now);
  finish();
  CHECK(flow->step() == FlowStep::Done && bothOn("Home", 6) && remote->key == ossm.key);

  atHome("a new access key without the old one");
  remote->hasKey = false;
  flow = &remote->flow;
  flow->newKey("Home", "right-password", now);
  finish();
  CHECK(flow->error() == FlowError::NoKey && bothOn("Home", 6));

  atHome("firmware that cannot make a new key, or may not");
  ossm.pairing = false;
  run(2000);
  flow = &remote->flow;
  flow->newKey("Home", "right-password", now);
  finish();
  CHECK(flow->error() == FlowError::OldFirmware && ossm.commands.empty());
  ossm.pairing = ossm.fixedKey = true;
  run(2000);
  flow->newKey("Home", "right-password", now);
  finish();
  CHECK(flow->error() == FlowError::Moving && bothOn("Home", 6));

  atHome("cancelled halfway: it goes back, and the key can be read later");
  flow = &remote->flow;
  flow->newKey("Home", "right-password", now);
  while (flow->active() && flow->step() != FlowStep::Send) run(10);
  flow->cancel(now);
  run(120000);
  CHECK(bothOn("Home", 6) && remote->mayReplace);
}

static void testParts() {
  scenario = "parts";
  // RFC 4231, test case 2, and a known hash
  const uint8_t text[] = "what do ya want for nothing?";
  std::vector<uint8_t> mac = hmacSha256({'J', 'e', 'f', 'e'}, text, sizeof(text) - 1);
  CHECK(mac[0] == 0x5b && mac[1] == 0xdc && mac[2] == 0xc1 && mac[31] == 0x43);
  CHECK(deviceLinkNetworkTag("MyNetwork") == 32916);
  CHECK(deviceLinkNetworkTag("") == 0);
  const uint8_t id[6] = {0x24, 0x58, 0x7c, 0x7c, 0x42, 0xab};
  uint8_t address[6] = {0xe4, 0x58, 0x7c, 0x7c, 0x42, 0xa9};
  CHECK(deviceLinkBluetoothMatches(id, address));
  address[5] = 0xad;
  CHECK(!deviceLinkBluetoothMatches(id, address));
  address[5] = 0xa9;
  address[4] = 0x43;
  CHECK(!deviceLinkBluetoothMatches(id, address));
  char name[DEVICE_NAME_SIZE];
  deviceLinkName(id, name);
  CHECK(!strcmp(name, "OSSM 42AB"));
}

void testWifi() {
  testParts();
  testChannels();
  testSetup();
  testInterrupted();
  testChanges();
  testNewKey();
  delete remote;
  remote = nullptr;
}
