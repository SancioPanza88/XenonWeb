#!/bin/bash
# XenonWeb: Linux for the Xbox 360 (Linux + Free60's patches and defconfig + system/board/xenon/linux.fragment),
# with XenonWeb's init built in (system/initramfs). Out: $XW_OUT/kernel.elf (XeLL loads it).
set -euo pipefail
source "$(dirname "$0")/env.sh"
xw_use_sdk
# (the kernel's own host tools are built for this machine: not with the SDK's pkg-config and sysroot)
unset PKG_CONFIG PKG_CONFIG_SYSROOT_DIR PKG_CONFIG_LIBDIR PKG_CONFIG_PATH
F60="https://raw.githubusercontent.com/free60project/linux-kernel-xbox360/$FREE60_COMMIT"
xw_download "https://cdn.kernel.org/pub/linux/kernel/v${LINUX_VERSION%%.*}.x/linux-$LINUX_VERSION.tar.xz" "linux-$LINUX_VERSION.tar.xz"
xw_download "$F60/$FREE60_PATCH" "$FREE60_PATCH" "$FREE60_PATCH_SHA256"
xw_download "$F60/$FREE60_DEFCONFIG" "$FREE60_DEFCONFIG" "$FREE60_DEFCONFIG_SHA256"
K="$XW_BUILD/linux-$LINUX_VERSION"
if [ ! -f "$K/.xenonweb-patched" ]; then
    rm -rf "$K"
    tar -xJf "$XW_DL/linux-$LINUX_VERSION.tar.xz" -C "$XW_BUILD"
    patch -d "$K" -p1 < "$XW_DL/$FREE60_PATCH"
    touch "$K/.xenonweb-patched"
fi
# the init, static (it runs before any library is there)
I="$XW_BUILD/initramfs"
mkdir -p "$I"
"$XW_TARGET-gcc" -static -Os -Wall -o "$I/init" "$XW_ROOT/system/initramfs/init.c"
"$XW_TARGET-strip" "$I/init"
sed "s|@INIT@|$I/init|" "$XW_ROOT/system/initramfs/initramfs.list" > "$I/initramfs.list"
# Free60's configuration, XenonWeb's on top, the initramfs
cp "$XW_DL/$FREE60_DEFCONFIG" "$K/.config"
cat "$XW_ROOT/system/board/xenon/linux.fragment" >> "$K/.config"
echo "CONFIG_INITRAMFS_SOURCE=\"$I/initramfs.list\"" >> "$K/.config"
M=(-C "$K" ARCH=powerpc CROSS_COMPILE="$XW_TARGET-" HOSTPKG_CONFIG=/usr/bin/pkg-config HOSTCC=/usr/bin/gcc)
make "${M[@]}" olddefconfig
make "${M[@]}" -j"$(nproc)" zImage.xenon
cp "$K/arch/powerpc/boot/zImage.xenon" "$XW_OUT/kernel.elf"
echo "kernel: $XW_OUT/kernel.elf"
