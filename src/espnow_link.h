#pragma once

// The remote's ESP-NOW link to the OSSM: searching, pairing, heartbeats, the
// OSSM's on/off state and its limits, losing and finding it again.
//
// No Arduino or ESP-IDF calls here: the radio is reached through EspNowRadio,
// so test/ runs this state machine on a computer. Receiving runs in the WiFi
// task, everything else in the UI loop and the heartbeat task.
//
// An OSSM whose heartbeat has command 30 and value 1 also knows the device
// link (device_link.h, docs/device-link.md in the ossm-rs repository): a
// session with ordered commands, and a status that says what the machine
// really does. Such a machine gets no 36-byte commands any more, only
// heartbeats. All others are used as before and never get the new frames.

#include <stddef.h>
#include <stdint.h>

#include "device_link.h"
#include "m5_protocol.h"

struct EspNowRadio {
  // Send to a peer (or the broadcast address); true if queued
  bool (*send)(const uint8_t mac[6], const uint8_t *data, size_t len);
  // Allow sending to `to`, and no longer to `from` (unless that is the
  // broadcast address). Either may be allowed already.
  bool (*replacePeer)(const uint8_t from[6], const uint8_t to[6]);
  // A random number, for the nonce of a hello
  uint32_t (*random)();
  // The first 16 bytes of HMAC-SHA256 with the OSSM's access key. False
  // without that key.
  bool (*prove)(const uint8_t *data, size_t len, uint8_t out[DEVICE_PROOF_SIZE]) = nullptr;
};

// How long without a message from the OSSM until it counts as gone (it sends
// a heartbeat every 5 s)
#define ESPNOW_LINK_TIMEOUT_MS 12000
#define ESPNOW_HEARTBEAT_INTERVAL_MS 5000

// Device link: a status older than this says nothing about now
#define DEVICE_STATUS_TIMEOUT_MS 3000
#define DEVICE_HELLO_INTERVAL_MS 1000
// Off is repeated until the machine confirms it
#define DEVICE_STOP_REPEAT_MS 200
#define DEVICE_STOP_WARNING_MS 2000
#define DEVICE_STOP_GIVE_UP_MS 10000
// How often to call espNowLinkTick
#define ESPNOW_TICK_MS 50

void espNowLinkBegin(const EspNowRadio &radio);

// A packet arrived (WiFi task)
void espNowLinkReceive(const uint8_t mac[6], const uint8_t *data, int len, uint32_t nowMs);

// Every ESPNOW_HEARTBEAT_INTERVAL_MS (heartbeat task): a heartbeat to the
// OSSM, or while there is none a broadcast that finds one
void espNowLinkHeartbeat();

// Every ESPNOW_TICK_MS (heartbeat task): the device link's hellos, noticing
// that its statuses stopped, and repeating Off
void espNowLinkTick(uint32_t nowMs);

// Search now (the Connect button)
void espNowLinkSearch();

// Asks for an answer at once, on the channel the radio is on now
void espNowLinkProbe(uint32_t nowMs);
// One more with everything heard from the OSSM
uint32_t espNowLinkMessages();

// ---- Which OSSM ----

// Only this one is paired with (its address is its device ID); null: the first
// that answers. Before anything was heard.
void espNowLinkExpect(const uint8_t *mac);
// The one it is paired with, or waits for. False: none yet.
bool espNowLinkIdentity(uint8_t mac[6]);
// Every OSSM that answered lately, also others than that one
#define ESPNOW_CANDIDATES 6
#define ESPNOW_CANDIDATE_MS 60000
struct EspNowCandidate {
  uint8_t mac[6];
  uint32_t heardAt;
};
int espNowLinkCandidates(EspNowCandidate out[ESPNOW_CANDIDATES], uint32_t nowMs);
// Asks all of them on this channel
void espNowLinkSearchAll();
// Goes on with this one, or (null) with the first that answers. UI loop only.
void espNowLinkPair(const uint8_t *mac);

// Send a 36-byte command to the OSSM. False while not paired or if it was not
// queued. With the device link only CMD_OFF, as espNowLinkStop; use
// espNowLinkCommand for the rest.
bool espNowLinkSend(int32_t command, float value);

bool espNowLinkPaired();
// Paired and heard from within ESPNOW_LINK_TIMEOUT_MS
bool espNowLinkConnected(uint32_t nowMs);

// True once each time the OSSM is found or comes back after it was gone.
// Call from the UI loop; also notices a lost link.
bool espNowLinkTakeConnected(uint32_t nowMs);

// True once after that, as soon as a heartbeat says it has no device link:
// then the remote sends its settings again, as the OSSM may have restarted.
// Never with the device link. Call after espNowLinkTakeConnected.
bool espNowLinkTakeResync();

// The OSSM's on/off state from its acks; off after the link was lost
bool espNowLinkOssmOn();
// It stopped by itself, which its acks do not tell
void espNowLinkOssmStopped();
// The OSSM runs, as far as known: with the device link its last status, as long
// as it is heard from at all; else its acks
bool espNowLinkRunning(uint32_t nowMs);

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

// ---- The device link ----

struct EspNowDevice {
  // The OSSM announced the device link; else nothing below means anything
  bool link;
  // In a session with a recent status. False: the machine's state is unknown
  // and commands are dropped.
  bool known;
  // One more with every new session: the settings are to be taken over again
  uint32_t generation;
  DeviceStatus status;  // only while `known`
  bool stopping;          // Off sent, not confirmed yet
  bool stopNotConfirmed;  // ... for too long: warn
};

EspNowDevice espNowLinkDevice(uint32_t nowMs);

// Sends a command in the session with that `generation`. Its counter, or 0 if
// it was dropped: no session, another one by now, no recent status, or not
// queued. Never kept for later. CMD_ON and DEVICE_CMD_TAKE_OVER are refused while a stop is pending.
// The DEVICE_CMD_... for the WiFi and the apps get a proof when this remote has the key.
uint32_t espNowLinkCommand(int32_t command, float value, uint32_t generation, uint32_t nowMs);

// The same for a name for the OSSM (DEVICE_CMD_RENAME); "" takes it away. Also 0
// for a name it would not take.
uint32_t espNowLinkRename(const char *name, uint32_t generation, uint32_t nowMs);

// What the OSSM told about apps in this session, in the order it came; false
// when there is nothing more. Not checked yet, see app_access.cpp.
bool espNowLinkTakeNote(uint8_t note[DEVICE_NOTE_SIZE]);

// Stop: sends Off at once, with or without a session, and repeats it until the
// machine confirms it (espNowLinkTick). Without the device link one CMD_OFF.
void espNowLinkStop(uint32_t nowMs);
