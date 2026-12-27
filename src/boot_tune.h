#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

// The tune of the boot animation, computed: soft bells that go up with the
// four letters of OSSM, a high one for NEXT GEN, small ones while the name is
// typed, and a chord to end. For the small speaker nothing is below 390 Hz.

struct TuneNote {
  int at, ms;   // when, and how long it fades
  float hz, loud;
};
static const TuneNote BOOT_TUNE[] = {
    {60, 620, 392.0f, 0.55f},   {270, 620, 523.3f, 0.55f},  {430, 620, 659.3f, 0.55f},  {590, 700, 784.0f, 0.6f},
    {880, 900, 1046.5f, 0.6f},  {880, 900, 659.3f, 0.3f},
    {1320, 260, 1174.7f, 0.22f}, {1480, 260, 1318.5f, 0.22f}, {1640, 260, 1174.7f, 0.22f}, {1800, 260, 1568.0f, 0.22f},
    {2020, 900, 523.3f, 0.4f},  {2050, 900, 659.3f, 0.35f}, {2080, 900, 784.0f, 0.35f}, {2110, 880, 1046.5f, 0.4f},
};
static const int BOOT_TUNE_RATE = 16000, BOOT_TUNE_MS = 3000;
static const int BOOT_TUNE_MAX_MS = 8000;  // of an own sound
static const int BOOT_TUNE_SAMPLES = BOOT_TUNE_RATE / 1000 * BOOT_TUNE_MS;

// The battery is full: ding-dong upwards, twice
static const TuneNote FULL_TUNE[] = {
    {60, 700, 784.0f, 0.7f},  {260, 900, 1174.7f, 0.7f},  {260, 900, 784.0f, 0.25f},
    {1260, 700, 784.0f, 0.7f}, {1460, 1200, 1174.7f, 0.7f}, {1460, 1200, 784.0f, 0.25f},
};
static const int FULL_TUNE_SAMPLES = BOOT_TUNE_RATE / 1000 * 2800;

static inline void tuneFill(const TuneNote *notes, int count, int16_t *out, int samples) {
  memset(out, 0, samples * sizeof(int16_t));
  const int rise = BOOT_TUNE_RATE / 125;  // 8 ms: no click
  for (int k = 0; k < count; k++) {
    const TuneNote &note = notes[k];
    const int start = note.at * (BOOT_TUNE_RATE / 1000), n = note.ms * (BOOT_TUNE_RATE / 1000);
    // Turned a step per sample, much faster than sinf() for each
    const float step = 2 * (float)M_PI * note.hz / BOOT_TUNE_RATE, c = cosf(step), s = sinf(step);
    const float fade = expf(-4.0f / n);
    float x = 1, y = 0, loud = note.loud * 23638;
    for (int i = 0; i < n && start + i < samples; i++) {
      float shape = loud * (1 - (float)i / n) * (i < rise ? (float)i / rise : 1);
      // With a little of the octave, 2xy = sin(2a), which fades sooner
      out[start + i] += (int16_t)(shape * (y + 0.5f * x * y * (1 - (float)i / n)));
      float turned = x * c - y * s;
      y = x * s + y * c;
      x = turned;
      loud *= fade;
    }
  }
}

static inline void bootTuneFill(int16_t *out) { tuneFill(BOOT_TUNE, sizeof(BOOT_TUNE) / sizeof(BOOT_TUNE[0]), out, BOOT_TUNE_SAMPLES); }
static inline void fullTuneFill(int16_t *out) { tuneFill(FULL_TUNE, sizeof(FULL_TUNE) / sizeof(FULL_TUNE[0]), out, FULL_TUNE_SAMPLES); }
