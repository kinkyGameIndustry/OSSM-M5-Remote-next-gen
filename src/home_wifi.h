#pragma once

// Optional: use the home WiFi, so an OSSM running ossm-rs with WiFi telemetry
// can be reached on your network (see ossm_link.h).
//
// ESP-NOW only works between devices on the same WiFi channel. An OSSM on the
// home WiFi uses the router's channel, so the remote joins the same network to
// follow it. The remote still controls the OSSM over ESP-NOW; the WiFi
// connection is only used to follow the channel.
//
// The network comes from the WiFi setup on the remote (stored), or else from
// src/wifi_secrets.h.
// - Not configured: direct only (channel 1).
// - Home WiFi chosen: at start the remote tries to join the network; if that
//   fails it works directly.
// - Direct chosen: the network is only tried when the user chooses home WiFi,
//   so ESP-NOW is not interrupted at start.

enum class HomeWifiAvailability {
  NotConfigured,  // no network set up
  Checking,       // trying to join the network
  Unavailable,    // could not join it: direct only
  Available,      // joined it, or not tried yet: the user can choose
};

bool homeWifiConfigured();
const char *homeWifiSsid();
const char *homeWifiPassword();

// Store a network from the WiFi setup and try it if home WiFi is chosen.
void homeWifiSetCredentials(const char *ssid, const char *password);

// Start; `useHomeWifi` is the user's choice. Call once in setup(), after WiFi.mode(WIFI_STA).
void homeWifiBegin(bool useHomeWifi);

// Change the user's choice. Only takes effect while the network is available.
void homeWifiSetEnabled(bool useHomeWifi);

HomeWifiAvailability homeWifiAvailability();

// Whether ESP-NOW currently follows the home WiFi channel
bool homeWifiInUse();

// Call regularly from loop().
void homeWifiUpdate();
