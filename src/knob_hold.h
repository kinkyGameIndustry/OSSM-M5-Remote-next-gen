#pragma once
#include <stdint.h>

// Keep ownership until OneButton has delivered its (possibly delayed) click.
class KnobHold {
  bool down = false, claimed = false;
  uint32_t since = 0;
public:
  void sample(bool pressed, uint32_t now) {
    if (pressed && !down) since = now;
    down = pressed;
    if (down && now - since >= 250) claimed = true;
  }
  void turn() { claimed = true; }
  bool visible() const { return down && claimed; }
  bool consumesClick() const { return claimed; }
  void finish(bool idle) { if (!down && idle) claimed = false; }
};
