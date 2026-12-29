#pragma once

// Firmware updates of the remote over WiFi, only while the update screen is open:
// - from the latest GitHub release, checked and started on the remote;
// - a file from a browser on the same network, with the code on the screen.
//
// The new firmware goes to the other app partition. It must run for
// CONFIRM_MS; if it crashes before that, the bootloader goes back to the
// previous firmware. Settings are kept.

#include <stddef.h>
#include <stdint.h>

enum class RemoteUpdateState : uint8_t {
  Idle,
  Checking,
  UpToDate,
  Available,   // press Install
  Installing,  // from GitHub or a browser
  Restarting,
  Failed,
};

// Call in setup(). `chargeMa`: this build's charge current, so an update from
// GitHub keeps it. `showProgress` redraws during an upload.
void remoteUpdateBegin(int chargeMa, void (*showProgress)());
// Call regularly from loop().
void remoteUpdateLoop();

// The update screen opened or closed. False without home WiFi.
bool remoteUpdateOpen();
void remoteUpdateClose();
bool remoteUpdateIsOpen();

// The page of web_settings.cpp may also check, install and send a file
void remoteUpdateAllow(bool allowed);
// A file, from another task. Each returns an error for the user, or null; the
// last one checks it, activates it and restarts the remote.
const char *remoteUpdateFileBegin(size_t size);
const char *remoteUpdateFilePart(uint8_t *data, size_t len);
const char *remoteUpdateFileEnd();
void remoteUpdateFileFailed(const char *error);

// The tag of the newest release at `releases` ("https://github.com/.../releases/").
// Returns an error for the user, or null. Takes a while: not from loop().
const char *updateFindLatest(const char *releases, char *tag, size_t size);

// Looks for a newer release, or installs the one found
void remoteUpdateCheck();
void remoteUpdateInstall();

RemoteUpdateState remoteUpdateState();
// Writing or restarting: nothing else may happen on the remote
bool remoteUpdateBusy();
void remoteUpdateText(char *out, unsigned size);
int remoteUpdateProgress();  // 0-100
const char *remoteUpdateCode();

// True once when the last update did not start and was undone
bool remoteUpdateTakeRolledBack();
