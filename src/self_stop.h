#pragma once

#include <stdint.h>

// The OSSM stopped by itself: Torque gave up on resistance, the motor went off,
// or something else stopped it. Over ESP-NOW it only answers this remote's own
// ON and OFF, so without this the remote would go on showing STOP.
class SelfStop {
 public:
  static const uint32_t STILL_MS = 1000;  // it says so for this long
  // A pattern that plays with the motor off: also so while the motor is still
  // being switched on after START
  static const uint32_t OFF_MS = 3000;
  static const uint32_t GUARD_MS = 1000;

  // Often. `on`: this remote thinks the OSSM runs; `known`: the OSSM itself
  // tells its state now. True once, when it turns out to stand still.
  bool add(bool on, bool known, bool playing, bool motorOff, bool fault, uint32_t now) {
    bool still = on && known && (!playing || motorOff);
    if (!still) {
      since = now;
      return false;
    }
    if (now - since < (playing && !fault ? OFF_MS : STILL_MS)) return false;
    since = now;
    stoppedAt = now;
    stopped = true;
    return true;
  }

  // Just after that the key does nothing: whoever reached for STOP must not
  // start the machine
  bool guards(uint32_t now) {
    if (stopped && now - stoppedAt >= GUARD_MS) stopped = false;
    return stopped;
  }

 private:
  uint32_t since = 0, stoppedAt = 0;
  bool stopped = false;
};
