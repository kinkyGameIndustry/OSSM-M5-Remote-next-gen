#include "ossm_name.h"

#include <string.h>

void OssmName::fail(NameError error) {
  step_ = NameStep::Failed;
  error_ = error;
}

void OssmName::start(const char *name, uint32_t now) {
  while (*name == ' ') name++;
  size_t len = strlen(name);
  while (len > 0 && name[len - 1] == ' ') len--;
  if (len > DEVICE_OWN_NAME_MAX) return fail(NameError::Refused);
  memset(name_, 0, sizeof(name_));
  memcpy(name_, name, len);
  if (!deviceLinkNameValid(name_)) return fail(NameError::Refused);
  step_ = NameStep::Busy;
  error_ = NameError::None;
  tries_ = 0;
  counter_ = 0;
  sentAt_ = now;
}

void OssmName::update(const EspNowDevice &device, uint32_t now) {
  if (step_ != NameStep::Busy) return;
  if (supported(device)) {
    // What it says it is called is what counts
    if (tries_ > 0 && !strcmp(device.status.name, name_)) {
      step_ = NameStep::Done;
      return;
    }
    // Its answer is about the last command: not when another one came after it
    if (counter_ != 0 && device.generation == generation_ && device.status.ack == counter_ &&
        device.status.result != CommandResult::Ok) {
      return fail(device.status.result == CommandResult::NotPaired ? NameError::Locked : NameError::Refused);
    }
  }
  if (tries_ > 0 && now - sentAt_ < OSSM_NAME_RETRY_MS) return;
  if (tries_ >= OSSM_NAME_TRIES) return fail(NameError::NoAnswer);
  tries_++;
  sentAt_ = now;
  generation_ = device.generation;
  counter_ = supported(device) ? send_(name_, device.generation, now) : 0;
}

const char *ossmNameErrorText(NameError error) {
  switch (error) {
    case NameError::NoAnswer: return "The OSSM does not answer. Try again.";
    case NameError::Locked: return "Switch the OSSM off and on, save again.";
    case NameError::Refused: return "The OSSM did not take this name.";
    default: return "";
  }
}
