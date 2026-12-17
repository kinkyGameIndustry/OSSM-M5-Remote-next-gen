#include "ossm_firmware.h"

#include <math.h>

#include "language.h"
#include "m5_protocol.h"

OssmFirmware ossmDetectFirmware(EspNowHeartbeat heartbeat, bool bleOssmRs, OssmFirmware saved) {
  switch (heartbeat) {
    case EspNowHeartbeat::OssmRs: return OssmFirmware::OssmRs;
    case EspNowHeartbeat::Plain: return bleOssmRs ? OssmFirmware::OssmRs : OssmFirmware::Stroke;
    case EspNowHeartbeat::None: break;
  }
  if (saved != OssmFirmware::Unknown) return saved;
  return bleOssmRs ? OssmFirmware::OssmRs : OssmFirmware::Unknown;
}

static const OssmFirmwareProfile OSSM_RS = {
    T_PATTERN_OPTIONS, CMD_PATTERN_ENGINE, 0, false, false, false, true, true, true,
};

// Remote version 2.2.0
static const OssmFirmwareProfile STROKE = {
    T_PATTERN_OPTIONS_STROKE, CMD_PATTERN, 2, true, true, true, false, false, false,
};

const OssmFirmwareProfile &ossmFirmwareProfile(OssmFirmware firmware) {
  return firmware == OssmFirmware::OssmRs ? OSSM_RS : STROKE;
}

float ossmStrokeSpeedLimit(float current, float received) {
  if (!isfinite(received) || received <= 0) return current;
  return received > current ? 300.0f : received;
}
