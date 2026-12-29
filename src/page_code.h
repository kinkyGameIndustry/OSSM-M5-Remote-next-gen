#pragma once

#include <Arduino.h>

// Whether a page got the 6 digit code on the remote's screen. Takes as long for
// every wrong code; an empty `code` (page closed) never matches.
static inline bool codeMatches(const String &given, const char *code) {
  if (given.length() != 6 || code[0] == '\0') return false;
  uint8_t diff = 0;
  for (int i = 0; i < 6; i++) diff |= given[i] ^ code[i];
  return diff == 0;
}
