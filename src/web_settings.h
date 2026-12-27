#pragma once

#include <stdint.h>

// "Settings on a computer": a web page of the remote on the home WiFi with all its
// settings, the theme, an own start-up sound and firmware updates.
//
// Off until it is opened on the remote. Every request needs the code on the
// remote's screen; it stops by itself after a while without use. The WiFi
// password and the OSSM's key and code never leave the remote here.
//
// It runs in a task of its own, so a slow computer never holds up STOP. What
// touches the screen or a setting is carried out by webSettingsLoop().

struct WebSetting {
  const char *key;
  int min, max;
  bool still;  // not while something moves
  int (*get)();
  void (*set)(int value);
  bool (*shown)();  // null: always
};

struct WebSettingsActions {
  const WebSetting *settings;
  int count;
  bool (*moving)();
  void (*theme)(const uint32_t *colors);  // PAGES_COLORS of them; null: the standard one
  bool (*ownTheme)();
  void (*bootText)(const char *text);
  const char *(*getBootText)();
  // The name of the OSSM, see ossm_name.h: null when it cannot have one now
  const char *(*ossmName)();
  const char *(*usualName)();
  void (*rename)(const char *name);
  bool (*renaming)();            // it waits for the OSSM
  const char *(*renameError)();  // of the last one, "" without
};

void webSettingsBegin(const WebSettingsActions &actions);
// False without the home WiFi
bool webSettingsOpen();
void webSettingsClose();
bool webSettingsIsOpen();
const char *webSettingsCode();
// Whether a computer entered the code
bool webSettingsUsed();
// Call from loop()
void webSettingsLoop();
