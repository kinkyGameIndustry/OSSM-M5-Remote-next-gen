#pragma once

// The frames of the shared status and ordered commands between this remote and
// an OSSM running ossm-rs, exactly as docs/device-link.md in the ossm-rs
// repository describes them (little endian; none is 36 bytes long, which is
// the packet of m5_protocol.h). Who sends them when: espnow_link.cpp.
// No Arduino code here, so test/ checks it on a computer.

#include <stddef.h>
#include <stdint.h>

#define DEVICE_HELLO_SIZE 12
#define DEVICE_COMMAND_SIZE 24
// With a proof, see deviceLinkProofData
#define DEVICE_PROOF_SIZE 16
#define DEVICE_PROVEN_COMMAND_SIZE (DEVICE_COMMAND_SIZE + DEVICE_PROOF_SIZE)
#define DEVICE_STATUS_SIZE 56
// A name of its user's own for the OSSM: at most 20 characters without accents,
// and zeros after it. It is behind the status of an OSSM that can have one, and
// in the frame of DEVICE_CMD_RENAME: the command, a proof (zeros without the
// key), the name.
#define DEVICE_OWN_NAME_MAX 20
#define DEVICE_OWN_NAME_SIZE 24
#define DEVICE_NAMED_STATUS_SIZE (DEVICE_STATUS_SIZE + DEVICE_OWN_NAME_SIZE)
#define DEVICE_RENAME_SIZE (DEVICE_PROVEN_COMMAND_SIZE + DEVICE_OWN_NAME_SIZE)

// Feature bits
#define DEVICE_FEATURE_MACHINE 1
#define DEVICE_FEATURE_OPERATOR 2
#define DEVICE_FEATURE_ORDERED 4
#define DEVICE_FEATURE_WIFI 32
#define DEVICE_FEATURE_PAIRING 64
#define DEVICE_FEATURE_TAKE_OVER 128
#define DEVICE_FEATURE_NAME 256
// All bits this remote has a name for
#define DEVICE_FEATURES_NAMED 511
// What this remote knows
#define DEVICE_FEATURES_REMOTE (DEVICE_FEATURE_MACHINE | DEVICE_FEATURE_OPERATOR | DEVICE_FEATURE_ORDERED | DEVICE_FEATURE_PAIRING | \
                                DEVICE_FEATURE_TAKE_OVER)

enum class MachineState : uint8_t {
  Unknown = 0,  // never sent: no recent status
  Ready = 1,
  Homing = 2,
  Active = 3,
  Paused = 4,
  Fault = 5,
};

enum class MachineFault : uint8_t {
  None = 0,
  MotorUnresponsive = 1,
  MotorPowerCycle = 2,
  BoardSetup = 3,
  Tracking = 4,
  HomingFailed = 5,
  // Other codes: a fault this remote has no name for
};

enum class MachineOperator : uint8_t {
  Free = 0,
  M5 = 1,
  Ble = 2,
  Viewer = 3,
  Ost = 4,
  App = 5,  // also any code this remote does not know
};

enum class CommandResult : uint8_t {
  Ok = 0,
  StaleSession = 1,
  Rejected = 2,
  Invalid = 3,
  Unsupported = 4,
  Fault = 5,
  NotInControl = 6,
  NotPaired = 7,  // it needs a proof that this remote knows the access key
};

// WiFi commands: only at standstill, only with DEVICE_FEATURE_WIFI
#define DEVICE_CMD_WIFI_SETUP 40
#define DEVICE_CMD_USE_DIRECT 41
#define DEVICE_CMD_USE_HOME 42
#define DEVICE_CMD_FORGET_WIFI 43
// Pairing apps: only with DEVICE_FEATURE_PAIRING, always with a proof
#define DEVICE_CMD_PAIR_WINDOW 44  // 1 opens it, 0 closes it
#define DEVICE_CMD_ALLOW 45        // the number of the request
#define DEVICE_CMD_REFUSE 46
#define DEVICE_CMD_FORGET_APP 47   // the number of the app
#define DEVICE_CMD_NEW_KEY 48      // then as DEVICE_CMD_WIFI_SETUP
#define DEVICE_CMD_TELL_APP 49     // its place on the list, from 0

// Only with DEVICE_FEATURE_TAKE_OVER: the machine pauses, and this remote becomes
// its operator. Answered when that is done.
#define DEVICE_CMD_TAKE_OVER 50

// Only with DEVICE_FEATURE_NAME, with deviceLinkRename
#define DEVICE_CMD_RENAME 51

// Status flags
#define DEVICE_FLAG_MOVING 1
#define DEVICE_FLAG_HOMED 2
#define DEVICE_FLAG_YOU 4
#define DEVICE_FLAG_TORQUE 8
#define DEVICE_FLAG_HOME_WIFI 16    // on it, with an address
#define DEVICE_FLAG_BLUETOOTH 32
#define DEVICE_FLAG_WANTS_WIFI 64

struct DeviceStatus {
  uint16_t features;
  uint8_t deviceId[6];
  MachineState state;  // Unknown for a code this remote does not know
  MachineFault fault;
  uint32_t boot;
  uint32_t nonce;
  uint32_t session;
  uint32_t seq;
  uint32_t ack;
  CommandResult result;
  MachineOperator op;
  uint16_t flags;
  uint8_t pattern;     // index on the OSSM's own list
  uint8_t channel;     // 0: it does not say
  uint16_t network;    // deviceLinkNetworkTag of its network, 0 for none
  uint16_t maxSpeed;   // mm/s
  uint16_t travel;     // 0.1 mm
  uint16_t speed;      // 0.1 mm/s
  uint16_t depth;      // 0.1 mm
  uint16_t stroke;     // 0.1 mm
  int16_t sensation;   // -1000..1000
  char name[DEVICE_OWN_NAME_SIZE];  // of its user's own, "" for none
};

// ---- Pairing apps: what the OSSM tells about them ----

#define DEVICE_NOTE_SIZE 68
#define DEVICE_APP_NAME_SIZE 25  // with the 0 at the end
#define DEVICE_NEVER 0xFFFFFFFFu

enum class AppAsk : uint8_t { None = 0, Pair = 1, Control = 2 };
enum class AppOutcome : uint8_t { None = 0, Allowed = 1, Refused = 2, Expired = 3, GaveUp = 4 };

struct DeviceNote {
  bool app;  // about a paired app; else the window and the request
  uint32_t session;
  uint32_t seq;
  uint32_t number;  // of the request or the app; 0 for none
  char name[DEVICE_APP_NAME_SIZE];
  // The window and the request
  uint32_t code;    // 0..999999, to compare
  AppAsk ask;
  uint8_t seconds;  // left for the answer
  uint8_t window;   // seconds left, 0 when closed
  AppOutcome last;
  // The app
  uint8_t place, count;
  bool connected, mayControl;
  uint32_t minutes;  // since it was connected, or DEVICE_NEVER since the OSSM started
};

// False unless it is one of the two, of version 1. Its proof is still to be
// checked: the last 16 bytes against HMAC-SHA256(access key, deviceLinkNoteData).
bool deviceLinkDecodeNote(const uint8_t *data, int len, DeviceNote *out);
#define DEVICE_NOTE_DATA_SIZE 60
void deviceLinkNoteData(const uint8_t deviceId[6], const uint8_t note[DEVICE_NOTE_SIZE], uint8_t out[DEVICE_NOTE_DATA_SIZE]);

void deviceLinkHello(uint32_t nonce, uint8_t out[DEVICE_HELLO_SIZE]);
void deviceLinkCommand(uint32_t session, uint32_t counter, int32_t command, float value,
                       uint8_t out[DEVICE_COMMAND_SIZE]);

// The commands that may need a proof
bool deviceLinkNeedsProof(int32_t command);
// What the proof is made of: its first 16 bytes of HMAC-SHA256(access key,
// this) go behind the 24 bytes of `command`
#define DEVICE_PROOF_DATA_SIZE 31
void deviceLinkProofData(const uint8_t deviceId[6], const uint8_t command[DEVICE_COMMAND_SIZE],
                         uint8_t out[DEVICE_PROOF_DATA_SIZE]);

// The frame that gives the OSSM a name; "" takes it away. False for a name it
// would not take. The proof is still zeros: with the key, the first 16 bytes of
// HMAC-SHA256(access key, deviceLinkRenameData) go to DEVICE_COMMAND_SIZE.
bool deviceLinkRename(uint32_t session, uint32_t counter, const char *name, uint8_t out[DEVICE_RENAME_SIZE]);
#define DEVICE_RENAME_DATA_SIZE (DEVICE_PROOF_DATA_SIZE + DEVICE_OWN_NAME_SIZE)
void deviceLinkRenameData(const uint8_t deviceId[6], const uint8_t frame[DEVICE_RENAME_SIZE],
                          uint8_t out[DEVICE_RENAME_DATA_SIZE]);
// Without the spaces around it, 20 characters at most, and none the OSSM refuses
bool deviceLinkNameValid(const char *name);

// Tells networks apart without sending their name. 0 only for "".
uint16_t deviceLinkNetworkTag(const char *ssid);

// Whether a Bluetooth address (as written, first byte first) is that machine's
bool deviceLinkBluetoothMatches(const uint8_t deviceId[6], const uint8_t address[6]);

// "OSSM 42AB": what an OSSM without a name of its own is called
#define DEVICE_NAME_SIZE 10
void deviceLinkName(const uint8_t deviceId[6], char out[DEVICE_NAME_SIZE]);
// To tell which one it is: "Bedroom • 42AB", or "OSSM 42AB" without a name
#define DEVICE_FULL_NAME_SIZE 32
void deviceLinkFullName(const uint8_t deviceId[6], const char *own, char out[DEVICE_FULL_NAME_SIZE]);

// False unless it is a status of version 1. Accepts a longer one.
bool deviceLinkDecodeStatus(const uint8_t *data, int len, DeviceStatus *out);
