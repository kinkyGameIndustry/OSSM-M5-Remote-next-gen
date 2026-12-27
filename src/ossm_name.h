#pragma once

// Giving the OSSM a name of its user's own, or taking it away again. The OSSM
// keeps the name; this sends it and waits until its status shows it. Again when
// that does not come, as a frame can get lost.
// No Arduino code here, so test/ checks it on a computer.

#include <stdint.h>

#include "espnow_link.h"

enum class NameStep : uint8_t { Idle, Busy, Done, Failed };
enum class NameError : uint8_t {
  None,
  NoAnswer,
  Locked,   // it is on the home WiFi, and this remote does not know its key
  Refused,
};

#define OSSM_NAME_RETRY_MS 1000
#define OSSM_NAME_TRIES 4

class OssmName {
 public:
  using Send = uint32_t (*)(const char *name, uint32_t generation, uint32_t nowMs);
  explicit OssmName(Send send) : send_(send) {}

  static bool supported(const EspNowDevice &device) {
    return device.link && device.known && (device.status.features & DEVICE_FEATURE_NAME);
  }
  // "" is the usual name again. Spaces around it do not count.
  void start(const char *name, uint32_t now);
  void update(const EspNowDevice &device, uint32_t now);
  void close() { step_ = NameStep::Idle; }

  NameStep step() const { return step_; }
  NameError error() const { return error_; }
  const char *wanted() const { return name_; }

 private:
  void fail(NameError error);

  Send send_;
  NameStep step_ = NameStep::Idle;
  NameError error_ = NameError::None;
  char name_[DEVICE_OWN_NAME_SIZE] = "";
  int tries_ = 0;
  uint32_t counter_ = 0, generation_ = 0, sentAt_ = 0;
};

// One line for the user; "" without an error
const char *ossmNameErrorText(NameError error);
