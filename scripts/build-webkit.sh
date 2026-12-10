#!/bin/bash
# XenonWeb: WPE WebKit 2.54.2 for the Xbox 360, with OrbisWeb's changes (scripts/webkit-prepare.py) and the
# options OrbisWeb builds it with (orbisweb/scripts/build-webkit.sh), less the PS4's: no JIT and no
# WebAssembly (WebKit has neither on PowerPC yet), no WebGL (no GPU driver yet), the system's GStreamer.
#
# A build takes hours: XW_TIME_BUDGET (minutes) stops ninja in time and leaves the build folder to be
# continued by the next run (GitHub Actions' jobs last 6 hours at most). Out: $XW_BUILD/webkit-done when
# finished, WebKit installed in $XW_WEBKIT_STAGE and in the SDK's sysroot.
set -euo pipefail
source "$(dirname "$0")/env.sh"
xw_use_sdk
SRC="$XW_BUILD/WebKit"
B="$XW_BUILD/webkit"
xw_download "https://wpewebkit.org/releases/wpewebkit-$WEBKIT_VERSION.tar.xz" "wpewebkit-$WEBKIT_VERSION.tar.xz"
if [ ! -f "$SRC/.xenonweb-prepared" ]; then
    rm -rf "$SRC"
    mkdir -p "$SRC"
    tar -xJf "$XW_DL/wpewebkit-$WEBKIT_VERSION.tar.xz" -C "$SRC" --strip-components=1
    # (git for git apply, as OrbisWeb keeps WebKit: the release tarball as one commit)
    git -C "$SRC" init -q
    git -C "$SRC" -c user.name=xenonweb -c user.email=xenonweb@localhost add -A >/dev/null
    git -C "$SRC" -c user.name=xenonweb -c user.email=xenonweb@localhost commit -q -m "WPE WebKit $WEBKIT_VERSION"
    python3 "$XW_ROOT/scripts/webkit-prepare.py" "$SRC" "$XW_ROOT/orbisweb/patches/webkit" "$XW_ROOT/port/patches/webkit"
fi

FLAGS="-O2 -g0 -mtune=cell -DXENONWEB=1 -DI_ACKNOWLEDGE_SKIA_DOES_NOT_SUPPORT_BIG_ENDIAN"
if [ ! -f "$B/build.ninja" ]; then
    cmake -S "$SRC" -B "$B" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$XW_SDK/share/buildroot/toolchainfile.cmake" -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
        -DCMAKE_C_FLAGS_RELEASE="$FLAGS" -DCMAKE_CXX_FLAGS_RELEASE="$FLAGS" \
        -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
        -DPORT=WPE -DXENONWEB=ON \
        -DENABLE_WPE_PLATFORM=ON -DENABLE_WPE_PLATFORM_DRM=OFF -DENABLE_WPE_PLATFORM_HEADLESS=ON \
        -DENABLE_WPE_PLATFORM_WAYLAND=OFF -DENABLE_WPE_LEGACY_API=OFF -DENABLE_WPE_QT_API=OFF \
        -DENABLE_DOCUMENTATION=OFF -DENABLE_INTROSPECTION=OFF -DENABLE_JOURNALD_LOG=OFF \
        -DUSE_ATK=OFF -DUSE_FLITE=OFF -DENABLE_SPEECH_SYNTHESIS=OFF -DUSE_GBM=OFF -DUSE_LIBDRM=OFF \
        -DUSE_LIBBACKTRACE=OFF -DUSE_LIBHYPHEN=OFF -DUSE_AVIF=OFF -DUSE_JPEGXL=OFF -DUSE_LCMS=OFF \
        -DUSE_WOFF2=OFF -DENABLE_XSLT=OFF -DENABLE_SPELLCHECK=OFF -DENABLE_WEBDRIVER=OFF \
        -DUSE_SYSPROF_CAPTURE=OFF -DENABLE_BUBBLEWRAP_SANDBOX=OFF -DUSE_SYSTEM_UNIFDEF=ON \
        -DENABLE_MEDIA_STREAM=OFF -DENABLE_MEDIA_RECORDER=OFF \
        -DENABLE_WEB_CODECS=OFF -DENABLE_ENCRYPTED_MEDIA=OFF -DENABLE_MEDIA_SESSION=OFF \
        -DENABLE_VIDEO=ON -DENABLE_WEB_AUDIO=ON -DENABLE_MEDIA_SOURCE=ON \
        -DUSE_GSTREAMER=ON -DUSE_GSTREAMER_FULL=OFF -DUSE_GSTREAMER_GL=OFF \
        -DUSE_GSTREAMER_MPEGTS=OFF -DUSE_GSTREAMER_WEBRTC=OFF \
        -DENABLE_WEBGL=OFF -DENABLE_GPU_PROCESS=OFF -DENABLE_WEBXR=OFF -DENABLE_THUNDER=OFF \
        -DENABLE_GAMEPAD=ON -DENABLE_PDFJS=ON -DENABLE_MINIBROWSER=OFF -DENABLE_API_TESTS=OFF \
        -DENABLE_COG=OFF -DENABLE_WK_WEB_EXTENSIONS=OFF -DUSE_SYSTEM_MALLOC=ON \
        -DENABLE_RESOURCE_USAGE=OFF -DENABLE_MEMORY_SAMPLER=OFF -DENABLE_GEOLOCATION=OFF \
        -DENABLE_JIT=OFF -DENABLE_DFG_JIT=OFF -DENABLE_FTL_JIT=OFF -DENABLE_C_LOOP=ON -DENABLE_WEBASSEMBLY=OFF \
        -DENABLE_SAMPLING_PROFILER=OFF \
        -DGLIB_COMPILE_RESOURCES_EXECUTABLE="$XW_SDK/bin/glib-compile-resources" \
        -DUSE_SKIA=ON -DENABLE_DEVELOPER_MODE=OFF
fi

budget="${XW_TIME_BUDGET:-0}"
rm -f "$XW_BUILD/webkit-done"
if [ "$budget" -gt 0 ]; then
    rc=0
    timeout --signal=INT "${budget}m" ninja -C "$B" -j"$(nproc)" || rc=$?
    if [ "$rc" -eq 124 ]; then
        echo "webkit: not finished in $budget minutes; the next run goes on"
        exit 0
    fi
    [ "$rc" -eq 0 ] || exit "$rc"
else
    ninja -C "$B" -j"$(nproc)"
fi
# finished (ninja has nothing left)
ninja -C "$B" -j"$(nproc)"
rm -rf "$XW_WEBKIT_STAGE"
DESTDIR="$XW_WEBKIT_STAGE" ninja -C "$B" install >/dev/null
cp -a "$XW_WEBKIT_STAGE/usr/." "$XW_SYSROOT/usr/"
touch "$XW_BUILD/webkit-done"
tar -czf "$XW_OUT/webkit-stage.tar.gz" -C "$XW_WEBKIT_STAGE" .
echo "webkit: installed in $XW_WEBKIT_STAGE"
