#!/bin/bash
# XenonWeb: builds port/compat with OrbisWeb's shell for PowerPC (big-endian, as the Xbox 360) and runs
# its test on qemu's user emulator. Needs g++-powerpc64-linux-gnu and qemu-user-static (Ubuntu/Debian).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
S="$ROOT/orbisweb/app/src"
OUT="${OUT:-/tmp/xenonweb-test}"
CXX="${CXX:-powerpc64-linux-gnu-g++}"
mkdir -p "$OUT"
FLAGS=(-std=c++20 -O2 -mcpu=cell -Wno-format-truncation -include "$ROOT/port/compat/include/xw_force.h" -I"$ROOT/port/compat/include"
    -I"$S/ui/shell" -I"$S/ui/shell/third_party" -DXW_NO_ALSA)
objs=()
for f in "$ROOT"/port/compat/src/*.cpp "$S/ui/shell/screen.cpp" "$S/ui/shell/keyboard.cpp" "$S/ui/shell/hwkeyboard.cpp" \
    "$S/ui/shell/input.cpp" "$ROOT/tests/compat/shell_test.cpp"; do
    o="$OUT/$(basename "$(dirname "$f")")_$(basename "$f" .cpp).o"
    "$CXX" "${FLAGS[@]}" -c "$f" -o "$o"
    objs+=("$o")
done
"$CXX" -static -o "$OUT/shell_test" "${objs[@]}" -pthread
# the keyboard's font, where the app's would be
mkdir -p "$OUT/app0/fonts"
cp "$ROOT/orbisweb/app/data/fonts/Roboto-Regular.ttf" "$OUT/app0/fonts/"
cd "$OUT"
XENONWEB_APP0="$OUT/app0" XW_SCREEN_DUMP="$OUT/screen.ppm" XW_SCREEN_SIZE="${SIZE:-1280x720}" \
    qemu-ppc64-static -cpu power7 ./shell_test
