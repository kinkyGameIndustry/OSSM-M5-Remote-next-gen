#include "touch_sound.h"

#include <LittleFS.h>
#include <M5Unified.h>

#include "boot_tune.h"
#include "touch_sounds.h"

// The speaker is only on around taps: it takes memory and battery
static const unsigned long KEEP_ON_MS = 10000;
static const uint8_t VOLUMES[] = {45, 90, 160};

static int sound = 0, volume = 0;
static int16_t *samples[TOUCH_TONE_COUNT];  // each made when it is first played
static bool touched = false, tapped = false, asked = false, running = false;
static unsigned long usedAt = 0;

bool touchSoundAvailable() { return M5.Speaker.isEnabled(); }
int touchSoundGet() { return sound; }
int touchSoundVolume() { return volume; }

void touchSoundSet(int nextSound, int nextVolume) {
  sound = constrain(nextSound, 0, TOUCH_TONE_COUNT);
  volume = constrain(nextVolume, 0, 2);
  M5.Speaker.setVolume(VOLUMES[volume]);
}

static void onTouch(lv_event_t *e) {
  if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
    touched = true;
    return;
  }
  // Released: not after scrolling, and not next to the things to tap
  lv_obj_t *obj = (lv_obj_t *)lv_event_get_param(e);
  if (!obj || lv_indev_get_scroll_obj((lv_indev_t *)lv_event_get_target(e))) return;
  if (lv_obj_get_parent(obj) && (lv_obj_get_event_count(obj) > 0 || lv_obj_check_type(obj, &lv_slider_class))) tapped = true;
}

void touchSoundAttach(lv_indev_t *indev) {
  lv_indev_add_event_cb(indev, onTouch, LV_EVENT_PRESSED, nullptr);
  lv_indev_add_event_cb(indev, onTouch, LV_EVENT_RELEASED, nullptr);
}

void touchSoundPlay() { asked = true; }

static int16_t *tune = nullptr;  // only while it plays
static const char OWN[] = "/boot.pcm", NEW[] = "/boot.new";
static volatile int own = -1;    // unknown yet

static bool mounted = false;
// Formatting an empty file system takes seconds: only to save something
static bool mount(bool format) {
  if (!mounted) mounted = LittleFS.begin(format, "/littlefs", 4, "spiffs");
  return mounted;
}

bool touchSoundOwnTune() {
  if (own < 0) own = mount(false) && LittleFS.exists(OWN);
  return own;
}

const char *touchSoundSaveTune(const int16_t *samples, size_t count) {
  if (count == 0) {
    if (mount(false)) LittleFS.remove(OWN);
    own = 0;
    return nullptr;
  }
  if (!mount(true)) return "The remote could not store it";
  File file = LittleFS.open(NEW, "w");
  size_t size = count * sizeof(int16_t);
  bool written = file && file.write((const uint8_t *)samples, size) == size;
  file.close();
  // The old one stays until the new one is complete
  if (!written || !LittleFS.rename(NEW, OWN)) {
    LittleFS.remove(NEW);
    return "The remote could not store it";
  }
  own = 1;
  return nullptr;
}

// The own sound into `tune`; the number of samples, or 0
static size_t loadOwn() {
  if (!touchSoundOwnTune()) return 0;
  File file = LittleFS.open(OWN, "r");
  size_t size = file ? file.size() : 0;
  if (size == 0 || size > (size_t)BOOT_TUNE_MAX_MS * BOOT_TUNE_RATE / 1000 * 2) return 0;
  tune = (int16_t *)ps_malloc(size);
  if (tune && file.read((uint8_t *)tune, size) == size) return size / 2;
  free(tune);
  tune = nullptr;
  return 0;
}

void touchSoundTuneStop() {
  if (!tune) return;
  M5.Speaker.stop();
  // The speaker's task reads it until it noticed
  for (int i = 0; i < 50 && M5.Speaker.isPlaying(); i++) delay(2);
  free(tune);
  tune = nullptr;
  M5.Speaker.setVolume(VOLUMES[volume]);
}

void touchSoundFull() {
  if (!touchSoundAvailable()) return;
  touchSoundTuneStop();
  running = M5.Speaker.begin();
  usedAt = millis();
  if (!running) return;
  tune = (int16_t *)ps_malloc(FULL_TUNE_SAMPLES * sizeof(int16_t));
  if (!tune) return;
  fullTuneFill(tune);
  M5.Speaker.setVolume(VOLUMES[max(volume, 1)]);
  M5.Speaker.playRaw(tune, FULL_TUNE_SAMPLES, BOOT_TUNE_RATE, false, 1, 0, true);
}

void touchSoundTune() {
  if (!touchSoundAvailable()) return;
  touchSoundTuneStop();
  running = M5.Speaker.begin();
  usedAt = millis();
  if (!running) return;
  size_t count = loadOwn();
  if (count == 0) {
    tune = (int16_t *)ps_malloc(BOOT_TUNE_SAMPLES * sizeof(int16_t));
    if (!tune) return;
    bootTuneFill(tune);
    count = BOOT_TUNE_SAMPLES;
  }
  M5.Speaker.playRaw(tune, count, BOOT_TUNE_RATE, false, 1, 0, true);
}

static void play() {
  const TouchTone &tone = TOUCH_TONES[sound - 1];
  int16_t *&made = samples[sound - 1];
  if (!made) {
    made = (int16_t *)ps_malloc(touchToneSamples(tone) * sizeof(int16_t));
    if (!made) return;
    touchToneFill(tone, made);
  }
  M5.Speaker.playRaw(made, touchToneSamples(tone), TOUCH_SOUND_RATE, false, 1, 0, true);
}

void touchSoundLoop(bool taps) {
  bool start = asked || (taps && (touched || tapped)), now = asked || (taps && tapped);
  touched = tapped = asked = false;
  if (tune && (now || !M5.Speaker.isPlaying())) touchSoundTuneStop();
  if (start && sound > 0 && touchSoundAvailable()) {
    // On from the touch, so it is ready when the finger lifts
    running = M5.Speaker.begin();
    usedAt = millis();
    if (running && now) play();
  } else if (running && millis() - usedAt > KEEP_ON_MS) {
    M5.Speaker.end();
    running = false;
  }
}
