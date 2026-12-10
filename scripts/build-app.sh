#!/bin/bash
# XenonWeb: OrbisWeb's programs for the Xbox 360 (port/CMakeLists.txt): OrbisWeb's sources with the few
# changes in port/patches/orbisweb, on port/compat and the WebKit of scripts/build-webkit.sh.
# Out: $XW_OUT/app0 (eboot.bin, wisp-web.bin, wisp-net.bin)
set -euo pipefail
source "$(dirname "$0")/env.sh"
xw_use_sdk
S="$XW_BUILD/orbisweb"
rm -rf "$S"
cp -a "$XW_ROOT/orbisweb" "$S"
for p in "$XW_ROOT"/port/patches/orbisweb/*.patch; do
    [ -e "$p" ] && patch -d "$S" -p1 --no-backup-if-mismatch < "$p"
done
B="$XW_BUILD/app"
cmake -S "$XW_ROOT/port" -B "$B" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$XW_SDK/share/buildroot/toolchainfile.cmake" -DCMAKE_BUILD_TYPE=Release \
    -DORBISWEB="$S" -DXENONWEB_VERSION="$XENONWEB_VERSION" -DCMAKE_INSTALL_PREFIX="$XW_OUT/app0"
ninja -C "$B"
rm -rf "$XW_OUT/app0"
ninja -C "$B" install >/dev/null
echo "app: $XW_OUT/app0"
