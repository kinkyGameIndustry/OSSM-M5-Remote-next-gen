#include "sensation.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

enum class Kind { Force, Steps, Ratio, Variation, SpeedRange, Percent, Seconds, Inert };

struct Entry {
  const char *pattern;
  const char *name;
  Kind kind;
  double min;
  double max;
  bool experimental;
};

// pattern-controls.mjs SENSATION, in its order
static const Entry TABLE[] = {
    // A pattern until OSSM firmware 2.4, then a switch in the viewer
    {"Torque", "Force", Kind::Force, 0, 0, false},
    {"Deeper", "Steps", Kind::Steps, 2, 22, false},
    {"Insist", "Steps", Kind::Steps, 2, 22, false},
    {"Jackhammer", "Steps", Kind::Steps, 2, 22, false},
    {"Hammerjack", "Steps", Kind::Steps, 2, 22, false},
    {"Pull", "Steps", Kind::Steps, 2, 22, false},
    {"Push", "Steps", Kind::Steps, 2, 22, false},
    {"Stutter", "Steps & vibration", Kind::Steps, 5, 25, false},
    {"Half'n'Half", "In/out speed ratio", Kind::Ratio, 0, 0, false},
    {"Teasing Pounding", "In/out speed ratio", Kind::Ratio, 0, 0, false},
    {"Humanize", "Variation", Kind::Variation, 5, 40, false},
    {"Random", "Speed range", Kind::SpeedRange, 100, 20, true},
    {"Echo", "Repeat length", Kind::Percent, 15, 65, true},
    {"Black Hole", "Steps to centre", Kind::Steps, 4, 10, true},
    {"Teleport", "Zone width", Kind::Percent, 12, 32, true},
    {"Pinball", "Short hop speed", Kind::Percent, 35, 90, true},
    {"Heartbeat", "Rest time", Kind::Seconds, 200, 1400, true},
    {"Knot", "Knot position", Kind::Percent, 10, 90, false},
    // The viewer writes "Smooth ↔ robotic"; the remote's fonts have no arrow
    {"Robo Stroke", "Smooth <-> robotic", Kind::Percent, 0, 100, false},
    {"Stop'n'Go", "Pause length", Kind::Seconds, 100, 10000, false},
    {"Simple Stroke", "Sensation (no effect)", Kind::Inert, 0, 0, false},
    {"None", "Sensation (no effect)", Kind::Inert, 0, 0, false},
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

bool patternExperimental(const char *pattern) {
  const Entry *entry = find(pattern);
  return entry && entry->experimental;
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
    case Kind::SpeedRange: {
      // Of the set speed, with at most one decimal
      int low = (int)floor(scaled(x, entry->min, entry->max) * 10 + 0.5);
      if (low == 1000) snprintf(out, size, "100%%");
      else if (low % 10 == 0) snprintf(out, size, "%d-100%%", low / 10);
      else snprintf(out, size, "%d.%d-100%%", low / 10, low % 10);
      break;
    }
    case Kind::Percent:
      // Math.round: halves up
      snprintf(out, size, "%d%%", (int)floor(scaled(x, entry->min, entry->max) + 0.5));
      break;
    case Kind::Seconds:
      snprintf(out, size, entry->max < 2000 ? "%.2f s" : "%.1f s", floor(scaled(x, entry->min, entry->max) + 1e-9) / 1000.0);
      break;
    case Kind::Inert:
      snprintf(out, size, "no effect");
      break;
  }
}
