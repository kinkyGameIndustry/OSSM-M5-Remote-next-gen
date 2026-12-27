#pragma once

// The pattern and settings the remote shows and changes with the device link
// (espnow_link.h). The OSSM has them, the remote follows: a new session takes
// over all of them, later changes too, except a slider being dragged or a
// change of its own that the OSSM did not confirm yet. Following never sends.
//
// All values are whole numbers: what is shown is what is sent, so rounding on
// the way back does not make them drift.
// No Arduino code here, so test/ checks it on a computer.

#include <stdint.h>

#include "espnow_link.h"

enum class MachineSetting : uint8_t {
  Speed,      // mm/s
  Depth,      // mm
  Stroke,     // mm
  Sensation,  // -100..100
  Pattern,    // index on the OSSM's list
};
#define MACHINE_SETTING_COUNT 5
#define MACHINE_SETTING_BIT(setting) (1u << (uint8_t)(setting))

// What keeps speed, depth or stroke from going higher
enum class SettingLimit : uint8_t {
  None,
  Own,      // the user's limit on this remote, setCaps()
  Ossm,     // the safety limit in the OSSM, for every app and remote
  Machine,  // what the machine can do
};

// How long an own change is shown without the OSSM's confirmation
#define MACHINE_SETTING_CONFIRM_MS 1000

class MachineSettings {
 public:
  // espNowLinkCommand, or the test's
  using Send = uint32_t (*)(int32_t command, float value, uint32_t generation, uint32_t nowMs);
  explicit MachineSettings(Send send) : send_(send) {}

  // Every loop. `dragged`: MACHINE_SETTING_BIT of the sliders under a finger.
  // True on a new session: forget what the knobs did before.
  bool follow(const EspNowDevice &device, uint32_t dragged, uint32_t nowMs);

  // The machine's settings are known now. If not, the changes below do nothing.
  bool known() const { return known_; }

  // Change a setting and send it. False if nothing was sent: not known, no
  // change, or the slider was already dragged when the session began.
  bool set(MachineSetting setting, int value, uint32_t nowMs);
  bool turn(MachineSetting setting, int steps, uint32_t nowMs);
  // Depth; the stroke moves with it, so the shallowest point stays put
  bool turnDepthAndStroke(int steps, uint32_t nowMs);

  // Someone else operates the machine: nothing here changes or sends a setting
  void lock(bool locked) { locked_ = locked; }
  // True once after a change that was refused for that
  bool takeRefused() {
    const bool refused = refused_;
    refused_ = false;
    return refused;
  }

  // True once after a try to go above a limit: which setting, and what held it
  bool takeHeld(MachineSetting *setting, SettingLimit *by) {
    if (heldBy_ == SettingLimit::None) return false;
    *setting = held_;
    *by = heldBy_;
    heldBy_ = SettingLimit::None;
    return true;
  }
  // The same for a slider, that ends at the limit: call when it is let go there
  void hold(MachineSetting setting) {
    held_ = setting;
    heldBy_ = limitedBy(setting);
  }

  int value(MachineSetting setting) const { return value_[(uint8_t)setting]; }
  // Whole mm/s and mm; 0 while the OSSM did not say
  int maxSpeed() const { return maxSpeed_; }
  int travel() const { return travel_; }

  // The user's own limits on this remote, in percent of what the OSSM can do.
  // They limit what is set here. What another app set is shown as it is.
  void setCaps(int speedPercent, int depthPercent);
  // The safety limits in the OSSM, in percent; -1 while they are not known. It
  // keeps to them by itself: then only its answer tells that one was reached.
  void setOssmLimits(int speedPercent, int depthPercent, int strokePercent);
  // The limit in percent, and whose it is
  int limitPercent(MachineSetting setting) const;
  SettingLimit limitedBy(MachineSetting setting) const;
  // The highest value that can be set here
  int limit(MachineSetting setting) const;
  // Before a start: what is above the user's limits goes down to them. False if
  // that could not be sent.
  bool lowerToLimits(uint32_t nowMs);

  // Pulled out: the OSSM gets depth and stroke 0, but here they stay as they
  // are now, and changing them sends nothing until restoreRange().
  void keepRange() { kept_ = known_; }
  void dropRange() { kept_ = false; }
  bool keepsRange() const { return kept_; }
  // Sends the kept values. False if that failed: they are still kept.
  bool restoreRange(uint32_t nowMs);

 private:
  bool send(MachineSetting setting, int value, uint32_t nowMs);
  Send send_;
  bool known_ = false;
  bool locked_ = false, refused_ = false;
  uint32_t generation_ = 0;
  uint32_t blocked_ = 0;  // sliders to let go of first
  int value_[MACHINE_SETTING_COUNT] = {};
  // The last change of its own: its counter (0: confirmed) and when
  uint32_t pending_[MACHINE_SETTING_COUNT] = {};
  uint32_t changedAt_[MACHINE_SETTING_COUNT] = {};
  int maxSpeed_ = 0;
  int travel_ = 0;
  int speedCap_ = 100;
  int depthCap_ = 100;
  bool kept_ = false;
  int ossm_[3] = {-1, -1, -1};  // speed, depth, stroke
  MachineSetting held_ = MachineSetting::Speed;
  SettingLimit heldBy_ = SettingLimit::None;
};
