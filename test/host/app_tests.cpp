// Letting apps in: src/app_access.cpp against a small OSSM that follows
// Pairing Apps in docs/device-link.md (ossm-rs). Part of remote_tests.

#include <stdio.h>
#include <string.h>

#include <functional>
#include <string>
#include <vector>

#include "app_access.h"
#include "espnow_link.h"
#include "sha256.h"

void espNowLinkResetForTest();
extern int failures;
extern int checks;

static std::string scenario;
#define CHECK(cond)                                                                                    \
  do {                                                                                                 \
    checks++;                                                                                          \
    if (!(cond)) {                                                                                     \
      failures++;                                                                                      \
      fprintf(stderr, "%s:%d: FAILED (%s): %s\n", __FILE__, __LINE__, scenario.c_str(), #cond);        \
    }                                                                                                  \
  } while (0)

using Bytes = std::vector<uint8_t>;
static uint32_t now;
static const uint8_t MAC[6] = {0x24, 0x58, 0x7c, 0x7c, 0x42, 0xab};

static uint32_t get32(const uint8_t *b) { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }
static void put(Bytes &b, size_t at, uint32_t v, int size) {
  for (int i = 0; i < size; i++) b[at + i] = (uint8_t)(v >> (8 * i));
}

struct AppListed { uint32_t number; std::string name; int flags; uint32_t minutes; };

struct AppOssm {
  Bytes key = Bytes(32, 9);
  uint32_t session = 0, nonce = 0, seq = 0, notes = 0, ack = 0, last = 70;
  uint8_t result = 0;
  uint16_t features = 127;
  bool moving = false;
  uint32_t windowEnd = 0;
  uint32_t number = 0, code = 0, until = 0;
  int ask = 0, outcome = 0, repeats = 0;
  std::string name;
  uint32_t statusAt = 0, toldAt = 0;
  std::vector<AppListed> apps;
  std::vector<int> commands;
  int lose = 0, loseCommands = 0;
  bool there = true;

  void send(const Bytes &b) {
    if (!there) return;
    if (lose > 0) { lose--; return; }
    espNowLinkReceive(MAC, b.data(), (int)b.size(), now);
  }
  void status() {
    statusAt = now;
    Bytes b(DEVICE_STATUS_SIZE, 0);
    memcpy(b.data(), "OSSM", 4);
    b[4] = 1; b[5] = 3;
    put(b, 6, features, 2);
    memcpy(&b[8], MAC, 6);
    b[14] = moving ? 3 : 1;
    put(b, 16, 5, 4); put(b, 20, nonce, 4); put(b, 24, session, 4);
    put(b, 28, session ? ++seq : 0, 4); put(b, 32, ack, 4);
    b[36] = result;
    put(b, 38, moving ? 3 : 2, 2);
    send(b);
  }
  Bytes note(int kind) {
    Bytes b(DEVICE_NOTE_SIZE, 0);
    memcpy(b.data(), "OSSM", 4);
    b[4] = 1; b[5] = (uint8_t)kind;
    put(b, 8, session, 4); put(b, 12, ++notes, 4);
    return b;
  }
  void sign(Bytes &b) {
    uint8_t data[DEVICE_NOTE_DATA_SIZE];
    deviceLinkNoteData(MAC, b.data(), data);
    Bytes proof = hmacSha256(key, data, sizeof(data));
    memcpy(&b[52], proof.data(), 16);
  }
  int window() { return windowEnd > now ? (int)(windowEnd - now + 999) / 1000 : 0; }
  Bytes request() {
    Bytes b = note(4);
    put(b, 16, number, 4);
    if (number) {
      put(b, 20, code, 4);
      b[24] = (uint8_t)ask;
      b[25] = (uint8_t)((until - now + 999) / 1000);
      memcpy(&b[28], name.data(), name.size());
    }
    b[26] = (uint8_t)window();
    b[27] = (uint8_t)outcome;
    sign(b);
    return b;
  }
  void tell() { toldAt = now; send(request()); }
  void settle(int how) {
    outcome = how;
    if (ask == 1) windowEnd = 0;
    number = 0;
    repeats = 4;
    tell();
  }
  void asks(int what, uint32_t n, uint32_t c, const char *who) {
    ask = what; number = n; code = c; name = who; until = now + 60000; outcome = 0; repeats = 4;
    tell();
  }
  void receive(const Bytes &b) {
    if (!there) return;
    if (b.size() == sizeof(struct_message)) return;
    if (b[5] == 1) {
      if (!session || get32(&b[8]) != nonce) { session = ++last; nonce = get32(&b[8]); seq = ack = notes = 0; result = 0; }
      status();
      return;
    }
    if (loseCommands > 0) { loseCommands--; return; }
    if (get32(&b[8]) != session || get32(&b[12]) <= ack) return;
    ack = get32(&b[12]);
    int command = (int)get32(&b[16]);
    float value;
    memcpy(&value, &b[20], 4);
    uint32_t v = (uint32_t)value;
    commands.push_back(command);
    result = 0;
    uint8_t data[DEVICE_PROOF_DATA_SIZE];
    deviceLinkProofData(MAC, b.data(), data);
    Bytes proof = hmacSha256(key, data, sizeof(data));
    bool news = false;
    if (command < 44) {}
    else if (!(features & 64)) result = 4;
    else if (b.size() != 40 || memcmp(&b[24], proof.data(), 16)) result = 7;
    else if (command == 44 && v == 1) { if (moving) result = 2; else { windowEnd = now + 120000; outcome = 0; repeats = 4; news = true; } }
    else if (command == 44) { windowEnd = 0; if (number && ask == 1) { status(); settle(2); return; } news = true; }
    else if (command == 45 || command == 46) {
      if (!number || number != v) result = 3;
      else if (command == 45 && ask == 1 && moving) result = 2;
      else {
        if (command == 45 && ask == 1) apps.push_back({0x112233, name, 1, DEVICE_NEVER});
        status();
        settle(command == 45 ? 1 : 2);
        return;
      }
    } else if (command == 47) {
      size_t before = apps.size();
      for (size_t i = 0; i < apps.size();) if (apps[i].number == v) apps.erase(apps.begin() + i); else i++;
      if (apps.size() == before) result = 3;
    }
    status();
    if (command == 49 && result == 0) {
      Bytes n = note(5);
      n[20] = (uint8_t)v;
      n[21] = (uint8_t)apps.size();
      put(n, 24, DEVICE_NEVER, 4);
      if (v < apps.size()) {
        put(n, 16, apps[v].number, 4);
        n[22] = (uint8_t)apps[v].flags;
        put(n, 24, apps[v].minutes, 4);
        memcpy(&n[28], apps[v].name.data(), apps[v].name.size());
      }
      sign(n);
      send(n);
    }
    if (news) tell();
  }
  void step() {
    if (session && now - statusAt >= 1000) status();
    if (number && now >= until) settle(3);
    if (number || window()) repeats = 4;
    if (session && repeats > 0 && now - toldAt >= 500) { repeats--; tell(); }
  }
};
static AppOssm ossm;

struct AppTestHost : AppHost {
  Bytes key = Bytes(32, 9);
  bool hasKey = true;
  uint32_t command(int32_t c, float v) override { return espNowLinkCommand(c, v, espNowLinkDevice(now).generation, now); }
  bool prove(const uint8_t *data, size_t len, uint8_t out[DEVICE_PROOF_SIZE]) override {
    if (!hasKey) return false;
    memcpy(out, hmacSha256(key, data, len).data(), DEVICE_PROOF_SIZE);
    return true;
  }
};
static AppTestHost host;
static AppAccess access(host);

static bool radioSend(const uint8_t *, const uint8_t *data, size_t len) { ossm.receive(Bytes(data, data + len)); return true; }
static uint32_t nonces = 1;
static uint32_t radioRandom() { return ++nonces; }
static bool radioPeer(const uint8_t *, const uint8_t *) { return true; }
static bool radioProve(const uint8_t *data, size_t len, uint8_t *out) { return host.prove(data, len, out); }

static void heartbeat() {
  struct_message p = m5HeartbeatPacket();
  p.esp_target = M5_ID;
  p.esp_command = CMD_PATTERN_ENGINE;
  p.esp_value = 1;
  espNowLinkReceive(MAC, (uint8_t *)&p, sizeof(p), now);
}

static void run(uint32_t ms) {
  for (uint32_t end = now + ms; now < end;) {
    now += 10;
    ossm.step();
    if (now % ESPNOW_TICK_MS == 0) espNowLinkTick(now);
    if (ossm.there && now % 5000 == 0) heartbeat();
    // As main.cpp
    EspNowDevice device = espNowLinkDevice(now);
    uint8_t note[DEVICE_NOTE_SIZE];
    while (espNowLinkTakeNote(note)) access.receive(note, device, now);
    access.update(device, now);
  }
}

static void begin(const char *what) {
  scenario = what;
  if (getenv("VERBOSE")) printf("apps: %s\n", what);
  now = 100000;
  ossm = AppOssm();
  host = AppTestHost();
  access.~AppAccess();
  new (&access) AppAccess(host);
  espNowLinkResetForTest();
  espNowLinkBegin(EspNowRadio{radioSend, radioPeer, radioRandom, radioProve});
  heartbeat();
  run(500);
  CHECK(espNowLinkDevice(now).known && AppAccess::supported(espNowLinkDevice(now)));
}

static bool open() {
  access.open(now);
  run(200);
  return access.step() == AppStep::Open;
}

static void testPairing() {
  begin("allowed");
  CHECK(open() && access.windowSeconds() == 120 && ossm.commands == std::vector<int>{44});
  run(20000);
  CHECK(access.step() == AppStep::Open && access.windowSeconds() == 100 && ossm.commands.size() == 1);
  ossm.asks(1, 0xABCDEF, 481205, "OST on laptop");
  run(20);
  const AppRequest &r = access.request();
  char code[8];
  appCodeText(r.code, code);
  CHECK(access.step() == AppStep::Asked && r.number == 0xABCDEF && r.ask == AppAsk::Pair && !strcmp(code, "481 205") && r.seconds == 60);
  CHECK(!strcmp(r.name, "OST on laptop") && !r.answering);
  appCodeText(42, code);
  CHECK(!strcmp(code, "000 042"));
  // Of a question that was on the screen before
  access.answer(0xABCDEE, true, now);
  access.answer(0, true, now);
  run(1000);
  CHECK(ossm.commands.size() == 1 && r.number);
  access.answer(0xABCDEF, true, now);
  CHECK(r.answering);
  run(100);
  CHECK(access.step() == AppStep::Done && access.end() == AppEnd::None && r.number == 0 && ossm.apps.size() == 1);
  CHECK(!strcmp(access.lastName(), "OST on laptop"));
  run(10000);
  CHECK(access.step() == AppStep::Done && ossm.commands == (std::vector<int>{44, 45}));
  access.close(now);
  run(1000);
  CHECK(access.step() == AppStep::Idle && ossm.commands.size() == 2);

  begin("refused");
  CHECK(open());
  ossm.asks(1, 5, 1, "OST");
  run(20);
  access.answer(5, false, now);
  run(100);
  CHECK(access.step() == AppStep::Ended && access.end() == AppEnd::Refused && ossm.apps.empty());

  begin("nobody answers");
  CHECK(open());
  ossm.asks(1, 5, 1, "OST");
  run(61000);
  CHECK(access.step() == AppStep::Ended && access.end() == AppEnd::Expired && access.request().number == 0);

  begin("the app gives up");
  CHECK(open());
  ossm.asks(1, 5, 1, "OST");
  run(3000);
  ossm.settle(4);
  run(100);
  CHECK(access.end() == AppEnd::GaveUp);

  begin("no app asks");
  CHECK(open());
  run(121000);
  CHECK(access.end() == AppEnd::NoApp);

  begin("leaving the page refuses");
  CHECK(open());
  ossm.asks(1, 5, 1, "OST");
  run(500);
  access.close(now);
  CHECK(access.request().number == 0);
  run(1000);
  CHECK(access.step() == AppStep::Idle && access.request().number == 0 && ossm.outcome == 2 && ossm.windowEnd == 0);

  begin("leaving at once");
  access.open(now);
  access.close(now);
  run(1000);
  CHECK(access.step() == AppStep::Idle && ossm.windowEnd == 0);

  begin("again after it failed: old news does not count");
  CHECK(open());
  ossm.asks(1, 5, 1, "OST");
  run(500);
  access.answer(5, false, now);
  run(50);
  CHECK(access.end() == AppEnd::Refused);
  CHECK(open());
  run(3000);
  CHECK(access.step() == AppStep::Open);
}

static void testTrouble() {
  begin("moving");
  ossm.moving = true;
  run(1000);
  access.open(now);
  run(500);
  CHECK(access.step() == AppStep::Ended && access.end() == AppEnd::Moving);
  ossm.moving = false;
  CHECK(open());
  ossm.asks(1, 5, 1, "OST");
  ossm.moving = true;
  run(100);
  access.answer(5, true, now);
  run(300);
  CHECK(access.request().number == 5 && !access.request().answering && access.refusal() == AppEnd::Moving && ossm.apps.empty());
  ossm.moving = false;
  access.answer(5, true, now);
  run(300);
  CHECK(access.step() == AppStep::Done && ossm.apps.size() == 1);

  begin("without the key");
  host.hasKey = false;
  access.open(now);
  run(500);
  CHECK(access.end() == AppEnd::NoKey);
  ossm.asks(2, 5, 0, "OST");
  run(500);
  CHECK(access.request().number == 0);

  begin("another key: nobody else puts a question here");
  ossm.key[3] ^= 1;
  ossm.asks(2, 5, 0, "Not the OSSM");
  run(2000);
  CHECK(access.request().number == 0);

  begin("changed on the way, repeated, or of another session");
  ossm.asks(2, 5, 0, "OST");
  ossm.repeats = 0;
  ossm.number = 0;
  Bytes real = ossm.request();
  ossm.number = 6;
  real = ossm.request();
  for (int at : {8, 16, 20, 24, 25, 30, 60}) {
    Bytes bad = real;
    bad[at] ^= 1;
    ossm.send(bad);
    ossm.number = 0;
    run(20);
    CHECK(access.request().number != 6 && access.request().number != 7);
  }
  ossm.repeats = 0;
  ossm.send(real);
  run(20);
  CHECK(access.request().number == 6);
  ossm.settle(2);
  run(20);
  CHECK(access.request().number == 0);
  ossm.send(real);
  run(20);
  CHECK(access.request().number == 0);

  begin("lost packets");
  ossm.loseCommands = 2;
  access.open(now);
  run(1500);
  CHECK(access.step() == AppStep::Open);
  ossm.asks(1, 5, 1, "OST");
  run(50);
  ossm.lose = 3;  // the answer, and the first news about it
  access.answer(5, true, now);
  run(3000);
  CHECK(access.step() == AppStep::Done && ossm.apps.size() == 1);

  begin("the OSSM goes away");
  CHECK(open());
  ossm.asks(1, 5, 1, "OST");
  run(500);
  ossm.there = false;
  run(6000);
  CHECK(access.request().number == 0 && access.step() == AppStep::Ended && access.end() == AppEnd::NoAnswer);
  access.open(now);
  run(6000);
  CHECK(access.end() == AppEnd::NoAnswer);

  begin("older firmware");
  ossm.features = 63;
  run(2000);
  CHECK(!AppAccess::supported(espNowLinkDevice(now)));
  access.show(true);
  run(5000);
  CHECK(ossm.commands.empty());
}

static void testControl() {
  begin("control");
  ossm.moving = true;  // also then
  run(1000);
  ossm.asks(2, 9, 0, "OST on laptop");
  run(20);
  CHECK(access.request().number == 9 && access.request().ask == AppAsk::Control && access.step() == AppStep::Idle);
  access.answer(9, true, now);
  run(100);
  CHECK(access.request().number == 0 && ossm.outcome == 1 && access.step() == AppStep::Idle);
  // Closing a page that did not open anything refuses nothing
  ossm.asks(2, 10, 0, "OST on laptop");
  run(20);
  access.close(now);
  run(500);
  CHECK(access.request().number == 10);
}

static void testList() {
  begin("the list");
  ossm.apps = {{0x112233, "OST on laptop", 3, DEVICE_NEVER}, {0x445566, "OST in Chrome", 0, 95}, {0x778899, "Old", 0, DEVICE_NEVER}};
  run(3000);
  CHECK(!access.listed() && ossm.commands.empty());
  access.show(true);
  run(2000);
  CHECK(access.listed() && access.count() == 3 && ossm.commands.size() == 3);
  CHECK(access.app(0).number == 0x112233 && access.app(0).connected && access.app(0).mayControl);
  CHECK(!strcmp(access.app(1).name, "OST in Chrome") && access.app(1).minutes == 95 && !access.app(1).connected);
  char seen[24];
  appSeenText(access.app(0), seen, sizeof(seen));
  CHECK(!strcmp(seen, "May control"));
  appSeenText(access.app(1), seen, sizeof(seen));
  CHECK(!strcmp(seen, "1 h ago"));
  appSeenText(access.app(2), seen, sizeof(seen));
  CHECK(!strcmp(seen, "Not seen yet"));
  access.forget(0x112233, now);
  run(1500);
  CHECK(access.count() == 2 && access.app(0).number == 0x445566 && ossm.apps.size() == 2);
  // Its answer got lost
  ossm.lose = 1;
  access.forget(0x445566, now);
  run(3000);
  CHECK(access.count() == 1 && ossm.apps.size() == 1);
  access.forget(0x778899, now);
  run(2000);
  CHECK(access.listed() && access.count() == 0);
  access.show(false);
  run(500);
  size_t sent = ossm.commands.size();
  run(10000);
  CHECK(ossm.commands.size() == sent);
}

void testApps() {
  testPairing();
  testTrouble();
  testControl();
  testList();
}
