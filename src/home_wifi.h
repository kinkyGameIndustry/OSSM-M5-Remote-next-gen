#pragma once

// Optional: use the home WiFi, so an OSSM running ossm-rs with WiFi telemetry
// can be reached on your network (see ossm_link.h).
//
// ESP-NOW only works between devices on the same WiFi channel. An OSSM on the
// home WiFi uses the router's channel, so the remote joins the same network to
// follow it. The remote still controls the OSSM over ESP-NOW; the WiFi
// connection is only used to follow the channel.
//
// - No src/wifi_secrets.h: never offered, always direct (channel 1).
// - Configured: at start the remote tries to join the network.
//   - Not reachable: direct only.
//   - Reachable: the user chooses home WiFi or direct.

enum class HomeWifiAvailability {
  NotConfigured,  // no src/wifi_secrets.h
  Checking,       // trying to join the network
  Unavailable,    // could not join it: direct only
  Available,      // joined it: the user can choose
};

const char *homeWifiSsid();
const char *homeWifiPassword();

// Start; `useHomeWifi` is the user's choice. Call once in setup(), after WiFi.mode(WIFI_STA).
void homeWifiBegin(bool useHomeWifi);

// Change the user's choice. Only takes effect while the network is available.
void homeWifiSetEnabled(bool useHomeWifi);

HomeWifiAvailability homeWifiAvailability();

// Whether ESP-NOW currently follows the home WiFi channel
bool homeWifiInUse();

// Call regularly from loop().
void homeWifiUpdate();
