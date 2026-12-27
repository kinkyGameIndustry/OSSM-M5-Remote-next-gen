#pragma once

// Which apps may use the OSSM: letting one in, answering its questions, and
// taking the access away. The OSSM keeps the list and does the cryptography;
// this remote shows what it tells and answers. See Pairing Apps in
// docs/device-link.md (ossm-rs).
//
// No Arduino code here: main.cpp carries out AppHost, and test/ runs it
// against a small machine on a computer. UI loop only.

#include <stddef.h>
#include <stdint.h>

#include "device_link.h"
#include "espnow_link.h"

struct AppHost {
  virtual ~AppHost() = default;
  // A device link command; its counter, or 0 when it was not sent
  virtual uint32_t command(int32_t command, float value) = 0;
  // See EspNowRadio
  virtual bool prove(const uint8_t *data, size_t len, uint8_t out[DEVICE_PROOF_SIZE]) = 0;
};

// Letting an app in, as the user started it here
enum class AppStep : uint8_t {
  Idle,
  Opening,  // asked the OSSM
  Open,     // an app can ask now
  Asked,    // one did
  Done,     // it has access
  Ended,    // it has not, see AppEnd
};
enum class AppEnd : uint8_t {
  None,
  Refused,
  Expired,   // the question was not answered in time
  GaveUp,    // the app did
  NoApp,     // none asked
  Moving,    // only at standstill
  NoKey,     // this remote does not know the access key
  NoAnswer,  // of the OSSM
};

struct AppRequest {
  uint32_t number;  // 0: none waits
  AppAsk ask;
  char name[DEVICE_APP_NAME_SIZE];
  uint32_t code;
  int seconds;
  bool answering;  // the user chose, the OSSM did not confirm it yet
};

#define APPS_MAX 8
struct AppEntry {
  uint32_t number;
  char name[DEVICE_APP_NAME_SIZE];
  bool connected, mayControl;
  uint32_t minutes;
};

class AppAccess {
 public:
  explicit AppAccess(AppHost &host) : host_(host) {}

  void update(const EspNowDevice &device, uint32_t now);
  // One frame of espNowLinkTakeNote
  void receive(const uint8_t note[DEVICE_NOTE_SIZE], const EspNowDevice &device, uint32_t now);

  // Whether this OSSM can do it
  static bool supported(const EspNowDevice &device) {
    return device.link && device.known && (device.status.features & DEVICE_FEATURE_PAIRING);
  }

  // Lets one app ask, for 2 minutes
  void open(uint32_t now);
  // Back to Idle; refuses an app that waits
  void close(uint32_t now);
  AppStep step() const { return step_; }
  AppEnd end() const { return end_; }
  int windowSeconds() const { return window_; }
  const char *lastName() const { return name_; }

  const AppRequest &request() const { return request_; }
  // Request `number` as it was shown: nothing when another one waits by now
  void answer(uint32_t number, bool allow, uint32_t now);
  // Why allowing did not work; it can be tried again
  AppEnd refusal() const { return refusal_; }

  // Keeps the list up to date while it is shown
  void show(bool shown) { shown_ = shown; }
  bool listed() const { return listed_; }  // it was read
  int count() const { return count_; }
  const AppEntry &app(int place) const { return apps_[place]; }
  void forget(uint32_t number, uint32_t now);

 private:
  void ask(int32_t command, uint32_t value, uint32_t now);
  void answered(CommandResult result, uint32_t now);
  void finish(AppEnd end);
  void clear();
  bool verified(const uint8_t note[DEVICE_NOTE_SIZE], const uint8_t deviceId[6]);

  AppHost &host_;
  AppStep step_ = AppStep::Idle;
  AppEnd end_ = AppEnd::None;
  AppEnd refusal_ = AppEnd::None;
  AppRequest request_ = {};
  char name_[DEVICE_APP_NAME_SIZE] = "";
  int window_ = 0;
  uint32_t session_ = 0, seq_ = 0;
  uint32_t notedAt_ = 0;  // the last note about the window and the request

  // The command that waits for its answer
  int32_t command_ = 0;  // 0: none
  uint32_t value_ = 0;
  uint32_t counter_ = 0, generation_ = 0;
  uint32_t since_ = 0, sentAt_ = 0;

  bool shown_ = false, listed_ = false;
  AppEntry apps_[APPS_MAX] = {};
  int count_ = 0;
  int place_ = 0;  // the next one to ask
  uint32_t toldAt_ = 0;
};

// "481 205"
void appCodeText(uint32_t code, char out[8]);
// "Connected", "5 min ago"...
void appSeenText(const AppEntry &app, char *out, size_t size);
