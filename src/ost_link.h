#pragma once

#include "pages.h"

// Connects to OSSM Streaming Tools (OST) on the home network the way a paired
// phone does (OST's src/server/devices.js): its live view, and the actions a
// phone may do. In a task of its own, so OST never holds up the knobs.

void ostBegin();
bool ostPaired();
// Pairs with the link behind OST's QR code (blocks for a few seconds). Null
// when it worked, else why not.
const char *ostPair(const OstLink &link);

// Whether the live view is needed. Once connected it stays on, so the middle
// key can stop the show from every screen.
void ostWant(bool wanted);

OstPhase ostPhase();
// Fills `state`; true if something changed since the last call
bool ostTake(OstState *state);
// What went wrong with the last action, for a few seconds; else ""
const char *ostMessage();

// An action of OST's PHONE_ACTIONS. `name`: the scene for "obs-scene". "stop"
// goes before everything that still waits.
void ostSend(const char *action, const char *name);
void ostSendLimit(int limit, int percent);  // one of OstLimit
