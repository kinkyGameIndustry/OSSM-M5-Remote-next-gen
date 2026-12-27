#pragma once

#include <stdint.h>

// "OSSM NEXT GEN" and who made it, for about three seconds after switching on.
// It lies over the first screen: the remote already connects behind it.

// The line at the bottom, and the colours of pages.h (PAGES_COLORS): before
// it starts
void bootAnimationText(const char *text);
void bootAnimationTheme(const uint32_t *colors);
// `byItself` false: only bootAnimationShow moves it
void bootAnimationStart(const char *version, bool byItself = true);
bool bootAnimationRuns();
// At once, e.g. when something was pressed
void bootAnimationEnd();
// One moment of it: the timer does this, and tools/render-ui for its images.
// False when it is over.
bool bootAnimationShow(uint32_t ms);
