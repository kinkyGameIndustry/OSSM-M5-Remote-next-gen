#pragma once

// Checks that a file is firmware for this remote, while it is being written,
// and compares versions. No Arduino code here, so test/ checks it on a computer.

#include <stddef.h>
#include <stdint.h>

// Every firmware holds "OSSM-M5-REMOTE-FW:<PlatformIO env>:<version>;"
#define UPDATE_MARKER_PREFIX "OSSM-M5-REMOTE-FW:"
#define UPDATE_VERSION_SIZE 16

// Feed the file in any pieces, from its start. An ESP image can only be judged
// at its end (the marker can be anywhere), so never activate before ok().
class UpdateImageCheck {
 public:
  // `marker`: this firmware's own marker
  explicit UpdateImageCheck(const char *marker);
  void feed(const uint8_t *data, size_t len);
  // Not an app image: another file, or the full image for USB
  bool badHeader() const { return bad; }
  // An app image for the same remote model
  bool ok() const { return !bad && total > 36 && found; }
  const char *version() const { return found ? text : ""; }

 private:
  char prefix[64];  // the marker up to its version
  uint8_t fallback[64];
  size_t prefixLen = 0;
  size_t matched = 0;
  size_t textLen = 0;
  bool inVersion = false;
  bool found = false;
  bool bad = false;
  size_t total = 0;
  char text[UPDATE_VERSION_SIZE] = "";
};

// "2.4.0" or "V2.4.0". False when it is not a version.
bool updateParseVersion(const char *text, int out[3]);
bool updateIsNewer(const char *candidate, const char *current);

// Like updateIsNewer, also for test versions of the OSSM: "2.5.0" is newer
// than "2.5.0-test.4"
bool updateIsNewerOssm(const char *candidate, const char *current);
// The hash of `file` in a SHA256SUMS.txt (64 hex digits)
bool updateFindSum(const char *sums, const char *file, char out[65]);
// An app image for the ESP32-S3 (not the full image for USB), for this board and version
bool updateIsOssmImage(const uint8_t *data, size_t size, const char *board, const char *version);

// The tag in the address github.com/<repo>/releases/latest redirects to
bool updateTagFromLocation(const char *location, char *out, size_t size);
// The app image of a release, as release_build.py names it; false if too long
bool updateAssetUrl(const char *repo, const char *tag, const char *app, const char *target, int chargeMa, char *out,
                    size_t size);
