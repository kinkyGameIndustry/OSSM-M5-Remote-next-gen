#pragma once

#include <math.h>
#include <stdint.h>

// The sounds of a tap, computed: all start and end at silence, so the speaker
// itself does not click. Names: TOUCH_SOUND_NAMES in pages.h, after "Off".

struct TouchTone {
  float from, to;  // Hz, gliding
  float second;    // a quieter tone on top, times the first; 0 none
  int ms;
  float decay;     // how much faster than its length it fades
};

static const TouchTone TOUCH_TONES[] = {
    {1300, 900, 0, 9, 4},      // Tick
    {620, 380, 0, 28, 5},      // Tap
    {480, 1050, 0, 55, 3},     // Drop
    {880, 880, 1.5f, 190, 5},  // Chime
};
static const int TOUCH_TONE_COUNT = 4;
static const int TOUCH_SOUND_RATE = 16000;

static inline int touchToneSamples(const TouchTone &t) { return t.ms * TOUCH_SOUND_RATE / 1000; }

static inline void touchToneFill(const TouchTone &t, int16_t *out) {
  const int n = touchToneSamples(t), rise = TOUCH_SOUND_RATE / 500;  // 2 ms
  float phase = 0;
  for (int i = 0; i < n; i++) {
    float at = (float)i / n;
    float loud = expf(-t.decay * at) * (1 - at) * (i < rise ? (float)i / rise : 1);
    float wave = sinf(phase) + (t.second > 0 ? 0.4f * sinf(phase * t.second) : 0);
    out[i] = (int16_t)(wave * loud * 18000);
    phase += 2 * (float)M_PI * (t.from + (t.to - t.from) * at) / TOUCH_SOUND_RATE;
  }
}
