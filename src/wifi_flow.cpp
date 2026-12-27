#include "wifi_flow.h"

#include <stdio.h>
#include <string.h>

// The OSSM may have to be switched on first
static const uint32_t FIND_MS = 60000;
static const uint32_t FIND_SHORT_MS = 20000;
static const uint32_t ASK_REPEAT_MS = 1000;
static const uint32_t ASK_MS = 12000;
// Restarting takes a few seconds
static const uint32_t OPEN_MS = 30000;
static const uint32_t RESTART_MS = 180000;
static const uint32_t SEARCH_MS = 25000;
static const uint32_t SEND_MS = 100000;  // its own limits end it before this
// The OSSM restarts once more when it is on the network
static const uint32_t CONFIRM_MS = 75000;
static const uint32_t VIEWER_MS = 25000;
static const uint32_t GO_BACK_MS = 25000;
// It may be restarting just then
static const uint32_t GO_BACK_DELAY_MS = 4000;
// When a hint is due
static const uint32_t PATIENCE_MS = 8000;

static bool has(const FlowInput &in, uint16_t flag) { return in.device.known && (in.device.status.flags & flag); }
// It knows the WiFi commands and fields
static bool modern(const FlowInput &in) {
  return in.device.link && in.device.known && (in.device.status.features & DEVICE_FEATURE_WIFI);
}

static void copy(char *to, size_t size, const char *from) { snprintf(to, size, "%s", from ? from : ""); }

static void wipe(char *text, size_t size) {
  for (volatile char *p = text; size > 0; size--) *p++ = 0;
}

void WifiFlow::go(FlowStep step, uint32_t now) {
  step_ = step;
  since_ = now;
  begun_ = false;
}

void WifiFlow::start(FlowKind kind, uint32_t now) {
  // A command for the one before must not come after this one's. The OSSM may
  // still wait in its setup then.
  hadNetwork_ = goBack_;
  goBack_ = false;
  kind_ = kind;
  error_ = FlowError::None;
  note_ = FlowNote::None;
  looking_ = false;
  counter_ = 0;
  boot_ = 0;
  tries_ = 0;
  opened_ = saved_ = committed_ = sawBluetooth_ = false;
  sending_ = FlowSend::Searching;
  go(FlowStep::Find, now);
}

void WifiFlow::setup(const char *ssid, const char *password, bool tested, uint32_t now) {
  if (active()) cancel(now);
  copy(ssid_, sizeof(ssid_), ssid);
  copy(password_, sizeof(password_), password);
  startSetup(tested, now);
}

void WifiFlow::startSetup(bool tested, uint32_t now) {
  start(FlowKind::Setup, now);
  if (!tested) go(FlowStep::Test, now);
}

void WifiFlow::direct(uint32_t now) {
  if (active()) cancel(now);
  start(FlowKind::Direct, now);
}

void WifiFlow::home(const char *ssid, const char *password, uint32_t now) {
  if (active()) cancel(now);
  start(FlowKind::Home, now);
  copy(ssid_, sizeof(ssid_), ssid);
  copy(password_, sizeof(password_), password);
}

void WifiFlow::forget(uint32_t now) {
  if (active()) cancel(now);
  start(FlowKind::Forget, now);
}

void WifiFlow::reconnect(uint32_t now) {
  if (active()) cancel(now);
  start(FlowKind::Reconnect, now);
}

void WifiFlow::pair(const uint8_t mac[6], uint32_t now) {
  if (active()) cancel(now);
  memcpy(target_, mac, sizeof(target_));
  start(FlowKind::Pair, now);
}

void WifiFlow::newKey(const char *ssid, const char *password, uint32_t now) {
  if (active()) cancel(now);
  start(FlowKind::NewKey, now);
  copy(ssid_, sizeof(ssid_), ssid);
  copy(password_, sizeof(password_), password);
}

bool WifiFlow::retry(uint32_t now) {
  if (step_ != FlowStep::Failed) return false;
  switch (kind_) {
    case FlowKind::Setup:
      if (error_ == FlowError::WrongPassword || error_ == FlowError::NetworkNotFound || error_ == FlowError::NetworkFailed) return false;
      startSetup(false, now);
      return true;
    case FlowKind::Direct: direct(now); return true;
    case FlowKind::None: return false;
    default: start(kind_, now); return true;
  }
}

int32_t WifiFlow::command() const {
  switch (kind_) {
    case FlowKind::Direct: return DEVICE_CMD_USE_DIRECT;
    case FlowKind::Home: return DEVICE_CMD_USE_HOME;
    case FlowKind::Forget: return DEVICE_CMD_FORGET_WIFI;
    case FlowKind::NewKey: return DEVICE_CMD_NEW_KEY;
    default: return DEVICE_CMD_WIFI_SETUP;
  }
}

// The OSSM may have the network, or get it still
bool WifiFlow::maySentIt() const {
  return saved_ && (sending_ == FlowSend::Connecting || sending_ == FlowSend::Joining || sending_ == FlowSend::Online || sending_ == FlowSend::Lost);
}

// Undoes what was done so far
void WifiFlow::fail(FlowError error, uint32_t now) {
  if (step_ == FlowStep::Test && begun_) host_.testEnd();
  if (kind_ == FlowKind::Pair && looking_) {
    host_.pair(hasPrevious_ ? previous_ : nullptr);
    host_.search();
  }
  if (step_ == FlowStep::Send) host_.sendCancel();
  if (step_ == FlowStep::Open || step_ == FlowStep::Send) host_.release();
  if (step_ == FlowStep::Confirm && (kind_ == FlowKind::Direct || kind_ == FlowKind::Forget)) host_.release();
  // Or it was asked, and its answer did not come yet
  const bool opened = opened_ || (settingUp() && step_ == FlowStep::Ask && counter_ != 0);
  // Once the OSSM may have the network, only its own status tells: then that
  // decides later, see home_wifi.cpp
  const bool unsure = maySentIt() && error != FlowError::OssmWifi && error != FlowError::Interrupted;
  if (saved_ && !committed_ && !unsure) host_.dropNext();
  // Not when it may be on the new network by now
  if (((opened && hadNetwork_) || (unsure && step_ == FlowStep::Send)) && !committed_ && error != FlowError::Unconfirmed) {
    goBack_ = true;
    goBackSince_ = now;
    goBackAt_ = now + GO_BACK_DELAY_MS;
  }
  error_ = error;
  go(FlowStep::Failed, now);
}

void WifiFlow::done(uint32_t now) {
  wipe(password_, sizeof(password_));
  go(FlowStep::Done, now);
}

void WifiFlow::cancel(uint32_t now) {
  // From Confirm on the OSSM has it already
  if (active()) fail(step_ == FlowStep::Confirm && maySentIt() ? FlowError::Unconfirmed : FlowError::None, now);
  wipe(password_, sizeof(password_));
  step_ = FlowStep::Idle;
  kind_ = FlowKind::None;
}

// The OSSM waits in its setup, away from a network that works
void WifiFlow::goBack(const FlowInput &in, uint32_t now) {
  if (!goBack_) return;
  if (!in.device.known || (int32_t)(now - goBackAt_) < 0) return;
  // Wanting the new network it still tries that: this ends it
  const bool trying = saved_ && in.device.status.network == deviceLinkNetworkTag(ssid_) && !has(in, DEVICE_FLAG_HOME_WIFI);
  if (now - goBackSince_ > GO_BACK_MS || (has(in, DEVICE_FLAG_WANTS_WIFI) && !trying)) {
    goBack_ = false;  // it also goes by itself, after 3 minutes
    return;
  }
  goBackAt_ = now + ASK_REPEAT_MS;
  host_.command(DEVICE_CMD_USE_HOME);
}

void WifiFlow::ask(const FlowInput &in, uint32_t now) {
  counter_ = askedAt_ = 0;
  boot_ = in.device.status.boot;
  tries_ = 0;
  if (settingUp() && has(in, DEVICE_FLAG_WANTS_WIFI)) hadNetwork_ = true;
  go(FlowStep::Ask, now);
}

// The OSSM answers: what now?
void WifiFlow::found(const FlowInput &in, uint32_t now) {
  if (in.running && kind_ != FlowKind::Reconnect) {
    fail(FlowError::Moving, now);
    return;
  }
  // Without this it would not be known what it can do
  if (in.device.link && !in.device.known) return;
  const bool knows = modern(in);
  switch (kind_) {
    case FlowKind::Reconnect: done(now); return;
    case FlowKind::Pair:
      if (!in.identity || memcmp(in.mac, target_, sizeof(target_)) != 0) return;
      host_.paired(!hasPrevious_ || memcmp(previous_, target_, sizeof(target_)) != 0);
      done(now);
      return;
    case FlowKind::Setup:
      if (knows) ask(in, now);
      // On a network its Bluetooth is off
      else if (has(in, DEVICE_FLAG_HOME_WIFI)) fail(FlowError::OldFirmware, now);
      else startSend(in, now);
      return;
    case FlowKind::NewKey:
      if (knows && (in.device.status.features & DEVICE_FEATURE_PAIRING)) ask(in, now);
      else fail(FlowError::OldFirmware, now);
      return;
    case FlowKind::Direct:
      if (!knows) {
        host_.sendDirect();
        done(now);
      } else if (!has(in, DEVICE_FLAG_WANTS_WIFI | DEVICE_FLAG_HOME_WIFI)) {
        done(now);
      } else {
        ask(in, now);
      }
      return;
    case FlowKind::Forget:
      if (knows && in.device.status.network != 0) {
        ask(in, now);
        return;
      }
      if (!knows) note_ = FlowNote::OssmRemembers;
      host_.forget();
      done(now);
      return;
    case FlowKind::Home: {
      const uint16_t tag = deviceLinkNetworkTag(ssid_);
      if (knows && in.device.status.network == tag) {
        host_.enable(true);
        if (has(in, DEVICE_FLAG_WANTS_WIFI)) go(FlowStep::Confirm, now);
        else ask(in, now);
        return;
      }
      if (!knows && has(in, DEVICE_FLAG_HOME_WIFI)) {
        host_.enable(true);
        go(FlowStep::Confirm, now);
        return;
      }
      // It has another network, or none: give it this one
      startSetup(false, now);
      return;
    }
    default: return;
  }
}

void WifiFlow::answered(CommandResult result, uint32_t now) {
  switch (result) {
    case CommandResult::Ok:
      if (settingUp()) {
        if (kind_ == FlowKind::NewKey) host_.newKey();
        opened_ = true;
        go(FlowStep::Open, now);
        // Where it comes up again
        host_.pin(1);
      } else {
        go(FlowStep::Confirm, now);
        // It goes there now: do not wait until it is missed
        if (kind_ != FlowKind::Home) host_.pin(1);
      }
      return;
    case CommandResult::NotPaired:
      if (kind_ == FlowKind::Setup) {
        // Being there to switch it off and on proves as much as the key
        go(FlowStep::Restart, now);
      } else if (kind_ == FlowKind::NewKey) {
        fail(FlowError::NoKey, now);
      } else if (kind_ == FlowKind::Direct) {
        note_ = FlowNote::OssmOnWifi;
        done(now);
      } else {
        note_ = FlowNote::OssmRemembers;
        host_.forget();
        done(now);
      }
      return;
    case CommandResult::Unsupported: fail(FlowError::OldFirmware, now); return;
    default: fail(FlowError::Moving, now); return;
  }
}

void WifiFlow::startSend(const FlowInput &in, uint32_t now) {
  if (!in.identity) return;
  // Before the OSSM gets it: after a power cut the remote still knows it
  host_.saveNext(ssid_, password_, in.mac);
  saved_ = true;
  sending_ = FlowSend::Searching;
  host_.pin(in.device.known && in.device.status.channel ? in.device.status.channel : 1);
  host_.send(in.mac, ssid_, password_, SEARCH_MS);
  go(FlowStep::Send, now);
}

bool WifiFlow::onNetwork(const FlowInput &in) const {
  if (!in.identity || !in.connected) return false;
  if (!in.device.link) return in.joined;  // on its channel, on the network
  if (!in.device.known || memcmp(in.device.status.deviceId, in.mac, 6) != 0 || !has(in, DEVICE_FLAG_HOME_WIFI)) return false;
  return !modern(in) || in.device.status.network == deviceLinkNetworkTag(ssid_);
}

void WifiFlow::confirm(const FlowInput &in, uint32_t now) {
  const uint32_t waited = now - since_;
  switch (kind_) {
    case FlowKind::Direct:
      if (modern(in) && !has(in, DEVICE_FLAG_WANTS_WIFI | DEVICE_FLAG_HOME_WIFI)) {
        host_.release();
        done(now);
      } else if (waited > FIND_SHORT_MS) {
        fail(FlowError::NoAnswer, now);
      }
      return;
    case FlowKind::Forget:
      if (modern(in) && in.device.status.network == 0) {
        host_.release();
        host_.forget();
        done(now);
      } else if (waited > FIND_SHORT_MS) {
        fail(FlowError::NoAnswer, now);
      }
      return;
    default: break;
  }
  // Bluetooth still on: it restarts once more. Not when the motor holds it up.
  if (onNetwork(in)) {
    if (settingUp() && !committed_) {
      committed_ = true;
      host_.commitNext();
    }
    if (!(modern(in) && has(in, DEVICE_FLAG_BLUETOOTH)) || waited > CONFIRM_MS / 2) {
      go(FlowStep::Viewer, now);
      return;
    }
  } else if (settingUp() && !committed_ && modern(in) && has(in, DEVICE_FLAG_WANTS_WIFI) &&
             in.device.status.network != deviceLinkNetworkTag(ssid_)) {
    fail(FlowError::Interrupted, now);
    return;
  } else if (settingUp() && !committed_ && modern(in) && !has(in, DEVICE_FLAG_WANTS_WIFI) && waited > PATIENCE_MS) {
    // The connection broke before it could tell that the network does not work
    fail(FlowError::OssmWifi, now);
    return;
  }
  if (waited <= CONFIRM_MS) return;
  if (committed_) go(FlowStep::Viewer, now);
  else if (kind_ == FlowKind::Home) fail(in.connected ? FlowError::OssmWifi : FlowError::NoAnswer, now);
  else fail(FlowError::Unconfirmed, now);
}

void WifiFlow::update(const FlowInput &in, uint32_t now) {
  goBack(in, now);
  if (!active()) return;
  const uint32_t waited = now - since_;

  if (in.running && kind_ != FlowKind::Reconnect && step_ != FlowStep::Viewer) {
    fail(FlowError::Moving, now);
    return;
  }

  switch (step_) {
    case FlowStep::Test:
      if (!begun_) {
        begun_ = true;
        host_.test(ssid_, password_);
        return;
      }
      switch (host_.tested()) {
        case FlowTest::Running: return;
        case FlowTest::Works:
          host_.testEnd();
          looking_ = false;
          go(FlowStep::Find, now);
          return;
        case FlowTest::WrongPassword: fail(FlowError::WrongPassword, now); return;
        case FlowTest::NotFound: fail(FlowError::NetworkNotFound, now); return;
        case FlowTest::Failed: fail(FlowError::NetworkFailed, now); return;
      }
      return;

    case FlowStep::Find: {
      if (!looking_) {
        looking_ = true;
        // Also when the OSSM does not hear it: the remote finds it on any channel
        if (kind_ == FlowKind::Direct) host_.enable(false);
        // Not away from a machine that runs and is heard
        if (kind_ == FlowKind::Pair) {
          hasPrevious_ = in.identity;
          if (in.identity) memcpy(previous_, in.mac, sizeof(previous_));
          host_.pair(target_);
          host_.search();
          messages_ = in.messages;
          return;
        }
        if (kind_ == FlowKind::Reconnect && !(in.running && in.connected)) host_.search();
        messages_ = in.messages;
      }
      // Really now, not from before it started
      if (in.connected && in.messages != messages_) {
        found(in, now);
        return;
      }
      if (kind_ == FlowKind::Forget && waited > PATIENCE_MS) {
        note_ = FlowNote::OssmRemembers;
        host_.forget();
        done(now);
      } else if (waited > (settingUp() || kind_ == FlowKind::Home ? FIND_MS : FIND_SHORT_MS)) {
        fail(FlowError::NoAnswer, now);
      }
      return;
    }

    case FlowStep::Ask: {
      const DeviceStatus &status = in.device.status;
      if (in.device.known) {
        // It restarts at once: the answer may be lost
        if (settingUp() && counter_ != 0 && status.boot != boot_ && has(in, DEVICE_FLAG_BLUETOOTH) &&
            !has(in, DEVICE_FLAG_WANTS_WIFI)) {
          answered(CommandResult::Ok, now);
          return;
        }
        if (counter_ != 0 && in.device.generation == generation_ && status.ack == counter_) {
          answered(status.result, now);
          return;
        }
        if (askedAt_ == 0 || (counter_ != 0 && in.device.generation != generation_) || now - askedAt_ >= (counter_ ? ASK_REPEAT_MS : 100)) {
          generation_ = in.device.generation;
          counter_ = host_.command(command());
          askedAt_ = now;
          return;
        }
      }
      if (waited > (settingUp() ? OPEN_MS : ASK_MS)) fail(FlowError::NoAnswer, now);
      return;
    }

    case FlowStep::Open:
      if (modern(in) && has(in, DEVICE_FLAG_BLUETOOTH) && !has(in, DEVICE_FLAG_WANTS_WIFI)) startSend(in, now);
      else if (waited > OPEN_MS) fail(FlowError::NoAnswer, now);
      return;

    case FlowStep::Restart:
      if (modern(in) && in.device.status.boot != boot_) ask(in, now);
      else if (waited > RESTART_MS) fail(FlowError::NoAnswer, now);
      return;

    case FlowStep::Send:
      sending_ = host_.sent();
      switch (sending_) {
        case FlowSend::Searching:
        case FlowSend::Connecting:
        case FlowSend::Joining:
          if (waited > SEND_MS) fail(FlowError::Bluetooth, now);
          return;
        case FlowSend::Online:
        case FlowSend::Lost:
          host_.release();
          host_.useNext();
          go(FlowStep::Confirm, now);
          return;
        case FlowSend::Unavailable: fail(FlowError::OssmWifi, now); return;
        case FlowSend::OtherKey: fail(FlowError::OtherKey, now); return;
        case FlowSend::Refused: fail(modern(in) || !in.device.known ? FlowError::Moving : FlowError::OldFirmware, now); return;
        case FlowSend::NotFound:
        case FlowSend::NoConnection:
          // Bluetooth is not always there the first time
          if (tries_++ < 1) {
            host_.send(in.mac, ssid_, password_, SEARCH_MS);
            since_ = now;
            return;
          }
          fail(sending_ == FlowSend::NotFound && !modern(in) ? FlowError::OldFirmware : FlowError::Bluetooth, now);
          return;
      }
      return;

    case FlowStep::Confirm: confirm(in, now); return;

    case FlowStep::Viewer:
      if (in.viewer) {
        done(now);
      } else if (waited > VIEWER_MS || (in.noAccessPoint && waited > PATIENCE_MS)) {
        note_ = in.joined ? FlowNote::NoViewer : FlowNote::NoAccessPoint;
        done(now);
      }
      return;

    default: return;
  }
}

// ---- What the user reads ----

const char *wifiFlowErrorTitle(FlowError error) {
  switch (error) {
    case FlowError::WrongPassword: return "Wrong password";
    case FlowError::NetworkNotFound: return "Network not found";
    case FlowError::NetworkFailed: return "No WiFi connection";
    case FlowError::NoAnswer: return "No answer";
    case FlowError::Moving: return "Machine not ready";
    case FlowError::OldFirmware: return "OSSM needs an update";
    case FlowError::Bluetooth: return "Bluetooth failed";
    case FlowError::OtherKey: return "The OSSM has a new key";
    case FlowError::OssmWifi: return "OSSM not on WiFi";
    case FlowError::Interrupted: return "The OSSM restarted";
    case FlowError::Unconfirmed: return "Not confirmed yet";
    case FlowError::NoKey: return "The key is needed first";
    default: return "Cancelled";
  }
}

void WifiFlow::text(const char *name, const FlowInput &in, uint32_t now, char *title, size_t titleSize, char *body, size_t bodySize) const {
  const uint32_t waited = now - since_;
  char target[DEVICE_NAME_SIZE];
  if (kind_ == FlowKind::Pair) {
    // After a failure `name` is the one before
    deviceLinkName(target_, target);
    name = target;
  }
  const char *ossm = name && name[0] ? name : "the OSSM";
  title[0] = body[0] = '\0';
  switch (step_) {
    case FlowStep::Idle: return;
    case FlowStep::Test:
      copy(title, titleSize, "1/3  Checking the WiFi");
      snprintf(body, bodySize, "This remote tries %s.", ssid_);
      return;
    case FlowStep::Find:
      snprintf(title, titleSize, settingUp() ? kind_ == FlowKind::NewKey ? "1/3  Finding the OSSM" : "2/3  Finding the OSSM" : "Finding the OSSM");
      if (waited > PATIENCE_MS) snprintf(body, bodySize, "No answer yet. Is %s switched on and near?", ossm);
      else snprintf(body, bodySize, "Looking for %s on every channel.", ossm);
      return;
    case FlowStep::Ask:
    case FlowStep::Open:
      if (settingUp()) {
        copy(title, titleSize, kind_ == FlowKind::NewKey ? "1/3  Making a new key" : "2/3  Preparing the OSSM");
        snprintf(body, bodySize, "%s gets ready and may restart. Leave it switched on.", ossm);
      } else {
        copy(title, titleSize, "Asking the OSSM");
        snprintf(body, bodySize, "Waiting for the answer of %s.", ossm);
      }
      return;
    case FlowStep::Restart:
      copy(title, titleSize, "Switch the OSSM off and on");
      copy(body, bodySize, "Needed once: this shows that the machine is yours. Do not start it. This goes on by itself.");
      return;
    case FlowStep::Send:
      copy(title, titleSize, "2/3  Sending the WiFi");
      if (sending_ == FlowSend::Joining) snprintf(body, bodySize, "%s tries %s. This takes up to 40 seconds.", ossm, ssid_);
      else copy(body, bodySize, "Encrypted, over Bluetooth. Keep the remote near the OSSM.");
      return;
    case FlowStep::Confirm:
    case FlowStep::Viewer:
      if (kind_ == FlowKind::Direct || kind_ == FlowKind::Forget) {
        copy(title, titleSize, "Changing over");
        snprintf(body, bodySize, "Waiting until %s confirms it.", ossm);
      } else {
        copy(title, titleSize, settingUp() ? "3/3  Connecting" : "Connecting");
        if (step_ == FlowStep::Viewer) copy(body, bodySize, "Both are on the WiFi. Opening the live connection.");
        else snprintf(body, bodySize, "%s and this remote meet on %s.", ossm, ssid_);
      }
      return;
    case FlowStep::Done:
      if (kind_ == FlowKind::Forget) {
        copy(title, titleSize, "WiFi erased");
        copy(body, bodySize, note_ == FlowNote::OssmRemembers
                                 ? "This remote forgot the network. The OSSM still has it: switch it off and on, then erase it once more within 2 minutes."
                                 : "The remote and the OSSM forgot the network. They work directly.");
        return;
      }
      if (kind_ == FlowKind::NewKey) {
        copy(title, titleSize, "New access key");
        copy(body, bodySize, "Old links and typed-in keys no longer work. Connected apps still do. Other remotes set up the WiFi again.");
        return;
      }
      snprintf(title, titleSize, "Connected to %s", ossm);
      if (note_ == FlowNote::OssmOnWifi) copy(body, bodySize, "Directly. The OSSM itself stays on the WiFi. To change that too: switch it off and on and do this again within 2 minutes.");
      // It came on the WiFi after all: the page may still be open
      else if (note_ == FlowNote::NoViewer && !in.viewer) copy(body, bodySize, "Control works. The live view does not answer: a guest network or client isolation can block it.");
      else if (note_ == FlowNote::NoAccessPoint && !in.joined) copy(body, bodySize, "Control works. Streaming, Torque and the live view need this remote closer to the access point the OSSM uses.");
      else if (kind_ == FlowKind::Direct || (kind_ == FlowKind::Reconnect && !in.joined)) copy(body, bodySize, "Directly, without WiFi.");
      else if (kind_ == FlowKind::Pair) copy(body, bodySize, "This remote stays with this OSSM, also after switching off and on.");
      else if (kind_ == FlowKind::Reconnect) copy(body, bodySize, "On the home WiFi.");
      else snprintf(body, bodySize, "Both use %s, also after switching off and on.", ssid_);
      return;
    case FlowStep::Failed:
      copy(title, titleSize, wifiFlowErrorTitle(error_));
      switch (error_) {
        case FlowError::WrongPassword: snprintf(body, bodySize, "%s refused the password. Nothing was changed.", ssid_); return;
        case FlowError::NetworkNotFound: snprintf(body, bodySize, "%s is not in range, or only at 5 GHz. Use a 2.4 GHz network. Nothing was changed.", ssid_); return;
        case FlowError::NetworkFailed: snprintf(body, bodySize, "%s gave no connection. Nothing was changed.", ssid_); return;
        case FlowError::NoAnswer:
          snprintf(body, bodySize, "%s does not answer. Check that it is switched on and near this remote.%s", ossm,
                   kind_ == FlowKind::Pair ? " Your pairing did not change." : kind_ == FlowKind::Reconnect ? " Another OSSM now? Use More, Choose OSSM." : "");
          return;
        case FlowError::NoKey: copy(body, bodySize, "This remote does not know the OSSM's key. Choose Change WiFi, then try this again."); return;
        case FlowError::Moving: copy(body, bodySize, "This only works while the machine stands still. Stop it and try again.");
          if (kind_ == FlowKind::NewKey) copy(body, bodySize, "This only works while the machine stands still, and not when its key is built into the firmware.");
          return;
        case FlowError::OldFirmware:
          if (kind_ == FlowKind::NewKey) {
            copy(body, bodySize, "Its firmware can not do this yet. Update the OSSM first.");
            return;
          }
          copy(body, bodySize, "Its firmware only takes another WiFi while it is not on one. Update the OSSM, or switch your router off for a minute."); return;
        case FlowError::Bluetooth: copy(body, bodySize, "The settings did not reach the OSSM. Hold the remote closer and try again."); return;
        case FlowError::OtherKey: copy(body, bodySize, "It was erased or replaced. Use Choose OSSM first: Connections, More."); return;
        case FlowError::OssmWifi: snprintf(body, bodySize, "%s could not join %s. Is the WiFi good enough where it stands?", ossm, ssid_); return;
        case FlowError::Interrupted: copy(body, bodySize, "It started again before it was done and uses its old network. Try again."); return;
        case FlowError::Unconfirmed: snprintf(body, bodySize, "%s got the network, but is not heard on it yet. The remote keeps looking.", ossm); return;
        default: return;
      }
  }
}
