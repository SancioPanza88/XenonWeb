#!/bin/bash
# XenonWeb: the SDK from $XW_OUT/sdk.tar.gz (a previous step's) unpacked and relocated at $XW_SDK
set -euo pipefail
source "$(dirname "$0")/env.sh"
[ -x "$XW_SDK/bin/$XW_TARGET-gcc" ] && exit 0
mkdir -p "$XW_SDK"
tar -xzf "$XW_OUT/sdk.tar.gz" -C "$XW_SDK" --strip-components=1
"$XW_SDK/relocate-sdk.sh"
