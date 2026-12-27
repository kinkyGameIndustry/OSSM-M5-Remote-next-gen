#pragma once

// Changing how the remote and the OSSM are connected, as one action for the
// user: a new network on both, working directly, back to the home WiFi,
// erasing the network, connecting again, pairing with another OSSM, or giving
// it a new access key. This decides the order, waits for
// what each side really reports, and goes back when something does not work.
//
// No Arduino code here: main.cpp carries out WifiFlowHost, and test/ runs the
// whole thing against a small machine on a computer. The OSSM's side is in
// docs/device-link.md (ossm-rs), Setting Up The WiFi.

#include <stddef.h>
#include <stdint.h>

#include "espnow_link.h"

enum class FlowKind : uint8_t { None, Setup, Direct, Home, Forget, Reconnect, Pair, NewKey };

enum class FlowStep : uint8_t {
  Idle,
  Test,     // the remote tries the network itself
  Find,     // looking for the OSSM
  Ask,      // sent the command, waiting for the answer
  Open,     // the OSSM restarts into its setup
  Restart,  // the user has to switch the OSSM off and on
  Send,     // over Bluetooth
  Confirm,  // both on the new way, as the OSSM itself reports
  Viewer,   // everything works; the live view may take a moment
  Done,
  Failed,
};

enum class FlowError : uint8_t {
  None,
  WrongPassword,
  NetworkNotFound,
  NetworkFailed,
  NoAnswer,      // the OSSM does not answer
  Moving,        // it moves, or refused for another reason
  OldFirmware,   // it can only change its WiFi while it is not on one
  Bluetooth,
  OtherKey,
  OssmWifi,      // the OSSM can not join the network
  Interrupted,   // the OSSM started again before it was done
  Unconfirmed,   // the OSSM got the network, but is not heard on it
  NoKey,         // this remote does not know the OSSM's key, so it may not
};

// What is less than hoped for, but works
enum class FlowNote : uint8_t {
  None,
  NoViewer,       // on the WiFi, but not reachable over it
  NoAccessPoint,  // this remote has no access point on the OSSM's channel
  OssmOnWifi,     // direct: the OSSM itself stays on the WiFi
  OssmRemembers,  // erased here, not on the OSSM
};

const char *wifiFlowErrorTitle(FlowError error);

enum class FlowTest : uint8_t { Running, Works, WrongPassword, NotFound, Failed };
enum class FlowSend : uint8_t { Searching, Connecting, Joining, Online, Unavailable, Refused, NotFound, NoConnection, OtherKey, Lost };

struct WifiFlowHost {
  virtual ~WifiFlowHost() = default;
  virtual void test(const char *ssid, const char *password) = 0;
  virtual FlowTest tested() = 0;
  virtual void testEnd() = 0;
  // Look for the OSSM on every channel
  virtual void search() = 0;
  // Stay on the channel without WiFi; and no longer
  virtual void pin(uint8_t channel) = 0;
  virtual void release() = 0;
  // A device link command; its counter, or 0 when it was not sent
  virtual uint32_t command(int32_t command) = 0;
  virtual void send(const uint8_t mac[6], const char *ssid, const char *password, uint32_t searchMs) = 0;
  virtual FlowSend sent() = 0;
  virtual void sendCancel() = 0;
  // The network beside the stored one, see home_wifi.h
  virtual void saveNext(const char *ssid, const char *password, const uint8_t mac[6]) = 0;
  virtual void useNext() = 0;
  virtual void commitNext() = 0;
  virtual void dropNext() = 0;
  virtual void enable(bool homeWifi) = 0;
  virtual void forget() = 0;
  // For OSSMs that only know Bluetooth: work without WiFi
  virtual void sendDirect() = 0;
  // Goes on with this OSSM, or with the first that answers (null)
  virtual void pair(const uint8_t *mac) = 0;
  // It answers: `other` than before. Its key is to be read again.
  virtual void paired(bool other) = 0;
  // The OSSM has another key from now on: take it over with the next sending
  virtual void newKey() = 0;
};

struct FlowInput {
  bool connected = false;    // the OSSM is heard
  uint32_t messages = 0;     // from it, counts up
  EspNowDevice device = {};
  bool identity = false;     // `mac` is the OSSM's
  uint8_t mac[6] = {};
  bool running = false;      // something moves it
  bool joined = false;       // this remote is on the home WiFi
  bool noAccessPoint = false;
  bool viewer = false;       // authenticated data came over the WiFi
};

class WifiFlow {
 public:
  explicit WifiFlow(WifiFlowHost &host) : host_(host) {}

  // `tested`: the remote was on it just now
  void setup(const char *ssid, const char *password, bool tested, uint32_t now);
  void direct(uint32_t now);
  // Back to the stored network. `ssid` and `password`: that one, for an OSSM
  // that does not have it.
  void home(const char *ssid, const char *password, uint32_t now);
  void forget(uint32_t now);
  void reconnect(uint32_t now);
  // With the OSSM with this address. When it does not answer, the one before stays.
  void pair(const uint8_t mac[6], uint32_t now);
  // A new access key for the OSSM: it goes through its setup and back to the
  // stored network, given here.
  void newKey(const char *ssid, const char *password, uint32_t now);
  // The same once more, after Failed. False when it needs another name or
  // password first.
  bool retry(uint32_t now);

  void update(const FlowInput &in, uint32_t now);
  // Back to how it was. After Done or Failed: only closes it.
  void cancel(uint32_t now);

  bool active() const { return step_ != FlowStep::Idle && !finished(); }
  bool finished() const { return step_ == FlowStep::Done || step_ == FlowStep::Failed; }
  bool shown() const { return step_ != FlowStep::Idle; }
  FlowKind kind() const { return kind_; }
  FlowStep step() const { return step_; }
  FlowError error() const { return error_; }
  FlowNote note() const { return note_; }
  const char *ssid() const { return ssid_; }

  // What to show; `name`: of the OSSM
  void text(const char *name, const FlowInput &in, uint32_t now, char *title, size_t titleSize, char *body, size_t bodySize) const;

 private:
  void start(FlowKind kind, uint32_t now);
  void startSetup(bool tested, uint32_t now);
  void go(FlowStep step, uint32_t now);
  void fail(FlowError error, uint32_t now);
  void done(uint32_t now);
  void ask(const FlowInput &in, uint32_t now);
  bool maySentIt() const;
  void goBack(const FlowInput &in, uint32_t now);
  void found(const FlowInput &in, uint32_t now);
  void answered(CommandResult result, uint32_t now);
  void startSend(const FlowInput &in, uint32_t now);
  void confirm(const FlowInput &in, uint32_t now);
  bool onNetwork(const FlowInput &in) const;
  int32_t command() const;
  // It takes the OSSM through its Bluetooth setup
  bool settingUp() const { return kind_ == FlowKind::Setup || kind_ == FlowKind::NewKey; }

  WifiFlowHost &host_;
  FlowKind kind_ = FlowKind::None;
  FlowStep step_ = FlowStep::Idle;
  FlowError error_ = FlowError::None;
  FlowNote note_ = FlowNote::None;
  char ssid_[33] = "";
  char password_[65] = "";
  uint32_t since_ = 0;
  uint8_t target_[6] = {};  // Pair
  uint8_t previous_[6] = {};
  bool hasPrevious_ = false;
  uint32_t messages_ = 0;   // when it started looking
  bool looking_ = false;
  // Ask
  uint32_t counter_ = 0;
  uint32_t generation_ = 0;
  uint32_t askedAt_ = 0;
  uint32_t boot_ = 0;       // when it was asked, 0 before
  bool sawBluetooth_ = false;
  int tries_ = 0;
  // Setup
  bool opened_ = false;     // the OSSM left its network for this
  bool hadNetwork_ = false; // it was on one, or wanted to be
  bool saved_ = false;      // see saveNext
  bool begun_ = false;      // the first update of this step was there
  bool committed_ = false;
  FlowSend sending_ = FlowSend::Searching;
  // The OSSM still has to be sent home, see goBack
  bool goBack_ = false;
  uint32_t goBackSince_ = 0;
  uint32_t goBackAt_ = 0;
};
