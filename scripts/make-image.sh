#!/bin/bash
# XenonWeb: the zip for the USB stick. The system (Buildroot's rootfs) with WebKit and XenonWeb in it as
# one squashfs image, the kernel, XeLL's menu and the options file.
#   kboot.conf               XeLL's menu: the XenonWeb entry
#   xenonweb/kernel.elf      Linux for the Xbox 360 with XenonWeb's init
#   xenonweb/system.img      the system (read-only)
#   xenonweb/xenonweb.conf   language, keyboard, time zone, ...
# Out: $XW_OUT/XenonWeb-v$XENONWEB_VERSION.zip
set -euo pipefail
source "$(dirname "$0")/env.sh"
xw_use_sdk
R="$XW_BUILD/rootfs"
rm -rf "$R"
mkdir -p "$R"
# (device nodes come from devtmpfs on the console: none from the tarball, which needs no root here)
tar -xzf "$XW_OUT/rootfs.tar.gz" -C "$R" --exclude='./dev/*' --no-same-owner
mkdir -p "$R/dev"

# WebKit's libraries and its own data (headers and pkg-config files stay out)
tar -xzf "$XW_OUT/webkit-stage.tar.gz" -C "$R" --no-same-owner \
    --exclude='./usr/include' --exclude='./usr/lib/pkgconfig' --exclude='./usr/share/doc' --exclude='./usr/share/gir-1.0'

# /app0: as OrbisWeb's PS4 package lays it out (orbisweb/app/package.sh)
A="$R/app0"
D="$XW_ROOT/orbisweb/app/data"
mkdir -p "$A/wisp/fonts" "$A/fonts" "$A/sce_sys" "$A/wisp/ext" "$A/wisp/adblock" "$A/wisp/no-gio-modules"
cp "$XW_OUT/app0/eboot.bin" "$XW_OUT/app0/wisp-web.bin" "$XW_OUT/app0/wisp-net.bin" "$A/"
cp "$XW_ROOT/orbisweb/app/sce_sys/icon0.png" "$A/sce_sys/"
[ -f "$XW_ROOT/orbisweb/app/sce_sys/pic1.png" ] && cp "$XW_ROOT/orbisweb/app/sce_sys/pic1.png" "$A/sce_sys/"
cp "$D"/fonts/* "$A/wisp/fonts/"
cp "$D/fonts/Roboto-Regular.ttf" "$D/fonts/Roboto-Bold.ttf" "$D/fonts/OFL-Roboto.txt" "$A/fonts/"
cp "$D/fonts.conf" "$A/wisp/fonts.conf"
cp "$D/ca-certificates.crt" "$A/wisp/cacert.pem"
cp "$D/ext/api.js" "$A/wisp/ext/"
cp "$D"/adblock/*.json "$A/wisp/adblock/"
# Noto for scripts the Latin fonts lack (Arabic, CJK, emoji), as OrbisWeb's package has them
NOTO="$XW_BUILD/fonts/noto"
if [ ! -f "$NOTO/NotoSansCJK-Regular.ttc" ]; then
    # (OrbisWeb's script reads its build folder from ~/wisp/scripts/env.sh)
    FAKE_HOME="$XW_BUILD/noto-home"
    mkdir -p "$FAKE_HOME/wisp/scripts"
    echo "WB=\"$XW_BUILD\"" > "$FAKE_HOME/wisp/scripts/env.sh"
    HOME="$FAKE_HOME" bash "$XW_ROOT/orbisweb/scripts/get-noto-fonts.sh" || echo "image: some Noto fonts did not download" >&2
fi
mkdir -p "$A/wisp/fonts/noto"
find "$NOTO" -maxdepth 1 -type f \( -name '*.ttf' -o -name '*.ttc' -o -name '*.otf' -o -name 'OFL.txt' \) \
    -exec cp {} "$A/wisp/fonts/noto/" \; 2>/dev/null || true
# TLS: glib-networking's module where OrbisWeb points GIO (GIO_MODULE_DIR)
ln -sf /usr/lib/gio/modules/libgioopenssl.so "$A/wisp/no-gio-modules/libgioopenssl.so"
# XenonWeb's own notes in the About page's folder
cp "$XW_ROOT/LICENSE" "$A/LICENSE"

# smaller programs and libraries (no debugging information on the console)
find "$R/usr/lib" "$A" -type f \( -name '*.so*' -o -name '*.bin' \) -exec "$XW_TARGET-strip" --strip-unneeded {} \; 2>/dev/null || true

# the image: zstd (fast to read on the Xenon, small on the stick)
mkdir -p "$XW_BUILD/stick/xenonweb"
rm -f "$XW_BUILD/stick/xenonweb/system.img"
mksquashfs "$R" "$XW_BUILD/stick/xenonweb/system.img" -comp zstd -Xcompression-level 19 -b 256K \
    -all-root -noappend -quiet
cp "$XW_OUT/kernel.elf" "$XW_BUILD/stick/xenonweb/kernel.elf"
cp "$XW_ROOT/system/stick/kboot.conf" "$XW_BUILD/stick/kboot.conf"
cp "$XW_ROOT/system/stick/xenonweb.conf" "$XW_BUILD/stick/xenonweb/xenonweb.conf"
cp "$XW_ROOT/system/stick/LEGGIMI.txt" "$XW_BUILD/stick/LEGGIMI.txt"
ZIP="$XW_OUT/XenonWeb-v$XENONWEB_VERSION.zip"
rm -f "$ZIP"
(cd "$XW_BUILD/stick" && zip -r -9 "$ZIP" kboot.conf LEGGIMI.txt xenonweb >/dev/null)
ls -la "$ZIP" "$XW_BUILD/stick/xenonweb/"
