#pragma once

// Optional: join the home WiFi so ESP-NOW runs on the same channel as an OSSM
// that is connected to the same network (e.g. for its WebSocket telemetry).
//
// ESP-NOW only works between devices on the same WiFi channel. An OSSM that is
// connected to a router uses the router's channel, while this remote used the
// default channel 1. By joining the same network both end up on the router's
// channel, whatever it is. The remote still talks to the OSSM over ESP-NOW;
// the WiFi connection is only used to follow the channel.
//
// Configure the network by copying src/wifi_secrets.example.h to
// src/wifi_secrets.h. It is used when "Home WiFi" is ticked in the settings.
// Otherwise, or if the network is not found, the remote uses channel 1 as before.

// Whether src/wifi_secrets.h provides a network
bool homeWifiConfigured();
const char *homeWifiSsid();
const char *homeWifiPassword();

// Start in home WiFi mode or not. Call once in setup(), after WiFi.mode(WIFI_STA).
void homeWifiBegin(bool enabled);

// Switch between home WiFi and channel 1 at runtime.
void homeWifiSetEnabled(bool enabled);

// Finish connecting or fall back to channel 1. Call regularly from loop().
void homeWifiUpdate();
