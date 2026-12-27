#pragma once

// Set up the home WiFi from a phone, without compiling: the remote opens its
// own network for a few minutes with a page to pick the network and enter the
// password. Phones open the page by themselves after joining (captive portal);
// else it is at WIFI_SETUP_ADDRESS. It stays on the OSSM's channel, so STOP
// keeps working.

#define WIFI_SETUP_ADDRESS "http://192.168.4.1"

// Open the setup network. Join it with the QR code from wifiSetupJoinQr().
void wifiSetupStart();
void wifiSetupStop();
bool wifiSetupActive();

// True once after a network was chosen, with its name and password
bool wifiSetupTake(char ssid[33], char password[65]);

// "WIFI:T:WPA;S:<ssid>;P:<password>;;" for a QR code, and the parts
const char *wifiSetupJoinQr();
const char *wifiSetupApSsid();
const char *wifiSetupApPassword();

// Call regularly from loop().
void wifiSetupUpdate();
