#pragma once

#include <Arduino.h>

// The moment something happened, where 0 means that it did not. Never later
// than now: `millis() | 1` can be, and then millis() - at is enormous.
inline unsigned long momentNow() {
  const unsigned long now = millis();
  return now ? now : 1;
}
