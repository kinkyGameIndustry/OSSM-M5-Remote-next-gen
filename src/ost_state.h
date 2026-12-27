#pragma once

#include <stddef.h>
#include <stdint.h>

// What the remote shows of OSSM Streaming Tools (OST): read from the snapshot
// OST sends to paired phones (phoneSnapshot in its public/tv-view.js).
// No Arduino code here, so test/ checks it on a computer.

#define OST_SCENES_SIZE 1024

// The comfort limits a remote can change, in percent
enum OstLimit : uint8_t { OST_MAX_SPEED, OST_MAX_DEPTH, OST_MAX_STROKE, OST_MIN_DEPTH, OST_LIMITS };
const char *ostLimitKey(int limit);
// Within what OST allows, and the minimum depth below the maximum
int ostLimitClamp(const int *limits, int limit, int percent);

struct OstState {
  bool valid = false;
  bool held = true;        // tips do not move the machine
  char hold[48] = "";      // why, e.g. "Paused by the performer"
  bool homing = false;     // homing after Start
  bool inControl = false;  // OST controls the OSSM
  bool homed = false, motorOff = true, idle = true;
  bool toysOnly = false, toysNeeded = false, toysReady = false;
  bool depthPreview = false;
  bool stopWaiting = false, stopUnconfirmed = false;
  bool moderator = false;  // paired as moderator: no start, skip or scenes
  bool mayLimit = false;   // OST lets this remote change the comfort limits
  int limits[OST_LIMITS] = {-1, -1, -1, -1};  // -1 unknown
  char current[32] = "";
  int remaining = 0;       // seconds
  int queue = 0, queueSeconds = 0;
  bool canSwitch = false;  // OBS scenes
  char scene[64] = "";
  char scenes[OST_SCENES_SIZE] = "";  // separated by '\n'
  bool voteReady = false, voteOpen = false, wheel = false;
};

// Reads a snapshot into `out`; false if it is none. ost_link.cpp reads it
// straight from the connection, see ost_json.h.
bool ostParse(const char *json, OstState *out);

// As start-control.js in OST: what Start does and whether it can
bool ostNeedsHoming(const OstState &state);
bool ostCanStart(const OstState &state);
int ostSceneIndex(const OstState &state);

// One line, e.g. "Active, 3 waiting (2:10)"
void ostSummary(const OstState &state, char *out, size_t size);

// The remote's fonts only have ASCII: accents are dropped, other signs left out
void ostPlainText(const char *text, char *out, size_t size);

// The link behind OST's QR code, http://<ip>:<port>/pair.html#<code>
struct OstLink {
  char host[16];
  int port;
  char code[64];
};
bool ostParseLink(const char *text, OstLink *out);

// The OSSM's viewer link, http://<host>/#key=<key>&code=<code>, or only
// "key=<key>&code=<code>". `host` is empty for ossm.local or none.
struct OssmAccess {
  char host[16];
  char key[44];
  char code[7];
};
bool ossmParseLink(const char *text, OssmAccess *out);
