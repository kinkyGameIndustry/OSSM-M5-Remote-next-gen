#pragma once

// Tells an OSSM running the ossm-rs firmware (with WebSocket telemetry) over
// Bluetooth whether to join the home WiFi, and with which credentials.
//
// Runs in the background: it searches for the OSSM, pairs (encrypted, "just
// works"), sends the choice and disconnects. The OSSM only accepts it during
// the first 2 minutes after it was switched on, while it is not moving.

// Send the choice. Replaces a send that is still in progress.
void ossmLinkSend(bool homeWifi);

// A short status line for the UI, e.g. "OSSM: 192.168.1.42"
const char *ossmLinkStatus();

// False if the last send did not get the OSSM into the chosen mode (yet)
bool ossmLinkSucceeded();
