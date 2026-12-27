#pragma once

// When the battery became full: once for every time it is charged.
//
// Two ways, whichever is first: the charger stopped by itself while still
// plugged in, or the gauge has shown 100% for a minute. The last bit of
// charging can take very long with a low current.
class BatteryFull {
 public:
  static const int MINUTE = 30, SURE = 5;  // readings, one every 2 seconds

  // Of every reading; true once, when it became full
  bool add(int level, bool charging, bool plugged) {
    plugged = plugged || charging;
    if (!plugged) {
      *this = BatteryFull();
      return false;
    }
    // Only after real charging: not when a full battery is plugged in
    if (charging && level >= 0 && level < 100) sawCharging = true;
    if (level < 90) full_ = false;
    at100 = level >= 100 ? at100 + 1 : 0;
    ended = !charging && level >= 95 ? ended + 1 : 0;
    bool now = at100 >= MINUTE || ended >= SURE;
    if (!now || full_) return false;
    full_ = true;
    bool tell = sawCharging;
    sawCharging = false;
    return tell;
  }

  bool full() const { return full_; }

 private:
  bool sawCharging = false, full_ = false;
  int at100 = 0, ended = 0;
};
