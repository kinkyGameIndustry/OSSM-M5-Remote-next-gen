#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>

// Improv BLE RPC 0x01. Writes may be split anywhere, even in the header.
struct ImprovCredentials {
  char ssid[33], password[65];
};

class ImprovPacket {
 public:
  enum Result { More, Complete, Invalid, Unsupported };

  void reset() {
    memset(bytes, 0, sizeof(bytes));
    used = 0;
  }

  Result feed(const uint8_t *data, size_t len, ImprovCredentials &out) {
    if (!len || len > sizeof(bytes) - used) return finish(Invalid);
    memcpy(bytes + used, data, len);
    used += len;
    if (used < 2) return More;
    size_t total = bytes[1] + 3;
    if (total > sizeof(bytes) || used > total) return finish(Invalid);
    if (used < total) return More;
    uint8_t sum = 0;
    for (size_t i = 0; i < total - 1; ++i) sum += bytes[i];
    if (sum != bytes[total - 1]) return finish(Invalid);
    if (bytes[0] != 1) return finish(Unsupported);
    size_t n = bytes[2];
    if (n == 0 || n > 32 || n + 5 > total) return finish(Invalid);
    size_t p = bytes[3 + n];
    if ((p && p < 8) || p > 64 || n + p + 5 != total ||
        memchr(bytes + 3, 0, n) || memchr(bytes + 4 + n, 0, p)) return finish(Invalid);
    out = {};
    memcpy(out.ssid, bytes + 3, n);
    memcpy(out.password, bytes + 4 + n, p);
    return finish(Complete);
  }

 private:
  Result finish(Result result) { reset(); return result; }
  uint8_t bytes[101] = {};
  size_t used = 0;
};
