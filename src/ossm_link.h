#pragma once

#include <stddef.h>
#include <stdint.h>

// Talks to an OSSM running the ossm-rs firmware over Bluetooth, in the
// background: searches for it, pairs (encrypted, "just works"), and
// - reads its pattern list, so the remote can offer every pattern
// - sends whether to join the home WiFi, and with which credentials
//   (only accepted during the first 2 minutes after the OSSM was switched
//   on, while it is not moving)
// - reads its WiFi status, the WebSocket access key and the code that
//   unlocks control from the viewer
// then disconnects.

enum class OssmLinkMode {
  Keep,    // only read; do not change the OSSM's WiFi
  Direct,  // tell the OSSM to work without WiFi
  Home,    // tell the OSSM to join the home WiFi
};

// Load what earlier syncs learned (the pattern list). Call once in setup().
void ossmLinkBegin();

// Sync in the background. Replaces a sync that is still in progress.
void ossmLinkSync(OssmLinkMode mode);

// A short status line for the UI, e.g. "OSSM: 192.168.1.42"
const char *ossmLinkStatus();

// False if the last sync did not get the OSSM into the chosen mode (yet)
bool ossmLinkSucceeded();

// Increments whenever the results below change
uint32_t ossmLinkGeneration();

// Room for the viewer address
#define OSSM_LINK_URL_SIZE 112

// The viewer address with the access key and the control code, e.g.
// "http://192.168.1.42/#key=<43 characters>&code=123456". False while unknown.
bool ossmLinkViewerUrl(char *out, size_t size);

// The OSSM's pattern names separated by '\n' (an LVGL roller's options), and
// whether patterns must be selected by this index (PATTERN_ENGINE command).
// False while unknown: use the remote's own list then.
bool ossmLinkPatterns(char *out, size_t size);
