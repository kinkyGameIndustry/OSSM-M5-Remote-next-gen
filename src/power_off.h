#pragma once

#include <stdint.h>

// The screen while the power button is held: an animated OSSM actuator and the
// seconds that are left. It lies over everything.

// The colours of pages.h (PAGES_COLORS)
void powerOffTheme(const uint32_t *colors);
// `left` of `total` ms. `note`: a line below, or null.
void powerOffShow(uint32_t left, uint32_t total, const char *note);
void powerOffHide();
bool powerOffVisible();
