#!/usr/bin/env bash
# Renders the remote's screens with the real UI code (src/ui) into image/wifi/
# for the README. Needs a C compiler, python3 and LVGL from one PlatformIO build:
#   pio run -e m5stack-cores3 && tools/render-ui/render.sh
set -euo pipefail
cd "$(dirname "$0")/../.."
LVGL=.pio/libdeps/m5stack-cores3/lvgl
BUILD=tools/render-ui/build
[ -d "$LVGL" ] || { echo "Run 'pio run -e m5stack-cores3' first to download LVGL"; exit 1; }
mkdir -p "$BUILD/obj" "$BUILD/frames" image/wifi

FLAGS=(-O1 -w -DLV_CONF_INCLUDE_SIMPLE -Isrc -I"$LVGL" -I"$LVGL/src")
i=0
for f in $(find "$LVGL/src" -name '*.c') src/ui/ui.c src/ui/ui_helpers.c src/ui/image50x50.c src/overlay.cpp tools/render-ui/harness.cpp; do
  i=$((i + 1))
  obj="$BUILD/obj/$i.o"
  compiler=cc; [[ "$f" == *.cpp ]] && compiler="c++ -std=c++17"
  [ "$obj" -nt "$f" ] || printf '%s\0' "$compiler ${FLAGS[*]} -c $f -o $obj"
done | xargs -0 -P 8 -n 1 sh -c
c++ "$BUILD"/obj/*.o -o "$BUILD/render"
"$BUILD/render" "$BUILD/frames" > /dev/null
python3 tools/render-ui/to_png.py "$BUILD/frames" image/wifi
