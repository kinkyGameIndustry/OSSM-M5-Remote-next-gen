#include "machine_settings.h"

#include <initializer_list>

// Tenths to whole numbers, to the nearest
static int whole(int tenths) { return (tenths < 0 ? tenths - 5 : tenths + 5) / 10; }

static int clamp(int value, int low, int high) { return value < low ? low : value > high ? high : value; }

bool MachineSettings::follow(const EspNowDevice &device, uint32_t dragged, uint32_t nowMs) {
  known_ = device.link && device.known;
  blocked_ &= dragged;
  if (!known_) {
    blocked_ |= dragged;
    return false;
  }
  const DeviceStatus &status = device.status;
  bool fresh = device.generation != generation_;
  if (fresh) {
    generation_ = device.generation;
    blocked_ |= dragged;
    for (uint32_t &counter : pending_) counter = 0;
    kept_ = false;
  }
  // Down: never above what the OSSM allows
  maxSpeed_ = status.maxSpeed;
  travel_ = status.travel / 10;
  const int machine[MACHINE_SETTING_COUNT] = {
      clamp(whole(status.speed), 0, maxSpeed_),
      clamp(whole(status.depth), 0, travel_),
      clamp(whole(status.stroke), 0, travel_),
      clamp(whole(status.sensation), -100, 100),
      status.pattern,
  };
  for (int i = 0; i < MACHINE_SETTING_COUNT; i++) {
    if (dragged & ~blocked_ & (1u << i)) continue;
    if (kept_ && (i == (int)MachineSetting::Depth || i == (int)MachineSetting::Stroke)) continue;
    if (pending_[i] != 0 && status.ack < pending_[i] &&
        (int32_t)(nowMs - changedAt_[i]) < MACHINE_SETTING_CONFIRM_MS) {
      continue;
    }
    // Confirmed, but lower than asked: the OSSM keeps to a limit of its own
    if (pending_[i] != 0 && status.ack >= pending_[i] && i <= (int)MachineSetting::Stroke && machine[i] < value_[i]) {
      held_ = (MachineSetting)i;
      heldBy_ = SettingLimit::Ossm;
    }
    pending_[i] = 0;
    value_[i] = machine[i];
  }
  return fresh;
}

void MachineSettings::setCaps(int speedPercent, int depthPercent) {
  speedCap_ = clamp(speedPercent, 0, 100);
  depthCap_ = clamp(depthPercent, 0, 100);
}

void MachineSettings::setOssmLimits(int speedPercent, int depthPercent, int strokePercent) {
  ossm_[0] = speedPercent;
  ossm_[1] = depthPercent;
  ossm_[2] = strokePercent;
}

int MachineSettings::limitPercent(MachineSetting setting) const {
  if (setting > MachineSetting::Stroke) return 100;
  const int own = setting == MachineSetting::Speed ? speedCap_ : depthCap_;
  const int ossm = ossm_[(int)setting];
  return ossm >= 0 && ossm < own ? ossm : own;
}

SettingLimit MachineSettings::limitedBy(MachineSetting setting) const {
  const int percent = limitPercent(setting);
  if (percent >= 100) return SettingLimit::Machine;
  return ossm_[(int)setting] == percent ? SettingLimit::Ossm : SettingLimit::Own;
}

int MachineSettings::limit(MachineSetting setting) const {
  switch (setting) {
    case MachineSetting::Speed: return maxSpeed_ * limitPercent(setting) / 100;
    case MachineSetting::Depth:
    case MachineSetting::Stroke: return travel_ * limitPercent(setting) / 100;
    case MachineSetting::Sensation: return 100;
    default: return 255;
  }
}

bool MachineSettings::send(MachineSetting setting, int value, uint32_t nowMs) {
  static const int32_t COMMANDS[MACHINE_SETTING_COUNT] = {CMD_SPEED, CMD_DEPTH, CMD_STROKE, CMD_SENSATION,
                                                          CMD_PATTERN_ENGINE};
  const int i = (int)setting;
  uint32_t counter = send_(COMMANDS[i], (float)value, generation_, nowMs);
  if (counter == 0) return false;
  value_[i] = value;
  pending_[i] = counter;
  changedAt_[i] = nowMs;
  return true;
}

bool MachineSettings::set(MachineSetting setting, int value, uint32_t nowMs) {
  const int i = (int)setting;
  if (!known_ || (blocked_ & (1u << i))) return false;
  const int highest = limit(setting);
  if (highest <= 0) return false;  // the OSSM did not say
  value = clamp(value, setting == MachineSetting::Sensation ? -100 : 0, highest);
  if (value == value_[i]) return false;
  if (locked_) {
    refused_ = true;
    return false;
  }
  if (kept_ && (setting == MachineSetting::Depth || setting == MachineSetting::Stroke)) {
    value_[i] = value;
    return true;
  }
  return send(setting, value, nowMs);
}

bool MachineSettings::turn(MachineSetting setting, int steps, uint32_t nowMs) {
  // Above the user's limit, by another app: turning up must not make it drop
  if (steps > 0 && value(setting) >= limit(setting)) {
    if (setting <= MachineSetting::Stroke && known_ && limit(setting) > 0) {
      // Who operates it comes first
      if (locked_) refused_ = true;
      else hold(setting);
    }
    return false;
  }
  return steps != 0 && set(setting, value(setting) + steps, nowMs);
}

bool MachineSettings::lowerToLimits(uint32_t nowMs) {
  if (!known_ || locked_) return false;
  for (MachineSetting setting : {MachineSetting::Speed, MachineSetting::Depth, MachineSetting::Stroke}) {
    const int highest = limit(setting);
    if (value(setting) <= highest) continue;
    if (kept_ && setting != MachineSetting::Speed) value_[(int)setting] = highest;
    else if (!send(setting, highest, nowMs)) return false;
  }
  return true;
}

bool MachineSettings::restoreRange(uint32_t nowMs) {
  if (!kept_) return true;
  if (!known_ || locked_ || !send(MachineSetting::Depth, value(MachineSetting::Depth), nowMs) ||
      !send(MachineSetting::Stroke, value(MachineSetting::Stroke), nowMs)) {
    return false;
  }
  kept_ = false;
  return true;
}

bool MachineSettings::turnDepthAndStroke(int steps, uint32_t nowMs) {
  int before = value(MachineSetting::Depth);
  if (!turn(MachineSetting::Depth, steps, nowMs)) return false;
  int depth = value(MachineSetting::Depth);
  int stroke = value(MachineSetting::Stroke) + depth - before;
  if (stroke > depth) stroke = depth;
  set(MachineSetting::Stroke, stroke, nowMs);
  return true;
}
