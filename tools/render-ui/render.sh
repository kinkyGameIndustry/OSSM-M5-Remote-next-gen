#!/usr/bin/env bash
# Renders the remote's screens with the real UI code (src/ui and the run-time
# changes in src/ui_ossm.cpp) into image/wifi/ for the README, or into the
# folder given. Needs a C compiler, python3 and LVGL from one PlatformIO build:
#   pio run -e m5stack-cores3 && tools/render-ui/render.sh [out dir]
set -euo pipefail
OUT="${1:-}"
[ -n "$OUT" ] && mkdir -p "$OUT" && OUT="$(cd "$OUT" && pwd)"
cd "$(dirname "$0")/../.."
OUT="${OUT:-image/wifi}"
LVGL=.pio/libdeps/m5stack-cores3/lvgl
BUILD=tools/render-ui/build
[ -d "$LVGL" ] || { echo "Run 'pio run -e m5stack-cores3' first to download LVGL"; exit 1; }
mkdir -p "$BUILD/obj" "$BUILD/frames" "$OUT"
rm -f "$BUILD"/frames/*.rgb565

FLAGS=(-O1 -w -DLV_CONF_INCLUDE_SIMPLE -Isrc -I"$LVGL" -I"$LVGL/src")
for f in $(find "$LVGL/src" -name '*.c') src/ui/ui.c src/ui/ui_helpers.c src/ui/image50x50.c src/overlay.cpp \
         src/ui_ossm.cpp src/sensation.cpp tools/render-ui/harness.cpp; do
  obj="$BUILD/obj/$(echo "$f" | tr '/.' '__').o"
  compiler=cc; [[ "$f" == *.cpp ]] && compiler="c++ -std=c++17"
  # LVGL once; the remote's own files every time (they use src/language.h)
  [[ "$f" == "$LVGL"* && "$obj" -nt "$f" ]] || printf '%s\0' "$compiler ${FLAGS[*]} -c $f -o $obj"
done | xargs -0 -P 8 -n 1 sh -c
c++ "$BUILD"/obj/*.o -o "$BUILD/render"
"$BUILD/render" "$BUILD/frames" > /dev/null
python3 tools/render-ui/to_png.py "$BUILD/frames" "$OUT"
