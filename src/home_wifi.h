#pragma once

#include <stddef.h>
#include <stdint.h>

#include "channel_follow.h"

// Optional: use the home WiFi, so an OSSM running ossm-rs with WiFi telemetry
// can be reached on your network (see ossm_link.h).
//
// The remote controls the OSSM over ESP-NOW either way, which needs both on the
// same channel. channel_follow.h decides where the remote is; this carries it
// out, and keeps the network.
//
// The network comes from the WiFi setup on the remote (stored), or else from
// src/wifi_secrets.h. A new one replaces it once the remote and the OSSM both
// work on it (wifi_flow.h).

enum class HomeWifiAvailability {
  NotConfigured,  // no network set up
  Checking,       // trying to join the network
  Unavailable,    // could not join it: direct only
  Available,      // joined it, or not tried yet: the user can choose
};

bool homeWifiConfigured();
const char *homeWifiSsid();
const char *homeWifiPassword();

// Store a network from the WiFi setup and try it if home WiFi is chosen. For
// the screens of remote 2.2.0, where Save sends it to the OSSM.
void homeWifiSetCredentials(const char *ssid, const char *password);
bool homeWifiForwardPending();
void homeWifiForwarded();

// Start; `useHomeWifi` is the user's choice. Call once in setup(), after WiFi.mode(WIFI_STA).
void homeWifiBegin(bool useHomeWifi);

// Change the user's choice.
void homeWifiSetEnabled(bool useHomeWifi);
bool homeWifiEnabled();

HomeWifiAvailability homeWifiAvailability();

// On the home WiFi
bool homeWifiInUse();

// How well the network is received, as on a phone: 1-4, or 0 while not joined
int homeWifiBars();
// Trying to join it
bool homeWifiJoining();

// ---- Following the OSSM ----

struct HomeWifiNeeds {
  bool stay = false;    // the WiFi is used: do not leave it to look for the OSSM
  bool stroke = false;  // an OSSM-Stroke: joins the WiFi whatever that does
  bool moving = false;  // the OSSM moves
};
Follow homeWifiFollow();
// The radio channel now
int homeWifiChannel();
// In use would need an access point on the OSSM's channel, which is not in range
bool homeWifiNoAccessPoint();
// Look for the OSSM now
void homeWifiSearch();
// Stay on this channel without WiFi, until homeWifiRelease()
void homeWifiPin(int channel);
// The radio is used for something else (the setup network)
void homeWifiPark();
void homeWifiRelease();
// An update or a page for the browser is wanted, also when the OSSM is not on
// the home WiFi: joins it, for at most some minutes
void homeWifiInsist(bool on);
bool homeWifiInsisted();

// ---- Another network ----

enum class WifiTest : uint8_t { None, Running, Works, WrongPassword, NotFound, Failed };
// Tries a network, without storing it. Ends with homeWifiTestEnd(), which goes
// back to what it did before.
void homeWifiTest(const char *ssid, const char *password);
WifiTest homeWifiTested();
void homeWifiTestEnd();

// Written before the OSSM gets the network, so that nothing is lost when the
// power goes: `mac` is the OSSM's
void homeWifiSaveNext(const char *ssid, const char *password, const uint8_t mac[6]);
// Uses that one, still beside the stored one
void homeWifiUseNext();
// It works: it is the stored one from now on, and home WiFi is chosen
void homeWifiCommitNext();
// It does not: back to the stored one
void homeWifiDropNext();
bool homeWifiHasNext();
// While true somebody else decides about it. Else the OSSM's status does: after
// a power cut halfway.
void homeWifiFlowBusy(bool busy);
const char *homeWifiNextSsid();

// Erases the stored network
void homeWifiForget();

// Call before Bluetooth starts and after it stopped. The chip aborts when WiFi
// modem sleep is off while Bluetooth is on, so home WiFi only turns it off
// (to not miss ESP-NOW packets) without Bluetooth. Any task may call this.
void homeWifiSetBluetooth(bool on);

// Call regularly from loop().
void homeWifiUpdate(const HomeWifiNeeds &needs);
