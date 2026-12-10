#!/bin/bash
# XenonWeb: the console's system with Buildroot (system/): cross compiler, libraries, root file system.
# Out: $XW_OUT/rootfs.tar.gz and the SDK, unpacked at $XW_SDK (and $XW_OUT/sdk.tar.gz for the next steps).
set -euo pipefail
source "$(dirname "$0")/env.sh"
BR="$XW_BUILD/buildroot"
if [ ! -d "$BR/.git" ]; then
    git clone --depth 1 --branch "$BUILDROOT_VERSION" https://gitlab.com/buildroot.org/buildroot.git "$BR" \
        || git clone --depth 1 --branch "$BUILDROOT_VERSION" https://github.com/buildroot/buildroot.git "$BR"
fi
O="$XW_BUILD/system"
mkdir -p "$O"
make -C "$BR" O="$O" BR2_EXTERNAL="$XW_ROOT/system" BR2_DL_DIR="$XW_DL" xenonweb_defconfig
make -C "$O" BR2_DL_DIR="$XW_DL"
make -C "$O" BR2_DL_DIR="$XW_DL" sdk
cp "$O/images/rootfs.tar.gz" "$XW_OUT/rootfs.tar.gz"
cp "$O/images/${XW_TARGET}_sdk-buildroot.tar.gz" "$XW_OUT/sdk.tar.gz"
rm -rf "$XW_SDK"
mkdir -p "$XW_SDK"
tar -xzf "$XW_OUT/sdk.tar.gz" -C "$XW_SDK" --strip-components=1
"$XW_SDK/relocate-sdk.sh"
echo "system: $XW_OUT/rootfs.tar.gz, SDK at $XW_SDK"
