#pragma once

// Which radio channel the remote is on, and when it is on the home WiFi.
//
// ESP-NOW only works on the channel the OSSM is on, and a device on a WiFi
// network is tied to the channel of its access point. In a mesh one network
// has access points on several channels, so being on the same network is not
// enough. The OSSM comes first: the remote looks for it on every channel,
// stays with it, and joins the home WiFi only through an access point on that
// channel (docs/device-link.md in the ossm-rs repository, Finding The Channel).
//
// Only decisions here, no Arduino code, so test/ checks them on a computer:
// home_wifi.cpp carries them out.

#include <stdint.h>

#define FOLLOW_DIRECT_CHANNEL 1

struct FollowRadio {
  virtual ~FollowRadio() = default;
  // On this channel, without WiFi
  virtual void tune(uint8_t channel) = 0;
  // Off the network, and stops joining it
  virtual void leave() = 0;
  // Join the home WiFi through an access point on this channel; 0: any
  virtual void join(uint8_t channel) = 0;
  // Ask the OSSM for an answer
  virtual void probe() = 0;
};

struct FollowInput {
  bool wanted = false;      // home WiFi is chosen and set up
  bool joined = false;      // on it, with an address
  uint8_t joinedChannel = 0;
  bool joinFailed = false;  // the last `join` ended without success
  uint32_t messages = 0;    // from the OSSM, counts up
  bool link = false;        // it has the device link
  // From its last status
  bool known = false;
  bool wifiFields = false;  // it tells the three below
  uint8_t channel = 0;      // 0: it does not say
  bool sameNetwork = false; // it is on the remote's network
  // Do not leave the WiFi to look for the OSSM: it is used for something else
  bool stay = false;
  // Join the WiFi whatever the OSSM does (OSSM-Stroke, or an update)
  bool anyway = false;
  bool moving = false;      // the OSSM moves: nothing that may interrupt ESP-NOW
};

enum class Follow : uint8_t {
  Search,   // going over the channels
  Settled,  // on the OSSM's channel, without WiFi
  Joining,  // the home WiFi
  Home,     // on it
  Pinned,   // on the channel it was told to stay on
  Parked,   // something else uses the radio
};

class ChannelFollow {
 public:
  explicit ChannelFollow(FollowRadio &radio) : radio_(radio) {}

  // Starts looking; `last`: where the OSSM was before, 0 when unknown
  void begin(uint8_t last, uint32_t now);
  void update(const FollowInput &in, uint32_t now);

  // Looks again right now, also when it is busy joining
  void search(uint32_t now);
  void pin(uint8_t channel, uint32_t now);
  // The radio is used elsewhere: the setup network, or testing a network
  void park();
  // After pin() and park()
  void release(uint32_t now);
  // Another network, or the choice changed: no waiting for the next attempt
  void joinSoon() { joinAt_ = 0; joinFailures_ = 0; }

  Follow state() const { return state_; }
  // Where the OSSM was heard last, or is looked for
  uint8_t channel() const { return state_ == Follow::Home ? homeChannel_ : channel_; }
  // Heard lately
  bool heard() const { return heard_; }
  // The network has no access point here on the OSSM's channel
  bool noAccessPoint() const { return noAccessPoint_; }
  // Joining did not work the last time
  bool joinFailing() const { return joinFailures_ > 0; }

 private:
  void startSearch(int rounds, uint32_t now);
  void nextChannel(const FollowInput &in, uint32_t now);
  void tune(uint8_t channel, uint32_t dwell, uint32_t now);
  void settle(uint8_t channel, uint32_t now);
  void join(uint8_t channel, uint32_t now);

  FollowRadio &radio_;
  Follow state_ = Follow::Search;
  uint8_t channel_ = FOLLOW_DIRECT_CHANNEL;
  uint8_t last_ = 0;
  uint8_t homeChannel_ = 0;
  uint32_t messages_ = 0;
  uint32_t heardAt_ = 0;
  bool heard_ = false;
  // Search
  int step_ = 0;
  int rounds_ = 0;
  uint32_t tunedAt_ = 0;
  uint32_t dwell_ = 0;
  uint32_t probedAt_ = 0;
  bool lingered_ = false;
  // Joining
  uint8_t joining_ = 0;
  uint32_t joinStarted_ = 0;
  uint32_t joinAt_ = 0;
  int joinFailures_ = 0;
  bool noAccessPoint_ = false;
  // Home, without hearing the OSSM
  uint32_t sweepAt_ = 0;
  int sweeps_ = 0;
};
