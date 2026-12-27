#pragma once

// A page on the home WiFi to paste a link into, from the computer or phone
// that shows it: OST's (Settings, "Phone or tablet", Copy link) or the OSSM's
// viewer link. Needs the code on the remote's screen, so nobody else on the
// network can connect the remote to something. Only open while it is shown.

// False without the home WiFi
bool pairingOpen();
void pairingClose();
bool pairingIsOpen();
const char *pairingCode();
// What was connected last, or what went wrong; "" while nothing happened
const char *pairingResult();
// Connects to what this link is for. What came of it, for the user; blocks for
// a few seconds. Also used by web_settings.cpp, from its own task.
const char *pairingConnect(const char *link, bool *connected);
// Call from loop()
void pairingLoop();
