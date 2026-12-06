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
// Configure it by copying src/wifi_secrets.example.h to src/wifi_secrets.h.
// Without it, or if the network is not found, the remote behaves as before.

// Start connecting. Call once in setup(), after WiFi.mode(WIFI_STA).
void homeWifiBegin();

// Finish connecting or fall back to channel 1. Call regularly from loop().
void homeWifiUpdate();
