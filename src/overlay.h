#pragma once

// A full screen panel over the current screen with a QR code: the viewer
// address, or how to join the WiFi setup. Tapping it closes it.

// The live viewer on a phone. `url` may carry the control code.
void overlayShowViewer(const char *url);

// Joining the remote's setup network (see wifi_setup.h). Closing it ends the setup.
void overlayShowWifiSetup(const char *joinQr, const char *ssid, const char *password);

// A message without QR code, e.g. after saving
void overlayShowMessage(const char *title, const char *text);

void overlayHide();
bool overlayVisible();

// Called when the user closes the panel
void overlayOnClose(void (*callback)());
