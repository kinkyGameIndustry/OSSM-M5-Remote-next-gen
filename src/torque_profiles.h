#pragma once

#include <string.h>

// The Torque profiles of the OSSM's live viewer (PROFILES in ossm-rs
// web-telemetry/assets/viewer.js): choosing one sends all of these values.
// test/ compares them with the viewer. Names: TORQUE_PROFILE_NAMES in pages.h.
struct TorqueProfile {
  int give, hold, attempts, gspeed, rspeed;
  const char *rforce, *after;
  int creep, detect;
};

static const TorqueProfile TORQUE_PROFILES[] = {
    {25, 2000, 2, 40, 15, "same", "reverse", 0, 350},  // Soft
    {12, 1000, 3, 60, 25, "same", "shorter", 0, 300},  // Balanced
    {5, 400, 4, 80, 40, "same", "shorter", 2, 250},    // Firm
    {8, 800, 6, 60, 20, "same", "shorter", 3, 300},    // Persistent
};
static const int TORQUE_PROFILE_COUNT = 4;

static inline bool torqueProfileEquals(const TorqueProfile &a, const TorqueProfile &b) {
  return a.give == b.give && a.hold == b.hold && a.attempts == b.attempts && a.gspeed == b.gspeed && a.rspeed == b.rspeed &&
         strcmp(a.rforce, b.rforce) == 0 && strcmp(a.after, b.after) == 0 && a.creep == b.creep && a.detect == b.detect;
}
