#pragma once

// What the remote shows of an OSSM with the device link (espnow_link.h), kept
// apart: the connection, what the machine does, and who operates it. Also what
// the Start/Stop button does.
// No Arduino or LVGL code here, so test/ checks it on a computer.

#include <stdint.h>

#include "espnow_link.h"

enum class Connection : uint8_t { Direct, HomeWifi, Reconnecting, Offline };

// `heard`: anything from the OSSM lately (espNowLinkConnected)
Connection machineConnection(const EspNowDevice &device, bool heard, bool homeWifi);
const char *connectionText(Connection connection);

// Unknown without a recent status
MachineState machineState(const EspNowDevice &device);
const char *machineStateText(MachineState state);
uint32_t machineStateColor(MachineState state);  // 0xRRGGBB, for white text on it
// A few words; "" without a fault
const char *machineFaultText(MachineFault fault);

// "" while the state is unknown
const char *machineOperatorText(const EspNowDevice &device);

// Someone else operates it, and this OSSM lets nobody in between: this remote
// asks its user and takes over first. False for older OSSMs, where a start or
// setting of this remote just counts.
bool machineHeldByOther(const EspNowDevice &device);

// Whether the firmware of the two fits: one short line for the user
const char *machineFitText(const EspNowDevice &device);

// Taking over from who operates (DEVICE_CMD_TAKE_OVER): what became of it
#define TAKE_OVER_WAIT_MS 5000
class TakeOver {
 public:
  enum class Result : uint8_t { None, Done, Refused, NoAnswer };
  // It was sent, with this counter (espNowLinkCommand; 0: not sent)
  void sent(uint32_t counter, uint32_t generation, uint32_t nowMs);
  bool waiting() const { return waiting_; }
  void cancel() { waiting_ = false; }  // STOP was pressed
  // Every loop. Anything but None only once.
  Result update(const EspNowDevice &device, uint32_t nowMs);

 private:
  bool waiting_ = false;
  uint32_t counter_ = 0, generation_ = 0, since_ = 0;
};

// How long the button must have said Start before a press starts. A press is
// reported a moment later, and a second press on Stop must not start again.
#define START_SHOWN_MS 1000
// After a start was sent the button says Stop, also while the status still
// says the machine stands still: that status may be late or lost.
#define START_PENDING_MS 3000

class StartStopButton {
 public:
  // Every loop
  void update(const EspNowDevice &device, uint32_t nowMs);
  // What the button says: Start, or else Stop
  bool saysStart() const { return start_; }
  // What a press does now: start, or else stop
  bool pressStarts(uint32_t nowMs) const;
  // CMD_ON was sent, with this counter (espNowLinkCommand)
  void started(uint32_t counter, uint32_t nowMs);

 private:
  bool start_ = false;
  uint32_t since_ = 0;
  uint32_t pending_ = 0;  // counter of a start that is not seen yet, 0 for none
  uint32_t pendingSince_ = 0;
};
