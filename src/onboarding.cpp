#include "onboarding.h"

void Onboarding::go(SetupStep step) {
  step_ = step;
  host_.store(step_, use_);
}

void Onboarding::resume(SetupStep step, SetupUse use, uint32_t now) {
  step_ = step > SetupStep::Ready ? SetupStep::Off : step;
  use_ = use > SetupUse::Streaming ? SetupUse::Remote : use;
  // Which OSSM it is and what it can do is to be found out again
  if (step_ == SetupStep::Name) step_ = SetupStep::Find;
  found_ = false;
  since_ = now;
}

void Onboarding::start(uint32_t now) {
  found_ = false;
  since_ = now;
  go(SetupStep::Find);
}

void Onboarding::update(const OnboardingInput &in, uint32_t now) {
  if (!active()) return;
  if (in.original) return leave();
  if (in.found) canName_ = in.canName;
  switch (step_) {
    case SetupStep::Find:
      if (!in.found) {
        found_ = false;
        return;
      }
      if (!found_) {
        found_ = true;
        since_ = now;
      }
      if (now - since_ >= ONBOARDING_FOUND_MS) go(canName_ ? SetupStep::Name : SetupStep::Use);
      return;
    case SetupStep::Name:
      // Another OSSM by now, without names
      if (in.found && !in.canName) go(SetupStep::Use);
      return;
    case SetupStep::Wifi:
      if (!in.onWifi) return;
      if (use_ == SetupUse::Streaming) {
        go(SetupStep::Ost);
        host_.streaming(true);
        host_.connectOst();
      } else {
        go(SetupStep::Phone);
      }
      return;
    case SetupStep::Ost:
      if (in.ostAdded) go(SetupStep::Ready);
      return;
    default: return;
  }
}

void Onboarding::next() {
  switch (step_) {
    case SetupStep::Name: go(SetupStep::Use); return;
    case SetupStep::Phone:
    case SetupStep::Ost: go(SetupStep::Ready); return;
    case SetupStep::Ready: leave(); return;
    default: return;
  }
}

void Onboarding::use(SetupUse use) {
  if (step_ != SetupStep::Use) return;
  use_ = use;
  if (use != SetupUse::Streaming) host_.streaming(false);
  if (use == SetupUse::Remote) {
    go(SetupStep::Ready);
    host_.direct();
  } else {
    go(SetupStep::Wifi);
    host_.wifi();
  }
}

void Onboarding::withoutWifi() {
  if (step_ != SetupStep::Wifi) return;
  use_ = SetupUse::Remote;
  go(SetupStep::Ready);
  host_.direct();
}

void Onboarding::back() {
  if (!canGoBack()) return;
  go(step_ == SetupStep::Use ? SetupStep::Name : SetupStep::Use);
}

void Onboarding::leave() { go(SetupStep::Off); }
