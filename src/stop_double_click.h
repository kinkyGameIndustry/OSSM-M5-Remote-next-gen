#pragma once
#include <stdint.h>

// Only two short physical STOP presses in the same live session qualify.
class StopDoubleClick {
  enum Phase { Idle, First, Gap, Second, Waiting } phase = Idle;
  uint32_t at = 0, session = 0;
public:
  void cancel() { phase = Idle; }
  void down(uint32_t now, uint32_t generation, bool active) {
    if (phase == Gap && session == generation && now - at <= 400) {
      phase = Second;
    } else {
      phase = active && phase != Waiting ? First : Idle;
      session = generation;
    }
    at = now;
  }
  void up(uint32_t now) {
    if (now - at > 350) return cancel();
    phase = phase == First ? Gap : phase == Second ? Waiting : Idle;
    at = now;
  }
  bool offer(uint32_t now) const {
    return (phase == First && now - at <= 350) || (phase == Gap && now - at <= 400);
  }
  bool tracking() const { return phase != Idle; }
  bool pending() const { return phase == Waiting; }
  bool ready(uint32_t now, uint32_t generation, bool allowed, bool confirmed) {
    if ((phase == Gap && now - at > 400) || !allowed || generation != session || (pending() && now - at >= 1500)) cancel();
    if (!pending() || !confirmed) return false;
    cancel();
    return true;
  }
};
