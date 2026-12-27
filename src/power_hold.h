#pragma once

#include <stdint.h>

// The power button held for 6 seconds switches the remote off; let go earlier
// and nothing happens. Only the counting: main.cpp reads the button.
class PowerHold {
 public:
  static const uint32_t HOLD_MS = 6000;
  static const uint32_t SHOW_MS = 250;  // a short press shows nothing

  // What happened to the button since the last time; both when it was quick.
  // True once: switch off now.
  bool update(bool pressed, bool released, uint32_t now) {
    if (over_) return false;
    if (pressed && released) {
      // It was up: pressed and let go. It was down: let go and pressed again.
      since_ = now;
    } else if (pressed && !down_) {
      down_ = true;
      since_ = now;
    } else if (released) {
      down_ = false;
    }
    if (!down_ || now - since_ < HOLD_MS) return false;
    over_ = true;
    return true;
  }

  bool shown(uint32_t now) const { return down_ && !over_ && now - since_ >= SHOW_MS; }
  uint32_t left(uint32_t now) const { return now - since_ >= HOLD_MS ? 0 : HOLD_MS - (now - since_); }

 private:
  bool down_ = false, over_ = false;
  uint32_t since_ = 0;
};
