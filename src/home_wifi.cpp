#include "home_wifi.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>

#if __has_include("wifi_secrets.h")
#include "wifi_secrets.h"
#endif

#ifndef HOME_WIFI_SSID
#define HOME_WIFI_SSID ""
#endif
#ifndef HOME_WIFI_PASSWORD
#define HOME_WIFI_PASSWORD ""
#endif

// How long to look for the home network before falling back to channel 1
static const unsigned long CONNECT_TIMEOUT_MS = 15000;
// The channel the remote used before, and an OSSM without WiFi still uses
static const uint8_t FALLBACK_CHANNEL = 1;

enum class HomeWifiState { Disabled, Connecting, Connected, Fallback };

static HomeWifiState state = HomeWifiState::Disabled;
static unsigned long connectStart = 0;

bool homeWifiConfigured() { return strlen(HOME_WIFI_SSID) > 0; }
const char *homeWifiSsid() { return HOME_WIFI_SSID; }
const char *homeWifiPassword() { return HOME_WIFI_PASSWORD; }

static void useFallbackChannel() {
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(false);
  esp_wifi_set_channel(FALLBACK_CHANNEL, WIFI_SECOND_CHAN_NONE);
}

void homeWifiBegin(bool enabled) {
  homeWifiSetEnabled(enabled);
}

void homeWifiSetEnabled(bool enabled) {
  if (!enabled || !homeWifiConfigured()) {
    if (state == HomeWifiState::Connecting || state == HomeWifiState::Connected) {
      useFallbackChannel();
      Serial.printf("Home WiFi: off, ESP-NOW on channel %d\n", FALLBACK_CHANNEL);
    }
    state = HomeWifiState::Disabled;
    return;
  }
  if (state == HomeWifiState::Connecting || state == HomeWifiState::Connected) {
    return;
  }

  Serial.printf("Home WiFi: connecting to '%s'\n", HOME_WIFI_SSID);
  WiFi.setAutoReconnect(true);
  WiFi.begin(HOME_WIFI_SSID, HOME_WIFI_PASSWORD);
  connectStart = millis();
  state = HomeWifiState::Connecting;
}

void homeWifiUpdate() {
  switch (state) {
    case HomeWifiState::Connecting:
      if (WiFi.status() == WL_CONNECTED) {
        // Modem sleep makes the radio miss ESP-NOW packets between beacons
        WiFi.setSleep(false);
        state = HomeWifiState::Connected;
        Serial.printf("Home WiFi: connected, ESP-NOW now on channel %d\n", WiFi.channel());
      } else if (millis() - connectStart > CONNECT_TIMEOUT_MS) {
        // Stop scanning other channels and go back to the old behaviour
        useFallbackChannel();
        state = HomeWifiState::Fallback;
        Serial.printf("Home WiFi: '%s' not found, ESP-NOW on channel %d\n", HOME_WIFI_SSID, FALLBACK_CHANNEL);
      }
      break;

    case HomeWifiState::Connected:
      // Reconnects are automatic. Follow the channel if the router changes it.
      break;

    case HomeWifiState::Disabled:
    case HomeWifiState::Fallback:
      break;
  }
}
