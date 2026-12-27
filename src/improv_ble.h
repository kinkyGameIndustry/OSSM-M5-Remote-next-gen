#pragma once
#include "improv_packet.h"

#define IMPROV_INSTRUCTIONS "Choose OSSM-M5-Remote in your Improv Wi-Fi app. Pair over Bluetooth and send a 2.4 GHz network within 2 minutes."

// Only the link task starts/stops NimBLE. WiFi and the display stay on the UI task.
enum class ImprovState { Idle, Starting, Ready, Received, Joining, Failed, Saved, Cancel, Done, Error };
ImprovState improvState();
void improvStart();
void improvCancel();
bool improvTake(ImprovCredentials &credentials);
void improvResult(bool connected);
void improvServe();  // link task, between NimBLE init and deinit
void improvStopped();
void improvFailedToStart();
