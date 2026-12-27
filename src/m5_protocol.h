#pragma once

// The ESP-NOW packet between the remote and the OSSM: one layout in both
// directions, 36 bytes, little endian, C layout. The OSSM side is
// ossm-m5-remote/src/protocol.rs in the ossm-rs firmware (M5Packet).
// No Arduino code here, so test/ checks it on a computer.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define OSSM_ID 1  // target of packets for the OSSM
#define M5_ID 99   // target of packets for the remote

// Commands (esp_command). The OSSM ignores the ones it does not support.
enum M5Command : int32_t {
  CMD_CONN = 0,
  CMD_SPEED = 1,      // mm/s
  CMD_DEPTH = 2,      // mm
  CMD_STROKE = 3,     // mm
  CMD_SENSATION = 4,  // -100..100
  CMD_PATTERN = 5,    // index on the original 8-pattern list
  CMD_TORQUE_F = 6,   // not supported by ossm-rs
  CMD_TORQUE_R = 7,   // not supported by ossm-rs
  CMD_OFF = 10,
  CMD_ON = 11,
  CMD_SETUP_D_I = 12,    // not supported by ossm-rs
  CMD_SETUP_D_I_F = 13,  // not supported by ossm-rs
  CMD_REBOOT = 14,       // not supported by ossm-rs
  CMD_CUM_SPEED = 20,
  CMD_CUM_TIME = 21,
  CMD_CUM_SIZE = 22,
  CMD_CUM_ACCEL = 23,
  CMD_PATTERN_ENGINE = 30,  // index on the OSSM's own pattern list
  CMD_CONNECT = 88,
  CMD_HEARTBEAT = 99,
};

typedef struct struct_message {
  float esp_speed;      // from the OSSM: its max speed (mm/s)
  float esp_depth;      // from the OSSM: its usable travel (mm)
  float esp_stroke;
  float esp_sensation;
  float esp_pattern;    // from the OSSM: its pattern on the original list
  bool esp_rstate;
  bool esp_connected;
  bool esp_heartbeat;
  bool esp_padding;     // explicit: the OSSM only accepts 0 or 1 here
  int32_t esp_command;
  float esp_value;
  int32_t esp_target;
} struct_message;

static_assert(sizeof(struct_message) == 36, "ESP-NOW packet must be 36 bytes");
static_assert(offsetof(struct_message, esp_rstate) == 20, "packet layout");
static_assert(offsetof(struct_message, esp_command) == 24, "packet layout");
static_assert(offsetof(struct_message, esp_value) == 28, "packet layout");
static_assert(offsetof(struct_message, esp_target) == 32, "packet layout");

// A command for the OSSM, as SendCommand sends it
static inline struct_message m5CommandPacket(int32_t command, float value, int32_t target = OSSM_ID) {
  struct_message packet;
  memset(&packet, 0, sizeof(packet));
  packet.esp_connected = true;
  packet.esp_command = command;
  packet.esp_value = value;
  packet.esp_target = target;
  return packet;
}

// The remote's heartbeat (every 5 s), also how it searches for an OSSM
static inline struct_message m5HeartbeatPacket() {
  struct_message packet = m5CommandPacket(CMD_HEARTBEAT, 0.0f);
  packet.esp_heartbeat = true;
  return packet;
}

// The same, and an OSSM that knows this remote already answers at once
static inline struct_message m5SearchPacket() {
  struct_message packet = m5HeartbeatPacket();
  packet.esp_value = 1.0f;
  return packet;
}

// A received packet; false unless it is exactly one packet
static inline bool m5Decode(const uint8_t *data, int len, struct_message *out) {
  if (data == nullptr || len != (int)sizeof(struct_message)) return false;
  memcpy(out, data, sizeof(struct_message));
  return true;
}
