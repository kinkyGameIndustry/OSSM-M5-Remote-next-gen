#!/usr/bin/env bash
# Host tests of the remote's link code against the OSSM firmware (ossm-rs),
# without any hardware. See test/README.md.
#
#   test/run.sh                 # remote tests, with the saved OSSM vectors
#   OSSM_RS=<ossm-rs checkout> test/run.sh
#                               # also runs the firmware's tests on the remote's
#                               # bytes and the remote's tests on the firmware's
#   test/run.sh --update        # after a protocol change: save the new vectors
#                               # here and in the ossm-rs checkout
set -euo pipefail
cd "$(dirname "$0")/.."
BUILD=test/host/build
mkdir -p "$BUILD"
BUILD_ABS="$(cd "$BUILD" && pwd)"
UPDATE=false
[ "${1:-}" = "--update" ] && UPDATE=true

# The ossm-rs checkout: $OSSM_RS, else next to this repository
OSSM="${OSSM_RS:-}"
if [ -z "$OSSM" ] && [ -d ../ossm-new/ossm/crates/ossm-m5-remote ]; then OSSM=../ossm-new; fi
if [ -n "$OSSM" ]; then OSSM="$(cd "$OSSM" && pwd)"; fi

echo "== Remote: build"
c++ -std=c++17 -Wall -Wextra -Werror -g -fsanitize=address,undefined -DM5_HOST_TEST -Isrc \
  src/espnow_link.cpp src/ossm_firmware.cpp src/ossm_link_codec.cpp src/sensation.cpp test/host/remote_tests.cpp \
  -o "$BUILD/remote_tests"

# First run: writes what the remote sends
"$BUILD/remote_tests" "$BUILD" test/vectors/ossm_to_remote.txt > /dev/null || true
for f in remote_to_ossm.txt remote_wifi_payloads.txt remote_ble_uuids.txt; do
  if ! cmp -s "$BUILD/$f" "test/vectors/$f"; then
    if $UPDATE; then cp "$BUILD/$f" "test/vectors/$f"; else
      echo "The remote sends other bytes than test/vectors/$f: run test/run.sh --update"; diff "test/vectors/$f" "$BUILD/$f" || true; exit 1
    fi
  fi
done

if [ -z "$OSSM" ]; then
  echo "== Remote: tests (OSSM side from test/vectors; set OSSM_RS to also run the firmware's tests)"
  "$BUILD/remote_tests" "$BUILD" test/vectors/ossm_to_remote.txt
  exit 0
fi

if $UPDATE; then
  cp test/vectors/remote_to_ossm.txt "$OSSM/ossm/crates/ossm-m5-remote/tests/vectors/"
  cp test/vectors/remote_wifi_payloads.txt test/vectors/remote_ble_uuids.txt "$OSSM/ossm/crates/ble-remote/tests/vectors/"
fi

echo "== OSSM firmware: ossm-m5-remote (ESP-NOW) on the remote's packets"
(cd "$OSSM" && M5_REMOTE_VECTORS="$BUILD_ABS/remote_to_ossm.txt" \
  OSSM_VECTORS_OUT="$BUILD_ABS/ossm_to_remote.txt" OSSM_PATTERNS_OUT="$BUILD_ABS/ossm_patterns.txt" \
  cargo test -q -p ossm-m5-remote)

echo "== OSSM firmware: ble-remote (Bluetooth) on the remote's UUIDs and WiFi settings"
(cd "$OSSM" && M5_REMOTE_VECTOR_DIR="$BUILD_ABS" OSSM_PATTERN_JSON_OUT="$BUILD_ABS/ossm_patterns.json" \
  cargo test -q -p ble-remote --features provisioning)

if ! cmp -s "$BUILD/ossm_to_remote.txt" test/vectors/ossm_to_remote.txt; then
  if $UPDATE; then cp "$BUILD/ossm_to_remote.txt" test/vectors/ossm_to_remote.txt; else
    echo "The OSSM sends other bytes than test/vectors/ossm_to_remote.txt: run test/run.sh --update"; exit 1
  fi
fi

echo "== Viewer: names and values of the fourth slider"
node test/host/viewer_sensation.mjs "$OSSM/ossm/crates/web-telemetry/assets/viewer.js" > "$BUILD/viewer_sensation.tsv"

echo "== Remote: tests on what the OSSM firmware sends"
"$BUILD/remote_tests" "$BUILD" "$BUILD/ossm_to_remote.txt" "$BUILD/ossm_patterns.txt" \
  "$BUILD/viewer_sensation.tsv" "$BUILD/ossm_patterns.json"
