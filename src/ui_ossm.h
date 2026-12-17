#pragma once

#include "lvgl.h"

// Fits the SquareLine UI (src/ui) to the OSSM's firmware at run time, so the
// generated code stays as SquareLine Studio writes it. Also used by
// tools/render-ui, so the screenshots show the same.

// ossm-rs: hides what it does not support (torque setup, interactive depth
// setup) and makes room for the fourth value's name. OSSM-Stroke: the UI as
// SquareLine made it (remote 2.2.0). Call after ui_init(), and again when the
// detected firmware changes.
void uiOssmApply(bool ossmRs);

// Whether the screen shows `obj` (for tests)
bool uiOssmShown(lv_obj_t *obj);

// The fourth value's row with ossm-rs: its name in the selected pattern and
// what the value means there, as in the OSSM's live viewer
void uiOssmShowSensation(const char *pattern, int value);
