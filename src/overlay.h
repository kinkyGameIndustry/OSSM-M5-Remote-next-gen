#pragma once

// A full screen panel over the current screen with a QR code: the viewer
// address, or how to join the WiFi setup. Tapping it closes it.

// The live viewer on a phone. `url` may carry the control code.
void overlayShowViewer(const char *url);
void overlayHideViewer();

// Joining the remote's setup network (see wifi_setup.h). Closing it ends the setup.
// `address`: of the page, for a phone that does not open it by itself.
void overlayShowWifiSetup(const char *joinQr, const char *ssid, const char *password, const char *address);

// A message without QR code, e.g. after saving
void overlayShowMessage(const char *title, const char *text);

// Firmware updates (see remote_update.h). `address` and `code`: for a browser, or null.
// `onButton`: the button on the panel.
void overlayShowUpdate(const char *version, const char *address, const char *code, void (*onButton)());
// `button`: its text, or null to hide it. `progress`: 0-100, or -1 for no bar.
// While `busy` the panel cannot be closed.
void overlaySetUpdate(const char *text, const char *button, int progress, bool busy);

// Pasting a link of OST or of the OSSM's viewer (see pairing.h)
void overlayShowPairing(const char *address, const char *code);
void overlaySetPairing(const char *result);

// "Settings on a computer" (see web_settings.h). `link` may carry the code.
void overlayShowWeb(const char *address, const char *code, const char *link);
void overlaySetWeb(bool used);

void overlayHide();
bool overlayVisible();

// Called when the user closes the panel
void overlayOnClose(void (*callback)());
