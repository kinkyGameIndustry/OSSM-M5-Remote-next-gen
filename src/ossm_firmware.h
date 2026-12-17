#pragma once

// Which firmware the paired OSSM runs, and what the remote offers for it.
//
// ossm-rs marks its ESP-NOW heartbeat with command 30 (CMD_PATTERN_ENGINE),
// a command the original protocol (OSSM-Stroke, the upstream remote) does not
// have. Older ossm-rs builds without that marker are recognised by their
// Bluetooth OSSM service (its pattern list). Anything else is OSSM-Stroke,
// which gets exactly what remote version 2.2.0 did.
// No Arduino code here, so test/ checks it on a computer.

#include <stdint.h>

#include "espnow_link.h"

enum class OssmFirmware : uint8_t {
  Unknown = 0,  // nothing heard yet: treated like OSSM-Stroke
  Stroke = 1,   // OSSM-Stroke (KinkyMakers / ortlof C++ firmware)
  OssmRs = 2,
};

// `heartbeat`: what the last heartbeat said; `bleOssmRs`: the OSSM service's
// pattern list is known; `saved`: what was detected last time
OssmFirmware ossmDetectFirmware(EspNowHeartbeat heartbeat, bool bleOssmRs, OssmFirmware saved);

struct OssmFirmwareProfile {
  const char *patterns;     // the roller's list until the OSSM sent its own
  int32_t patternCommand;   // CMD_PATTERN_ENGINE or CMD_PATTERN
  int initialPattern;       // selected at start
  bool torqueSetup;         // Setup Torque screen (CMD_TORQUE_F / _R)
  bool depthSetup;          // Set Depth Interactively / Fancy
  bool reboot;              // hold the right knob in the menu: CMD_REBOOT
  bool namedSensation;      // fourth value named per pattern (sensation.h)
  bool resyncOnConnect;     // send all settings when the OSSM is found again
  bool limitsFromHeartbeat; // max speed and travel from every heartbeat
};

const OssmFirmwareProfile &ossmFirmwareProfile(OssmFirmware firmware);

// OSSM-Stroke as in 2.2.0: the speed limit from the pairing packet, 300 if it
// is above the current one
float ossmStrokeSpeedLimit(float current, float received);
