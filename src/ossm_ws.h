#pragma once

#include "pages.h"

// Reads and changes the OSSM's Torque settings over its encrypted WebSocket
// (ossm-rs docs/websocket-telemetry.md), which ESP-NOW does not offer.
//
// Connected while wanted: it also tells whether another app controls the OSSM.
// It takes control just long enough for one change and releases it again, so
// a running pattern goes on and other apps can control the OSSM. Moving the
// OSSM stays with ESP-NOW, except pulling out.

// Only available after the active WiFi session received authenticated data.
#define OSSM_LINK_URL_SIZE 112
bool ossmWsViewerUrl(char *out, size_t size);

void ossmWsBegin();
void ossmWsWant(bool wanted);
void ossmWsView(TorqueView *out);

void ossmWsTorque(bool on);
void ossmWsForce(int percent);
void ossmWsProfile(int index);
// Raises one of the OSSM's own safety limits, for every app and remote: 0
// speed, 1 depth, 2 stroke. Only while the machine stands still. The view has
// the new limit, or a message why not.
void ossmWsRaiseLimit(int which, int percent);

// All the way out after a STOP, and stay there. ESP-NOW cannot do this: a
// paused OSSM first finishes the stroke it was in, inward too. Only call it
// when possible; the result is in the view (`pulling`, `message`).
bool ossmWsCanPullOut();
void ossmWsPullOut();
void ossmWsCancelPullOut();  // the OSSM was stopped

// Stops and switches the motor off, which works whoever is in control. ESP-NOW
// only pauses. False: no connection. The view tells when it is off.
bool ossmWsMotorOff();

// Sends firmware: switches the motor off, and the OSSM restarts into it.
// `data` must stay until this returns; call it from a task of its own.
// Returns an error for the user, or null.
const char *ossmWsInstall(const uint8_t *data, size_t size, const char *sha256, volatile int *progress);
