#pragma once

// The remote's ESP-NOW link to the OSSM: searching, pairing, heartbeats, the
// OSSM's on/off state and its limits, losing and finding it again.
//
// No Arduino or ESP-IDF calls here: the radio is reached through EspNowRadio,
// so test/ runs this state machine on a computer. Receiving runs in the WiFi
// task, everything else in the UI loop and the heartbeat task.

#include <stddef.h>
#include <stdint.h>

#include "m5_protocol.h"

struct EspNowRadio {
  // Send to a peer (or the broadcast address); true if queued
  bool (*send)(const uint8_t mac[6], const uint8_t *data, size_t len);
  // Change the one peer: from `from` to `to`
  bool (*replacePeer)(const uint8_t from[6], const uint8_t to[6]);
};

// How long without a message from the OSSM until it counts as gone (it sends
// a heartbeat every 5 s)
#define ESPNOW_LINK_TIMEOUT_MS 12000
#define ESPNOW_HEARTBEAT_INTERVAL_MS 5000

void espNowLinkBegin(const EspNowRadio &radio);

// A packet arrived (WiFi task)
void espNowLinkReceive(const uint8_t mac[6], const uint8_t *data, int len, uint32_t nowMs);

// Every ESPNOW_HEARTBEAT_INTERVAL_MS (heartbeat task): a heartbeat to the
// OSSM, or while there is none a broadcast that finds one
void espNowLinkHeartbeat();

// Search now (the Connect button)
void espNowLinkSearch();

// Send a command to the OSSM. False while not paired or if it was not queued.
bool espNowLinkSend(int32_t command, float value);

bool espNowLinkPaired();
// Paired and heard from within ESPNOW_LINK_TIMEOUT_MS
bool espNowLinkConnected(uint32_t nowMs);

// True once each time the OSSM is found or comes back after it was gone:
// then the remote sends its settings again, as the OSSM may have restarted.
// Call from the UI loop; also notices a lost link.
bool espNowLinkTakeConnected(uint32_t nowMs);

// The OSSM's on/off state from its acks; off after the link was lost
bool espNowLinkOssmOn();

// The OSSM's limits from its heartbeats; 0 while unknown
float espNowLinkMaxSpeed();
float espNowLinkTravel();

// The limits in the packet the remote paired on (what remote 2.2.0 used); 0
// while not paired
float espNowLinkPairingSpeed();
float espNowLinkPairingTravel();

// What the OSSM's heartbeats say about its firmware: ossm-rs sends them with
// command CMD_PATTERN_ENGINE, the original protocol has no such command
enum class EspNowHeartbeat : uint8_t {
  None,    // no heartbeat yet
  Plain,   // CMD_HEARTBEAT or anything else: OSSM-Stroke or an older ossm-rs
  OssmRs,  // CMD_PATTERN_ENGINE
};
EspNowHeartbeat espNowLinkHeartbeatKind();
