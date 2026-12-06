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

// How long to try joining the network
static const unsigned long CONNECT_TIMEOUT_MS = 15000;
// The channel for direct mode, which an OSSM without WiFi also uses
static const uint8_t DIRECT_CHANNEL = 1;

enum class State {
  NotConfigured,
  Checking,      // first attempt after start
  Connected,     // in use
  Off,           // available, but the user chose direct
  Reconnecting,  // the user chose home WiFi again
  Unavailable,
};

static State state = State::NotConfigured;
static bool wanted = false;
static unsigned long connectStart = 0;

const char *homeWifiSsid() { return HOME_WIFI_SSID; }
const char *homeWifiPassword() { return HOME_WIFI_PASSWORD; }

static void connect() {
  Serial.printf("Home WiFi: connecting to '%s'\n", HOME_WIFI_SSID);
  WiFi.setAutoReconnect(true);
  WiFi.begin(HOME_WIFI_SSID, HOME_WIFI_PASSWORD);
  connectStart = millis();
}

// Leave the network and go back to the direct channel
static void goDirect() {
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(false);
  esp_wifi_set_channel(DIRECT_CHANNEL, WIFI_SECOND_CHAN_NONE);
  Serial.printf("Home WiFi: direct, ESP-NOW on channel %d\n", DIRECT_CHANNEL);
}

static void useConnection() {
  // Modem sleep makes the radio miss ESP-NOW packets between beacons
  WiFi.setSleep(false);
  state = State::Connected;
  Serial.printf("Home WiFi: in use, ESP-NOW on channel %d\n", WiFi.channel());
}

void homeWifiBegin(bool useHomeWifi) {
  wanted = useHomeWifi;
  if (strlen(HOME_WIFI_SSID) == 0) {
    state = State::NotConfigured;
    return;
  }
  // Always try once, to know whether home WiFi can be offered
  connect();
  state = State::Checking;
}

void homeWifiSetEnabled(bool useHomeWifi) {
  wanted = useHomeWifi;
  if (state == State::Connected && !useHomeWifi) {
    goDirect();
    state = State::Off;
  } else if (state == State::Off && useHomeWifi) {
    connect();
    state = State::Reconnecting;
  }
}

HomeWifiAvailability homeWifiAvailability() {
  switch (state) {
    case State::NotConfigured: return HomeWifiAvailability::NotConfigured;
    case State::Checking: return HomeWifiAvailability::Checking;
    case State::Unavailable: return HomeWifiAvailability::Unavailable;
    default: return HomeWifiAvailability::Available;
  }
}

bool homeWifiInUse() { return state == State::Connected; }

void homeWifiUpdate() {
  bool connected = WiFi.status() == WL_CONNECTED;
  bool timedOut = millis() - connectStart > CONNECT_TIMEOUT_MS;

  switch (state) {
    case State::Checking:
      if (connected) {
        Serial.println("Home WiFi: available");
        if (wanted) {
          useConnection();
        } else {
          goDirect();
          state = State::Off;
        }
      } else if (timedOut) {
        Serial.printf("Home WiFi: '%s' not reachable, direct only\n", HOME_WIFI_SSID);
        goDirect();
        state = State::Unavailable;
      }
      break;

    case State::Reconnecting:
      if (connected) {
        useConnection();
      } else if (timedOut) {
        Serial.printf("Home WiFi: '%s' not reachable, direct only\n", HOME_WIFI_SSID);
        goDirect();
        state = State::Unavailable;
      }
      break;

    case State::Connected:
      // Reconnects are automatic, e.g. when the router restarts
    case State::NotConfigured:
    case State::Off:
    case State::Unavailable:
      break;
  }
}
