#pragma once

// Turning a setting up while a limit holds it: the first try says which limit
// that is, the next one asks whether to raise it. A try is one push: turning
// without a pause, or one drag of a slider.
// No Arduino code here, so test/ checks it on a computer.

#include <math.h>
#include <stdint.h>

#define LIMIT_PUSH_GAP_MS 600     // a pause this long begins another try
#define LIMIT_PUSH_LONG_MS 2500   // going on this long is another try as well
#define LIMIT_TRIES_MS 10000      // tries further apart have nothing to do with each other
#define LIMIT_KEPT_MS 30000       // after Keep it only says so, and does not ask again

enum class LimitTry : uint8_t { None, Explain, Ask };

class LimitTries {
 public:
  // `what`: the setting and its limit together, any number
  LimitTry push(int what, uint32_t nowMs) {
    const bool same = what == what_ && count_ != 0;
    const bool going = same && nowMs - lastMs_ < LIMIT_PUSH_GAP_MS;
    if (going && nowMs - tryMs_ < LIMIT_PUSH_LONG_MS) {
      lastMs_ = nowMs;
      return LimitTry::None;
    }
    if (!same || nowMs - lastMs_ > LIMIT_TRIES_MS) count_ = 0;
    what_ = what;
    lastMs_ = tryMs_ = nowMs;
    if (++count_ < 2 || (kept_ && keptWhat_ == what && nowMs - keptMs_ < LIMIT_KEPT_MS)) return LimitTry::Explain;
    count_ = 0;
    return LimitTry::Ask;
  }

  void kept(int what, uint32_t nowMs) {
    kept_ = true;
    keptWhat_ = what;
    keptMs_ = nowMs;
  }

 private:
  int what_ = 0, count_ = 0, keptWhat_ = 0;
  uint32_t lastMs_ = 0, tryMs_ = 0, keptMs_ = 0;
  bool kept_ = false;
};

// One deliberate step up, in percent
inline int limitRaised(int percent) { return percent > 90 ? 100 : percent + 10; }

// With Torque on, Force limits the speed of every pattern: the percentage of
// the machine's speed that is left, as speedLimit() in the OSSM's viewer.js
inline int forceSpeedPercent(int force) {
  const int output = 120 + ((force - 1) * 380 + 49) / 99;
  return (int)floor(100 * sqrt(output / 1000.0) + 1e-5);
}
