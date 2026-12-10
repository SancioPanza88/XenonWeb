# XenonWeb: versions and folders the build scripts share (source it).
XW_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
XW_BUILD="${XW_BUILD:-$XW_ROOT/build}"            # everything built (big: tens of GiB)
XW_OUT="${XW_OUT:-$XW_ROOT/out}"                  # what the steps hand each other, and the zip
XW_DL="${XW_DL:-$XW_BUILD/dl}"                    # downloads, kept between builds

BUILDROOT_VERSION=2026.11
WEBKIT_VERSION=2.54.2                              # OrbisWeb's
LINUX_VERSION=7.3
FREE60_COMMIT=b49adaf66ef5560d87ffcfdbc3d722c908592274   # free60project/linux-kernel-xbox360
FREE60_PATCH=patch-7.3-xenon0.30.diff
FREE60_PATCH_SHA256=1677a9316e6e3f548c586aa64feca09e9668cff7fe4b8665aa199032daf61aba
FREE60_DEFCONFIG=xenon-7.3.defconfig
FREE60_DEFCONFIG_SHA256=c430bb0bc5c1fe6b3d02649f6ee48ec2c819a8c6e4cf84bd5575e173051a9605
XENONWEB_VERSION="${XENONWEB_VERSION:-0.1.0}"

# The SDK Buildroot makes (scripts/build-system.sh): the cross compiler and the libraries
XW_SDK="${XW_SDK:-$XW_BUILD/sdk}"
XW_TARGET=powerpc64-buildroot-linux-gnu
XW_SYSROOT="$XW_SDK/$XW_TARGET/sysroot"
# WebKit installed for the console (scripts/build-webkit.sh)
XW_WEBKIT_STAGE="${XW_WEBKIT_STAGE:-$XW_BUILD/webkit-stage}"

mkdir -p "$XW_BUILD" "$XW_OUT" "$XW_DL"

# download URL FILE [SHA256]
xw_download() {
    local url="$1" file="$XW_DL/$2" sum="${3:-}"
    if [ ! -f "$file" ]; then
        curl -fL --retry 5 --retry-delay 10 -o "$file.part" "$url"
        mv "$file.part" "$file"
    fi
    if [ -n "$sum" ]; then
        echo "$sum  $file" | sha256sum -c - >/dev/null || { echo "checksum mismatch: $file" >&2; rm -f "$file"; return 1; }
    fi
}

# The SDK's tools first on the PATH, and pkg-config looking in its sysroot (and WebKit's stage)
xw_use_sdk() {
    [ -x "$XW_SDK/bin/$XW_TARGET-gcc" ] || { echo "no SDK at $XW_SDK (scripts/build-system.sh)" >&2; return 1; }
    export PATH="$XW_SDK/bin:$PATH"
    export PKG_CONFIG="$XW_SDK/bin/pkg-config"
    export PKG_CONFIG_SYSROOT_DIR="$XW_SYSROOT"
    export PKG_CONFIG_LIBDIR="$XW_SYSROOT/usr/lib/pkgconfig:$XW_SYSROOT/usr/share/pkgconfig"
    export PKG_CONFIG_PATH="$XW_WEBKIT_STAGE/usr/lib/pkgconfig"
}
