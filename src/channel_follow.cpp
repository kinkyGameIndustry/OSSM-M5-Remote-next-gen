#include "channel_follow.h"

static const int CHANNELS = 13;
// The OSSM answers within a few ms; tuning takes a few more
static const uint32_t DWELL_MS = 120;
// On channel 1 between searches: older firmware only reports every 5 s
static const uint32_t LINGER_MS = 6000;
static const uint32_t PROBE_MS = 1000;
// Without an answer for this long it is looked for. It reports every second
// with the device link, else every 5 s.
static const uint32_t LOST_LINK_MS = 6000;
static const uint32_t LOST_MS = 12000;
static const uint32_t JOIN_TIMEOUT_MS = 15000;
static const int SEARCH_ROUNDS = 2;

// On the home WiFi without hearing the OSSM: looking for it interrupts the WiFi
static uint32_t sweepPause(int sweeps) {
  static const uint32_t PAUSES[] = {15000, 30000, 60000, 120000, 300000};
  return PAUSES[sweeps < 4 ? sweeps : 4];
}

static bool due(uint32_t now, uint32_t at) { return (int32_t)(now - at) >= 0; }

// The `step`-th channel to try: where it was, the usual ones, then the rest
static uint8_t channelAt(int step, uint8_t last) {
  const uint8_t first[] = {last, 1, 6, 11};
  int count = 0;
  bool used[CHANNELS + 1] = {};
  for (uint8_t channel : first) {
    if (channel < 1 || channel > CHANNELS || used[channel]) continue;
    used[channel] = true;
    if (count++ == step) return channel;
  }
  for (uint8_t channel = 1; channel <= CHANNELS; channel++) {
    if (!used[channel] && count++ == step) return channel;
  }
  return 1;
}

void ChannelFollow::tune(uint8_t channel, uint32_t dwell, uint32_t now) {
  channel_ = channel;
  tunedAt_ = probedAt_ = now;
  dwell_ = dwell;
  radio_.tune(channel);
  radio_.probe();
}

void ChannelFollow::startSearch(int rounds, uint32_t now) {
  if (state_ == Follow::Joining || state_ == Follow::Home) radio_.leave();
  state_ = Follow::Search;
  heard_ = false;
  step_ = 0;
  rounds_ = rounds;
  tune(channelAt(0, last_), DWELL_MS, now);
}

void ChannelFollow::settle(uint8_t channel, uint32_t now) {
  state_ = Follow::Settled;
  last_ = channel;
  heard_ = true;
  heardAt_ = now;
  sweeps_ = 0;
  lingered_ = false;
  if (channel != channel_) tune(channel, 0, now);
}

void ChannelFollow::join(uint8_t channel, uint32_t now) {
  state_ = Follow::Joining;
  joining_ = channel;
  joinStarted_ = now;
  noAccessPoint_ = false;
  radio_.join(channel);
}

void ChannelFollow::begin(uint8_t last, uint32_t now) {
  last_ = last;
  startSearch(SEARCH_ROUNDS, now);
}

void ChannelFollow::search(uint32_t now) {
  if (state_ == Follow::Pinned || state_ == Follow::Parked) return;
  if (state_ == Follow::Home) last_ = homeChannel_;
  joinSoon();
  sweeps_ = 0;
  lingered_ = false;
  startSearch(SEARCH_ROUNDS, now);
}

void ChannelFollow::pin(uint8_t channel, uint32_t now) {
  if (state_ == Follow::Joining || state_ == Follow::Home) radio_.leave();
  state_ = Follow::Pinned;
  tune(channel, 0, now);
}

void ChannelFollow::park() {
  if (state_ == Follow::Home) last_ = homeChannel_;
  if (state_ == Follow::Joining) radio_.leave();
  state_ = Follow::Parked;
}

void ChannelFollow::release(uint32_t now) {
  if (state_ != Follow::Pinned && state_ != Follow::Parked) return;
  joinSoon();
  sweeps_ = 0;
  lingered_ = false;
  // Also off a network that was tested, or that the setup page kept
  radio_.leave();
  startSearch(SEARCH_ROUNDS, now);
}

void ChannelFollow::nextChannel(const FollowInput &in, uint32_t now) {
  if (++step_ >= CHANNELS) {
    step_ = 0;
    if (--rounds_ <= 0) {
      // Not there. Older firmware does not answer that fast, and an OSSM that
      // is on the home WiFi is likely on the channel the remote gets there.
      if (in.wanted && !(joinFailures_ > 0 && !lingered_)) {
        lingered_ = false;
        join(0, now);
        return;
      }
      if (dwell_ != LINGER_MS) {
        lingered_ = true;
        step_ = CHANNELS;  // after this a new search
        rounds_ = 1;
        tune(FOLLOW_DIRECT_CHANNEL, LINGER_MS, now);
        return;
      }
      rounds_ = SEARCH_ROUNDS;
    }
  }
  tune(channelAt(step_, last_), DWELL_MS, now);
}

void ChannelFollow::update(const FollowInput &in, uint32_t now) {
  const bool fresh = in.messages != messages_;
  messages_ = in.messages;
  if (fresh) {
    heardAt_ = now;
    heard_ = true;
  } else if (heard_ && now - heardAt_ >= (in.link ? LOST_LINK_MS : LOST_MS)) {
    heard_ = false;
    sweepAt_ = now;
  }
  const uint8_t said = in.known && in.wifiFields ? in.channel : 0;

  switch (state_) {
    case Follow::Parked: return;

    case Follow::Pinned:
      if (fresh) last_ = channel_;
      if (now - probedAt_ >= PROBE_MS && now - heardAt_ >= PROBE_MS) {
        probedAt_ = now;
        radio_.probe();
      }
      return;

    case Follow::Search:
      if (in.anyway && in.wanted && joinFailures_ == 0) {
        join(0, now);
        return;
      }
      if (fresh) {
        settle(channel_, now);
        return;
      }
      if (now - tunedAt_ >= dwell_) {
        nextChannel(in, now);
        return;
      }
      if (now - probedAt_ >= PROBE_MS) {
        probedAt_ = now;
        radio_.probe();
      }
      return;

    case Follow::Settled: {
      // A neighbouring channel can be heard too
      if (fresh && said != 0 && said != channel_) {
        settle(said, now);
        return;
      }
      if (!heard_) {
        startSearch(SEARCH_ROUNDS, now);
        return;
      }
      // Ask before it counts as gone
      if (now - heardAt_ >= 2 * PROBE_MS && now - probedAt_ >= PROBE_MS) {
        probedAt_ = now;
        radio_.probe();
      }
      if (!in.wanted || in.moving || !due(now, joinAt_)) return;
      // Heard here, but it says it is on a neighbouring channel: its next
      // message settles that. Joining here would find no access point.
      if (said != 0 && said != channel_ && !in.anyway) return;
      if (in.anyway) join(0, now);
      // Without these fields it may be on the home WiFi: only its channel tells
      else if (in.link ? in.known && (!in.wifiFields || in.sameNetwork) : true) join(channel_, now);
      return;
    }

    case Follow::Joining:
      if (!in.wanted) {
        startSearch(SEARCH_ROUNDS, now);
        return;
      }
      if (in.joined) {
        state_ = Follow::Home;
        homeChannel_ = in.joinedChannel;
        joinFailures_ = 0;
        noAccessPoint_ = false;
        sweepAt_ = now + sweepPause(sweeps_);
        radio_.probe();
        return;
      }
      if (!in.joinFailed && now - joinStarted_ < JOIN_TIMEOUT_MS) return;
      joinFailures_++;
      joinAt_ = now + (joinFailures_ == 1 ? 30000 : 120000);
      radio_.leave();
      if (joining_ == 0) {
        startSearch(SEARCH_ROUNDS, now);
        return;
      }
      noAccessPoint_ = in.joinFailed;
      state_ = Follow::Settled;
      tune(channel_, 0, now);
      return;

    case Follow::Home: {
      if (!in.wanted) {
        last_ = homeChannel_;
        startSearch(SEARCH_ROUNDS, now);
        return;
      }
      if (!in.joined) {
        // The access point is gone. The OSSM may still be there, or on its way
        // to channel 1.
        joinAt_ = now + 5000;
        if (heard_) {
          radio_.leave();
          state_ = Follow::Settled;
          last_ = homeChannel_;
          tune(homeChannel_, 0, now);
        } else {
          last_ = homeChannel_;
          startSearch(SEARCH_ROUNDS, now);
        }
        return;
      }
      homeChannel_ = in.joinedChannel;
      if (in.anyway || in.stay) return;
      if (fresh && said != 0 && said != homeChannel_ && !in.moving) {
        // Heard from a neighbouring channel: better on its own
        radio_.leave();
        joinSoon();
        settle(said, now);
        return;
      }
      if (heard_) {
        sweeps_ = 0;
        return;
      }
      if (!due(now, sweepAt_)) return;
      last_ = homeChannel_;
      sweeps_++;
      startSearch(1, now);
      return;
    }
  }
}
