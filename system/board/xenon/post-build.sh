#!/bin/sh
# XenonWeb: the system's tree before it is packed. $1: the target folder.
set -e
T="$1"
# the PS4 paths OrbisWeb uses: /app0 is the app (filled by scripts/make-image.sh), /data is the stick
mkdir -p "$T/app0" "$T/mnt/usb"
ln -snf /mnt/usb "$T/data"
# nothing in the system writes outside the RAM folders: no login, no package database
rm -f "$T/etc/init.d/S01syslogd" "$T/etc/init.d/S02klogd" 2>/dev/null || true
# the logs of the session go to the stick; the kernel's stay in RAM (dmesg)
