#include "sensation.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

enum class Kind { Force, Steps, Ratio, Variation, Percent, Seconds, Inert };

struct Entry {
  const char *pattern;
  const char *name;
  Kind kind;
  double min;
  double max;
};

// viewer.js SENSATION, in its order
static const Entry TABLE[] = {
    // A pattern until OSSM firmware 2.4, then a switch in the viewer
    {"Torque", "Force", Kind::Force, 0, 0},
    {"Deeper", "Steps", Kind::Steps, 2, 22},
    {"Insist", "Steps", Kind::Steps, 2, 22},
    {"Jackhammer", "Steps", Kind::Steps, 2, 22},
    {"Hammerjack", "Steps", Kind::Steps, 2, 22},
    {"Pull", "Steps", Kind::Steps, 2, 22},
    {"Push", "Steps", Kind::Steps, 2, 22},
    {"Stutter", "Steps & vibration", Kind::Steps, 5, 25},
    {"Half'n'Half", "In/out speed ratio", Kind::Ratio, 0, 0},
    {"Teasing Pounding", "In/out speed ratio", Kind::Ratio, 0, 0},
    {"Humanize", "Variation", Kind::Variation, 5, 40},
    {"Knot", "Knot position", Kind::Percent, 10, 90},
    // The viewer writes "Smooth ↔ robotic"; the remote's fonts have no arrow
    {"Robo Stroke", "Smooth <-> robotic", Kind::Percent, 0, 100},
    {"Stop'n'Go", "Pause length", Kind::Seconds, 100, 10000},
    {"Simple Stroke", "Sensation (no effect)", Kind::Inert, 0, 0},
    {"None", "Sensation (no effect)", Kind::Inert, 0, 0},
};

static const Entry *find(const char *pattern) {
  if (pattern == nullptr) return nullptr;
  for (const Entry &entry : TABLE) {
    if (strcmp(entry.pattern, pattern) == 0) return &entry;
  }
  return nullptr;
}

// PatternCtx::scale_sensation, as the viewer mirrors it
static double scaled(int x, double min, double max) { return min + (max - min) * (x / 100.0 + 1) / 2; }

const char *sensationName(const char *pattern) {
  const Entry *entry = find(pattern);
  return entry ? entry->name : "Sensation";
}

bool sensationInert(const char *pattern) {
  const Entry *entry = find(pattern);
  return entry && entry->kind == Kind::Inert;
}

void sensationValue(const char *pattern, int x, char *out, size_t size) {
  const Entry *entry = find(pattern);
  if (entry == nullptr) {
    snprintf(out, size, "%d", x);
    return;
  }
  switch (entry->kind) {
    case Kind::Force:
      // (x + 100) / 2 in JavaScript: may end in .5
      if ((x + 100) % 2 == 0) snprintf(out, size, "%d%%", (x + 100) / 2);
      else snprintf(out, size, "%.1f%%", (x + 100) / 2.0);
      break;
    case Kind::Steps: {
      int steps = (int)floor(scaled(x, entry->min, entry->max) + 1e-9);
      snprintf(out, size, "%d steps", steps < 1 ? 1 : steps);
      break;
    }
    case Kind::Ratio:
      if (x > 0) snprintf(out, size, "+%d%%, in faster", x);
      else if (x < 0) snprintf(out, size, "%d%%, out faster", x);
      else snprintf(out, size, "0%%, even");
      break;
    case Kind::Variation:
      snprintf(out, size, "up to %d%%", (int)floor(scaled(x, entry->min, entry->max) + 1e-9));
      break;
    case Kind::Percent:
      // Math.round: halves up
      snprintf(out, size, "%d%%", (int)floor(scaled(x, entry->min, entry->max) + 0.5));
      break;
    case Kind::Seconds:
      snprintf(out, size, "%.1f s", floor(scaled(x, entry->min, entry->max) + 1e-9) / 1000.0);
      break;
    case Kind::Inert:
      snprintf(out, size, "no effect");
      break;
  }
}
