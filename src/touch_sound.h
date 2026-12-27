#pragma once

#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"

// A short sound from the built-in speaker when a finger taps something. Only
// on a board that M5Unified knows to have a speaker.

bool touchSoundAvailable();
// sound: 0 is off, else one of TOUCH_SOUND_NAMES; volume: 0 low, 1 medium, 2 high
void touchSoundSet(int sound, int volume);
int touchSoundGet();
int touchSoundVolume();
// Sounds on the taps of this touch screen
void touchSoundAttach(lv_indev_t *indev);
void touchSoundPlay();
// The tune of the boot animation, as loud as the taps, also when those are off
void touchSoundTune();
void touchSoundTuneStop();
// The battery is full; at least at medium volume, to hear it from a distance
void touchSoundFull();
// An own sound in its place, of BOOT_TUNE_RATE samples a second, kept in the
// file system; none: the tune again. An error for the user, or null. Any task.
const char *touchSoundSaveTune(const int16_t *samples, size_t count);
bool touchSoundOwnTune();
// Call in every loop, after lv_task_handler(): what a tap does (STOP) goes
// first. `taps`: whether taps sound now; touchSoundPlay() always does.
void touchSoundLoop(bool taps);
