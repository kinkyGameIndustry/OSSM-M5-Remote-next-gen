#pragma once

// The first start: finding the OSSM, giving it a name, and one question about
// how it will be used. Only what that answer needs is set up after it. Nothing
// here is needed to work: leaving it at any moment means the direct connection.
// It goes on where it was after the power was off, and it can be done again
// from the settings.
//
// No Arduino code here: main.cpp carries out OnboardingHost, and test/ runs it
// on a computer.

#include <stdint.h>

// Stored: do not change the numbers
enum class SetupStep : uint8_t {
  Off = 0,
  Find = 1,
  Name = 2,
  Use = 3,
  Wifi = 4,
  Phone = 5,
  Ost = 6,
  Ready = 7,
};
enum class SetupUse : uint8_t { Remote = 0, Phone = 1, Streaming = 2 };

struct OnboardingHost {
  virtual ~OnboardingHost() = default;
  virtual void store(SetupStep step, SetupUse use) = 0;
  // Both on the home WiFi: with the stored network, or a new one from the phone
  virtual void wifi() = 0;
  // Without WiFi, when it is on now
  virtual void direct() = 0;
  virtual void streaming(bool on) = 0;
  virtual void connectOst() = 0;
};

struct OnboardingInput {
  bool found = false;    // the OSSM answers, and what it can do is known
  bool original = false; // it runs the original firmware, which has none of this
  bool canName = false;
  bool onWifi = false;   // the WiFi works, and what was said about it was read
  bool ostAdded = false; // an app got access just now, and that was read
};

// The welcome stays this long: long enough to read what is found
#define ONBOARDING_FOUND_MS 1500

class Onboarding {
 public:
  explicit Onboarding(OnboardingHost &host) : host_(host) {}

  // At switching on, with what was stored
  void resume(SetupStep step, SetupUse use, uint32_t now);
  void start(uint32_t now);  // also again
  void update(const OnboardingInput &in, uint32_t now);

  void next();  // the name is fine, the phone works, OST later...
  void use(SetupUse use);
  void withoutWifi();
  void back();
  void leave();  // later, or done

  bool active() const { return step_ != SetupStep::Off; }
  SetupStep step() const { return step_; }
  SetupUse chosen() const { return use_; }
  bool canGoBack() const { return step_ == SetupStep::Use ? canName_ : step_ >= SetupStep::Wifi && step_ != SetupStep::Ready; }

 private:
  void go(SetupStep step);

  OnboardingHost &host_;
  SetupStep step_ = SetupStep::Off;
  SetupUse use_ = SetupUse::Remote;
  bool canName_ = false;
  bool found_ = false;
  uint32_t since_ = 0;
};
