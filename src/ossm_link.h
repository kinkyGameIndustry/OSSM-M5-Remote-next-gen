#pragma once

#include <stddef.h>
#include <stdint.h>

// Talks to an OSSM running the ossm-rs firmware over Bluetooth, in the
// background: searches for it, pairs (encrypted, "just works"), and
// - reads its pattern list, so the remote can offer every pattern
// - sends whether to join the home WiFi, and with which credentials
//   (only accepted while the OSSM is not moving, during the first 2 minutes
//   after it was switched on or while it has no working home WiFi)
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
void ossmLinkStartImprov();

// ---- New WiFi settings for the OSSM, see wifi_flow.h ----

enum class OssmSend : uint8_t {
  None,
  Searching,    // for the OSSM's Bluetooth
  Connecting,   // pairing, then sending
  Joining,      // the OSSM tries the network
  // How it ended
  Online,       // it has an address
  Unavailable,  // it can not join the network
  Refused,      // it takes no settings now
  NotFound,
  NoConnection, // Bluetooth or pairing failed
  OtherKey,     // it has another access key than this remote knows
  Lost,         // the connection broke after sending: it may have them
};
// To the OSSM with this address and no other. Replaces a running sync.
void ossmLinkSend(const uint8_t mac[6], const char *ssid, const char *password, uint32_t searchMs);
OssmSend ossmLinkSent();
// Ends it as soon as possible
void ossmLinkSendCancel();
// Bluetooth is in use, or about to be
bool ossmLinkBusy();
// The 32 bytes of the OSSM's access key; false while unknown
bool ossmLinkKey(uint8_t out[32]);
// Forgets the key, the code and the address: another OSSM
void ossmLinkForget();
// The next sync may replace the key: the user chose this OSSM again
void ossmLinkReadAgain();
// The key, the code or the patterns are missing, or are to be read again
bool ossmLinkIncomplete();

// A short status line for the UI, e.g. "OSSM: 192.168.1.42"
const char *ossmLinkStatus();

// False if the last sync did not get the OSSM into the chosen mode (yet)
bool ossmLinkSucceeded();
// The last sync did not get the choice across, and none is running
bool ossmLinkFailed();

// Increments whenever the results below change
uint32_t ossmLinkGeneration();

// The OSSM's pattern names separated by '\n' (an LVGL roller's options), in
// its order: select a pattern by this index (CMD_PATTERN_ENGINE). False while
// unknown: use the remote's copy of the list then (T_PATTERN_OPTIONS).
bool ossmLinkPatterns(char *out, size_t size);

// What is needed to connect to the OSSM's WebSocket. `host` is its address, or
// empty while unknown (then it is ossm.local). False without key or code.
bool ossmLinkAccess(char *host, size_t hostSize, char *key, size_t keySize, char *code, size_t codeSize);

// The same, entered by the user (pairing.h): once on the home WiFi the OSSM's
// Bluetooth is off, so the remote cannot read them. False during a sync.
bool ossmLinkSetAccess(const char *host, const char *key, const char *code);
