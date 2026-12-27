// The name of the OSSM (ossm_name.h) and the first start (onboarding.h), on
// their own. Part of remote_tests, see test/run.sh.

#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "onboarding.h"
#include "ossm_name.h"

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

// ---- The name ----

static std::vector<std::string> sentNames;
static uint32_t nextCounter;
static uint32_t sendName(const char *name, uint32_t, uint32_t) {
  sentNames.push_back(name);
  return nextCounter ? ++nextCounter : 0;
}

static void testName() {
  EspNowDevice device = {};
  device.link = device.known = true;
  device.generation = 3;
  device.status.features = DEVICE_FEATURE_NAME;
  uint32_t now = 5000;
  auto begin = [&](OssmName &name, const char *wanted) {
    sentNames.clear();
    nextCounter = 10;
    name.start(wanted, now);
    name.update(device, now);
  };

  OssmName name(sendName);
  CHECK(name.step() == NameStep::Idle);
  begin(name, "  Bedroom ");
  CHECK(name.step() == NameStep::Busy && sentNames.size() == 1 && sentNames[0] == "Bedroom");
  name.update(device, now += 100);
  CHECK(sentNames.size() == 1 && name.step() == NameStep::Busy);
  device.status.ack = 11;
  strcpy(device.status.name, "Bedroom");
  name.update(device, now += 100);
  CHECK(name.step() == NameStep::Done);
  // The same once more is fine, but it does ask
  begin(name, "Bedroom");
  name.update(device, now += 10);
  CHECK(sentNames.size() == 1 && name.step() == NameStep::Done);
  // None again
  begin(name, " ");
  CHECK(sentNames.size() == 1 && sentNames[0].empty() && name.step() == NameStep::Busy);
  device.status.name[0] = '\0';
  name.update(device, now += 100);
  CHECK(name.step() == NameStep::Done);

  // A frame that got lost is sent again, not for ever
  begin(name, "Attic");
  for (int i = 0; i < 100 && name.step() == NameStep::Busy; i++) name.update(device, now += 100);
  CHECK(sentNames.size() == OSSM_NAME_TRIES && name.error() == NameError::NoAnswer);
  CHECK(ossmNameErrorText(name.error())[0]);
  // Refused, and only by the answer to this command
  for (CommandResult result : {CommandResult::NotPaired, CommandResult::Invalid, CommandResult::Unsupported}) {
    device.status.ack = 9;
    device.status.result = result;
    begin(name, "Attic");
    name.update(device, now += 100);
    CHECK(name.step() == NameStep::Busy);
    device.status.ack = 11;
    name.update(device, now += 100);
    CHECK(name.step() == NameStep::Failed);
    CHECK(name.error() == (result == CommandResult::NotPaired ? NameError::Locked : NameError::Refused));
  }
  device.status.result = CommandResult::Ok;
  // It is gone for a moment
  begin(name, "Attic");
  device.known = false;
  name.update(device, now += 1100);
  CHECK(sentNames.size() == 1 && name.step() == NameStep::Busy);
  device.known = true;
  device.generation++;
  name.update(device, now += 1100);
  CHECK(sentNames.size() == 2);
  strcpy(device.status.name, "Attic");
  name.update(device, now += 100);
  CHECK(name.step() == NameStep::Done);
  // Never sent
  for (const char *bad : {"123456789012345678901", "a\"b", "a\\b", "caf\xc3\xa9", "a\nb"}) {
    begin(name, bad);
    CHECK(sentNames.empty() && name.error() == NameError::Refused);
  }
  begin(name, "12345678901234567890");
  CHECK(sentNames.size() == 1);

  device.status.features = 0;
  CHECK(!OssmName::supported(device));
}

// ---- The first start ----

struct FakeSetup : OnboardingHost {
  SetupStep step = SetupStep::Off;
  SetupUse use = SetupUse::Remote;
  std::string did;
  void store(SetupStep s, SetupUse u) override { step = s; use = u; }
  void wifi() override { did += "wifi "; }
  void direct() override { did += "direct "; }
  void streaming(bool on) override { did += on ? "ost-on " : "ost-off "; }
  void connectOst() override { did += "connect "; }
  bool only(const char *what) {
    bool same = did == what;
    if (!same) fprintf(stderr, "did \"%s\", not \"%s\"\n", did.c_str(), what);
    did.clear();
    return same;
  }
};

static void testOnboarding() {
  FakeSetup host;
  uint32_t now = 1000;
  OnboardingInput in;
  auto run = [&](Onboarding &o, uint32_t ms) { for (uint32_t end = now + ms; now < end;) o.update(in, now += 50); };
  auto toUse = [&](Onboarding &o) {
    in = {};
    in.found = in.canName = true;
    o.start(now);
    run(o, 2000);
    o.next();
    host.did.clear();
  };

  {
    Onboarding o(host);
    CHECK(!o.active());
    o.update(in, now);
    CHECK(!o.active() && host.did.empty());
    // As long as it takes, and long enough to read what was found
    o.start(now);
    CHECK(o.active() && o.step() == SetupStep::Find && !o.canGoBack());
    run(o, 600000);
    CHECK(o.step() == SetupStep::Find);
    in.found = in.canName = true;
    run(o, 1000);
    in.found = false;  // not for good
    run(o, 100);
    in.found = true;
    run(o, 1000);
    CHECK(o.step() == SetupStep::Find);
    run(o, 1000);
    CHECK(o.step() == SetupStep::Name && host.step == SetupStep::Name && !o.canGoBack());
    o.next();
    CHECK(o.step() == SetupStep::Use && o.canGoBack());
    o.back();
    CHECK(o.step() == SetupStep::Name);
    o.next();
    // Just this remote: ready at once
    o.use(SetupUse::Remote);
    CHECK(o.step() == SetupStep::Ready && host.only("ost-off direct "));
    CHECK(!o.canGoBack());
    o.next();
    CHECK(!o.active() && host.step == SetupStep::Off);
    run(o, 5000);
    CHECK(!o.active());
  }
  {
    // Older firmware on the OSSM has no name
    Onboarding o(host);
    in = {};
    in.found = true;
    o.start(now);
    run(o, 2000);
    CHECK(o.step() == SetupStep::Use && !o.canGoBack());
    // The original firmware has none of this
    in.original = true;
    run(o, 50);
    CHECK(!o.active());
  }
  {
    // The phone too
    Onboarding o(host);
    toUse(o);
    o.use(SetupUse::Phone);
    CHECK(o.step() == SetupStep::Wifi && host.only("ost-off wifi "));
    run(o, 60000);
    CHECK(o.step() == SetupStep::Wifi && host.did.empty());
    in.onWifi = true;
    run(o, 50);
    CHECK(o.step() == SetupStep::Phone && host.did.empty());
    o.back();
    CHECK(o.step() == SetupStep::Use);
    o.use(SetupUse::Phone);
    run(o, 50);
    o.next();
    CHECK(o.step() == SetupStep::Ready);
    o.leave();
    CHECK(!o.active());
  }
  {
    // Streaming: OST only once the WiFi works
    Onboarding o(host);
    toUse(o);
    o.use(SetupUse::Streaming);
    CHECK(host.only("wifi ") && host.use == SetupUse::Streaming);
    in.onWifi = true;
    run(o, 50);
    CHECK(o.step() == SetupStep::Ost && host.only("ost-on connect "));
    run(o, 5000);
    CHECK(o.step() == SetupStep::Ost && host.did.empty());
    in.ostAdded = true;
    run(o, 50);
    CHECK(o.step() == SetupStep::Ready);
  }
  {
    // The WiFi does not work: directly, and OST stays as it was
    Onboarding o(host);
    toUse(o);
    o.use(SetupUse::Streaming);
    host.did.clear();
    o.withoutWifi();
    CHECK(o.step() == SetupStep::Ready && host.only("direct ") && host.use == SetupUse::Remote);
    o.withoutWifi();
    CHECK(host.did.empty());
  }
  // The power went off: on where it was. The name asks again which OSSM it is.
  for (int step = 0; step <= 9; step++) {
    Onboarding o(host);
    o.resume((SetupStep)step, SetupUse::Streaming, now);
    CHECK(o.active() == (step >= 1 && step <= 7));
    CHECK(o.step() == (step == 2 ? SetupStep::Find : step > 7 ? SetupStep::Off : (SetupStep)step));
    CHECK(o.chosen() == SetupUse::Streaming);
    CHECK(host.did.empty());
    if (!o.active()) continue;
    o.leave();  // at any moment, and that changes nothing
    CHECK(!o.active() && host.did.empty());
  }
  {
    // Another OSSM was chosen, without names
    Onboarding o(host);
    in = {};
    in.found = in.canName = true;
    o.start(now);
    run(o, 2000);
    in.found = in.canName = false;
    run(o, 5000);
    CHECK(o.step() == SetupStep::Name);
    in.found = true;
    run(o, 50);
    CHECK(o.step() == SetupStep::Use);
  }
}

void testStart() {
  testName();
  testOnboarding();
}
