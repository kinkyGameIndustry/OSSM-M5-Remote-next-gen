#pragma once

// What the fourth value (sensation, -100..100) does in each of the OSSM's
// patterns: the same names and values as the OSSM's live viewer (table
// SENSATION in ossm-rs web-telemetry/assets/pattern-controls.mjs), in plain ASCII
// for the remote's fonts. No Arduino code here, so test/ checks it on a computer.

#include <stddef.h>

// E.g. "Force" for "Torque", "Steps" for "Deeper", "Sensation" for a pattern
// it does not know
const char *sensationName(const char *pattern);

// Whether the value changes nothing in this pattern
bool sensationInert(const char *pattern);

// New patterns that are still being tried out
bool patternExperimental(const char *pattern);

// The value as the pattern uses it, e.g. "12 steps", "2.5 s", "75%"
void sensationValue(const char *pattern, int value, char *out, size_t size);
