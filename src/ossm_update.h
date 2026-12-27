#pragma once

#include <stddef.h>

#include "pages.h"

// Updates the OSSM (ossm-rs) from the remote, without a computer or phone: the
// newest release on GitHub is downloaded into the remote's memory, checked
// against its SHA256SUMS.txt and sent to the OSSM (ossm_ws.h), which checks it
// again and goes back to its old firmware when the new one does not start.

void ossmUpdateCheck();
void ossmUpdateInstall();  // after a check that found one; the motor is switched off
// A firmware file for this OSSM in memory from ps_malloc(). An error for the
// user, or null when it started: then `data` is freed here.
const char *ossmUpdateFile(uint8_t *data, size_t size);
bool ossmUpdateBusy();     // installing
void ossmUpdateView(OssmUpdateView *out);
