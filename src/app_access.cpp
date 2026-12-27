#include "app_access.h"

#include <stdio.h>
#include <string.h>

// The OSSM answers within a few milliseconds; a command can get lost
static const uint32_t REPEAT_MS = 400;
static const uint32_t GIVE_UP_MS = 5000;
// It tells twice a second about a window or a request
static const uint32_t SILENCE_MS = 4000;
// The list: one app after the other, then again
static const uint32_t TELL_MS = 250;
static const uint32_t TELL_AGAIN_MS = 3000;

void AppAccess::clear() {
  request_ = {};
  window_ = 0;
  refusal_ = AppEnd::None;
}

void AppAccess::finish(AppEnd end) {
  if (step_ != AppStep::Opening && step_ != AppStep::Open && step_ != AppStep::Asked) return;
  step_ = end == AppEnd::None ? AppStep::Done : AppStep::Ended;
  end_ = end;
}

void AppAccess::ask(int32_t command, uint32_t value, uint32_t now) {
  command_ = command;
  value_ = value;
  counter_ = 0;
  since_ = now;
  sentAt_ = now - REPEAT_MS;
}

void AppAccess::open(uint32_t now) {
  step_ = AppStep::Opening;
  end_ = refusal_ = AppEnd::None;
  name_[0] = '\0';
  notedAt_ = now;
  ask(DEVICE_CMD_PAIR_WINDOW, 1, now);
}

void AppAccess::close(uint32_t now) {
  const bool open = step_ == AppStep::Opening || step_ == AppStep::Open || step_ == AppStep::Asked;
  step_ = AppStep::Idle;
  end_ = AppEnd::None;
  // Not while the answer to it is on its way
  if (open && !request_.answering) {
    if (request_.ask == AppAsk::Pair) clear();
    ask(DEVICE_CMD_PAIR_WINDOW, 0, now);
  }
}

void AppAccess::answer(uint32_t number, bool allow, uint32_t now) {
  if (number == 0 || request_.number != number || request_.answering) return;
  request_.answering = true;
  refusal_ = AppEnd::None;
  ask(allow ? DEVICE_CMD_ALLOW : DEVICE_CMD_REFUSE, number, now);
}

void AppAccess::forget(uint32_t number, uint32_t now) {
  if (number == 0) return;
  ask(DEVICE_CMD_FORGET_APP, number, now);
}

void AppAccess::answered(CommandResult result, uint32_t now) {
  const int32_t command = command_;
  command_ = 0;
  const AppEnd why = result == CommandResult::NotPaired ? AppEnd::NoKey
                     : result == CommandResult::Rejected || result == CommandResult::Fault ? AppEnd::Moving : AppEnd::NoAnswer;
  switch (command) {
    case DEVICE_CMD_PAIR_WINDOW:
      if (value_ == 0 || step_ != AppStep::Opening) return;
      if (result == CommandResult::Ok) {
        step_ = AppStep::Open;
        notedAt_ = now;
      } else {
        finish(why);
      }
      return;
    case DEVICE_CMD_ALLOW:
    case DEVICE_CMD_REFUSE:
      // What came of it is in the next note, also after Invalid: a repeated one,
      // or it was too late
      if (result == CommandResult::Ok || result == CommandResult::Invalid) return;
      request_.answering = false;
      refusal_ = why;
      return;
    case DEVICE_CMD_FORGET_APP:
      // Read the list again; Invalid: it was gone already
      place_ = 0;
      toldAt_ = now - TELL_AGAIN_MS;
      return;
    default: return;
  }
}

bool AppAccess::verified(const uint8_t note[DEVICE_NOTE_SIZE], const uint8_t deviceId[6]) {
  uint8_t data[DEVICE_NOTE_DATA_SIZE], proof[DEVICE_PROOF_SIZE];
  deviceLinkNoteData(deviceId, note, data);
  if (!host_.prove(data, sizeof(data), proof)) return false;
  uint8_t other = 0;
  for (int i = 0; i < DEVICE_PROOF_SIZE; i++) other |= proof[i] ^ note[DEVICE_NOTE_SIZE - DEVICE_PROOF_SIZE + i];
  return other == 0;
}

void AppAccess::receive(const uint8_t frame[DEVICE_NOTE_SIZE], const EspNowDevice &device, uint32_t now) {
  DeviceNote note;
  if (!device.known || !deviceLinkDecodeNote(frame, DEVICE_NOTE_SIZE, &note) || note.session != device.status.session) return;
  if (note.session == session_ && (int32_t)(note.seq - seq_) <= 0) return;
  if (!verified(frame, device.status.deviceId)) return;
  session_ = note.session;
  seq_ = note.seq;

  if (note.app) {
    count_ = note.count < APPS_MAX ? note.count : APPS_MAX;
    if (note.place < count_) {
      AppEntry &app = apps_[note.place];
      app.number = note.number;
      memcpy(app.name, note.name, sizeof(app.name));
      app.connected = note.connected;
      app.mayControl = note.mayControl;
      app.minutes = note.minutes;
    }
    if (note.place != place_) return;
    if (++place_ >= count_) {
      place_ = 0;
      listed_ = true;
      toldAt_ = now;
    } else {
      toldAt_ = now - TELL_AGAIN_MS;  // the next one at once
    }
    return;
  }

  notedAt_ = now;
  window_ = note.window;
  if (note.number != 0) {
    if (note.number != request_.number) {
      refusal_ = AppEnd::None;
      request_.answering = false;
      if (command_ == DEVICE_CMD_ALLOW || command_ == DEVICE_CMD_REFUSE) command_ = 0;
    }
    request_.number = note.number;
    request_.ask = note.ask;
    request_.code = note.code;
    request_.seconds = note.seconds;
    memcpy(request_.name, note.name, sizeof(request_.name));
    if (note.ask == AppAsk::Pair && (step_ == AppStep::Opening || step_ == AppStep::Open || step_ == AppStep::Asked)) {
      step_ = AppStep::Asked;
      memcpy(name_, note.name, sizeof(name_));
    }
    return;
  }
  const bool pairing = request_.number != 0 && request_.ask == AppAsk::Pair;
  if (request_.number != 0) {
    request_ = {};
    refusal_ = AppEnd::None;
    if (command_ == DEVICE_CMD_ALLOW || command_ == DEVICE_CMD_REFUSE) command_ = 0;
  }
  // Still open: nothing was asked yet
  if (note.window != 0) {
    if (step_ == AppStep::Opening && command_ == 0) step_ = AppStep::Open;
    return;
  }
  // Opening: a note from before
  if (step_ != AppStep::Open && step_ != AppStep::Asked) return;
  switch (note.last) {
    case AppOutcome::Allowed: finish(AppEnd::None); return;
    case AppOutcome::Refused: finish(AppEnd::Refused); return;
    case AppOutcome::Expired: finish(AppEnd::Expired); return;
    case AppOutcome::GaveUp: finish(AppEnd::GaveUp); return;
    default: finish(pairing || step_ == AppStep::Asked ? AppEnd::GaveUp : AppEnd::NoApp); return;
  }
}

void AppAccess::update(const EspNowDevice &device, uint32_t now) {
  if (!device.known || device.status.session != session_) {
    // Another session numbers its notes again; what it knew stays on the OSSM
    if (device.known) {
      session_ = device.status.session;
      seq_ = 0;
      place_ = 0;
      listed_ = false;
      count_ = 0;
      toldAt_ = now - TELL_AGAIN_MS;
    }
  }
  if (!supported(device)) {
    if (device.known) {
      clear();
      command_ = 0;
      finish(AppEnd::NoAnswer);
    }
  }
  // It tells no more: it is away, or it started again
  if (now - notedAt_ > SILENCE_MS) {
    if (request_.number != 0) request_ = {};
    window_ = 0;
    if (step_ == AppStep::Open || step_ == AppStep::Asked) finish(AppEnd::NoAnswer);
  }

  if (command_ != 0) {
    if (device.known && counter_ != 0 && device.generation == generation_ && device.status.ack == counter_) {
      answered(device.status.result, now);
    } else if (now - since_ >= GIVE_UP_MS) {
      const int32_t command = command_;
      command_ = 0;
      if (command == DEVICE_CMD_PAIR_WINDOW && step_ == AppStep::Opening) finish(AppEnd::NoAnswer);
      if (request_.answering && (command == DEVICE_CMD_ALLOW || command == DEVICE_CMD_REFUSE)) {
        request_.answering = false;
        refusal_ = AppEnd::NoAnswer;
      }
    } else if (device.known && now - sentAt_ >= REPEAT_MS) {
      sentAt_ = now;
      generation_ = device.generation;
      counter_ = host_.command(command_, (float)value_);
    }
    return;
  }
  if (!shown_ || !supported(device)) return;
  if (now - toldAt_ < TELL_AGAIN_MS || now - sentAt_ < TELL_MS) return;
  sentAt_ = now;
  host_.command(DEVICE_CMD_TELL_APP, (float)place_);
}

void appCodeText(uint32_t code, char out[8]) {
  code %= 1000000;
  snprintf(out, 8, "%03u %03u", (unsigned)(code / 1000), (unsigned)(code % 1000));
}

void appSeenText(const AppEntry &app, char *out, size_t size) {
  if (app.connected) snprintf(out, size, app.mayControl ? "May control" : "Connected");
  else if (app.minutes == DEVICE_NEVER) snprintf(out, size, "Not seen yet");
  else if (app.minutes < 1) snprintf(out, size, "Just now");
  else if (app.minutes < 60) snprintf(out, size, "%u min ago", (unsigned)app.minutes);
  else if (app.minutes < 48 * 60) snprintf(out, size, "%u h ago", (unsigned)(app.minutes / 60));
  else snprintf(out, size, "%u days ago", (unsigned)(app.minutes / (24 * 60)));
}
