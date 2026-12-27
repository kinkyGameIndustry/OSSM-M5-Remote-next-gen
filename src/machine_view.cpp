#include "machine_view.h"

Connection machineConnection(const EspNowDevice &device, bool heard, bool homeWifi) {
  if (!heard) return Connection::Offline;
  if (!device.known) return Connection::Reconnecting;
  return homeWifi ? Connection::HomeWifi : Connection::Direct;
}

const char *connectionText(Connection connection) {
  switch (connection) {
    case Connection::Direct: return "Direct";
    case Connection::HomeWifi: return "Home WiFi";
    case Connection::Reconnecting: return "Reconnecting";
    default: return "Offline";
  }
}

MachineState machineState(const EspNowDevice &device) {
  return device.link && device.known ? device.status.state : MachineState::Unknown;
}

const char *machineStateText(MachineState state) {
  switch (state) {
    case MachineState::Ready: return "Ready";
    case MachineState::Homing: return "Homing";
    case MachineState::Active: return "Active";
    case MachineState::Paused: return "Paused";
    case MachineState::Fault: return "Fault";
    default: return "Unknown";
  }
}

uint32_t machineStateColor(MachineState state) {
  switch (state) {
    case MachineState::Ready: return 0x1f7a45;
    case MachineState::Homing: return 0x2563a8;
    case MachineState::Active: return 0xb34700;
    case MachineState::Paused: return 0x7a6200;
    case MachineState::Fault: return 0xc62828;
    default: return 0x5a5a5a;
  }
}

const char *machineFaultText(MachineFault fault) {
  switch (fault) {
    case MachineFault::None: return "";
    case MachineFault::MotorUnresponsive: return "Motor silent";
    case MachineFault::MotorPowerCycle: return "Restart the motor";
    case MachineFault::BoardSetup: return "Board";
    case MachineFault::Tracking: return "Tracking";
    case MachineFault::HomingFailed: return "Homing failed";
    default: return "See the viewer";
  }
}

const char *machineOperatorText(const EspNowDevice &device) {
  if (!device.link || !device.known) return "";
  switch (device.status.op) {
    case MachineOperator::Free: return "Free";
    case MachineOperator::M5: return device.status.flags & DEVICE_FLAG_YOU ? "This remote" : "Other remote";
    case MachineOperator::Ble: return "Bluetooth";
    case MachineOperator::Viewer: return "Viewer";
    case MachineOperator::Ost: return "OST";
    default: return "App";
  }
}

bool machineHeldByOther(const EspNowDevice &device) {
  return device.link && device.known && (device.status.features & DEVICE_FEATURE_TAKE_OVER) &&
         device.status.op != MachineOperator::Free && !(device.status.flags & DEVICE_FLAG_YOU);
}

const char *machineFitText(const EspNowDevice &device) {
  if (!device.link) return "";
  if (!device.known) return "The OSSM does not answer.";
  if (device.status.features & ~DEVICE_FEATURES_NAMED) return "Works. The OSSM is newer: update the remote.";
  if (!(device.status.features & DEVICE_FEATURE_TAKE_OVER) || !(device.status.features & DEVICE_FEATURE_NAME)) return "Works. The remote is newer: update the OSSM.";
  return "The remote and the OSSM fit together.";
}

void TakeOver::sent(uint32_t counter, uint32_t generation, uint32_t nowMs) {
  waiting_ = true;
  counter_ = counter;
  generation_ = generation;
  since_ = nowMs;
}

TakeOver::Result TakeOver::update(const EspNowDevice &device, uint32_t nowMs) {
  if (!waiting_) return Result::None;
  Result result = Result::None;
  if (counter_ == 0 || (device.known && device.generation != generation_) || nowMs - since_ >= TAKE_OVER_WAIT_MS) {
    result = Result::NoAnswer;
  } else if (device.known && device.status.ack >= counter_) {
    result = device.status.flags & DEVICE_FLAG_YOU ? Result::Done : Result::Refused;
  }
  waiting_ = result == Result::None;
  return result;
}

void StartStopButton::update(const EspNowDevice &device, uint32_t nowMs) {
  MachineState state = machineState(device);
  bool canStart = state == MachineState::Ready || state == MachineState::Paused ||
                  // Starting homes again; the other faults need a restart
                  (state == MachineState::Fault && device.status.fault == MachineFault::HomingFailed &&
                   !(device.status.flags & DEVICE_FLAG_MOVING));
  if (pending_ != 0) {
    bool refused = device.known && device.status.ack >= pending_ && device.status.result != CommandResult::Ok;
    bool seen = state == MachineState::Active || state == MachineState::Homing;
    if (refused || seen || device.stopping || nowMs - pendingSince_ >= START_PENDING_MS) pending_ = 0;
  }
  bool start = !device.stopping && pending_ == 0 && canStart;
  if (start && !start_) since_ = nowMs;
  start_ = start;
}

void StartStopButton::started(uint32_t counter, uint32_t nowMs) {
  if (counter == 0) return;  // not sent
  pending_ = counter;
  pendingSince_ = nowMs;
  start_ = false;
}

bool StartStopButton::pressStarts(uint32_t nowMs) const {
  return start_ && nowMs - since_ >= START_SHOWN_MS;
}
