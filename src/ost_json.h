#pragma once

#include <ArduinoJson.h>

#include "ost_state.h"

// Only what OstState needs: a snapshot also holds the tip menu and the queue
// with its messages
const JsonDocument &ostFilter();
bool ostRead(const JsonDocument &doc, OstState *out);
