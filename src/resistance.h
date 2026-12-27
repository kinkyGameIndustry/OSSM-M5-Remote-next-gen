#pragma once

#include <math.h>
#include <stdint.h>

// How much the rod is held back while Torque is on, 0-100% of the position
// error at which the OSSM starts to check for resistance. The OSSM does not
// measure force: this is how far the rod is from where it should be.
//
// From 2.5 the OSSM sends this itself: given(), shown as in its live viewer.
// For older firmware add() works it out here. Like Trail in ossm-rs (core/src/tracking.rs): the drive answers a little
// later, so at speed the rod is always behind. Only what lies outside the
// positions commanded in the last 50 ms counts.
class ResistanceMeter {
 public:
  void reset() { *this = ResistanceMeter(); }

  // Of every `motion` message, 100 per second; `limitMm` is `tracking.error`
  int add(float commanded, float measured, float limitMm) {
    if (!isfinite(commanded) || !isfinite(measured) || limitMm <= 0) return percent();
    if (count == 0) for (float &one : trail) one = commanded;
    trail[count++ % TRAIL] = commanded;
    float lo = trail[0], hi = trail[0];
    for (float one : trail) {
      lo = fminf(lo, one);
      hi = fmaxf(hi, one);
    }
    float error = measured < lo ? lo - measured : measured > hi ? measured - hi : 0;
    // Up at once and down in about half a second, to be seen on a screen
    level = fmaxf(fminf(100, 100 * error / limitMm), level * 0.95f);
    return percent();
  }

  // The OSSM's own value. The highest of the last half second, so a short peak
  // can be read: noteResistance in ossm-rs' viewer.js
  int given(float value, uint32_t now) {
    if (!isfinite(value)) return percent();
    value = fmaxf(0, fminf(100, value));
    if (value >= level || now - givenAt > 500) {
      level = value;
      givenAt = now;
    }
    return percent();
  }

  int percent() const { return (int)(level + 0.5f); }

 private:
  static const int TRAIL = 6;
  float trail[TRAIL] = {};
  unsigned count = 0;
  float level = 0;
  uint32_t givenAt = 0;
};
