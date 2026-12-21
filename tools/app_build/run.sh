#!/bin/sh
# Build of app/ (c606-oss base) for the CC700 Pro. No network, no device, nothing flashed; sources read-only, output in
# build/app/ (DEV=1: build/app-dev/, never the one tools/release_fw.py publishes). SPDX-License-Identifier: GPL-3.0-or-later
#   tools/app_build/run.sh          the build for users
#   BLE=0 tools/app_build/run.sh    the same without the Bluetooth radio (to compare sizes and RAM), output build/app-noble/
#                                   (Bluetooth is on by default in every build; docs/NOTIFICHE.md)
#   DEV=1 tools/app_build/run.sh    a development build: also the developer console (-DOV_DEVCON) and the screen copy
#                                   (-DOV_SCREEN_MIRROR). Not for users: never publish or install it as a release.
set -eu
IMAGE=${IDF_IMAGE:-docker.io/espressif/idf:v5.4.2}
cd "$(dirname "$0")/../.."
[ -f build/deps/lvgl/Kconfig ] || { echo "LVGL missing: see tools/fetch_lvgl.sh" >&2; exit 1; }
case "${DEV:-0}" in 0) OUT=build/app ;; 1) OUT=build/app-dev; echo "DEV build: developer console and screen copy on. Not a release." >&2 ;; *) echo "DEV must be 0 or 1" >&2; exit 1 ;; esac
case "${BLE:-1}" in 1) ;; 0) OUT=$OUT-noble; echo "BLE=0 build: no Bluetooth radio. Not the release." >&2 ;; *) echo "BLE must be 0 or 1" >&2; exit 1 ;; esac
mkdir -p "$OUT"
rm -f "$OUT/sdkconfig"
podman run --rm --network=none --security-opt label=disable -e DEV="${DEV:-0}" -e BLE="${BLE:-1}" -e OUT="$OUT" -v "$PWD:/work:ro" -v "$PWD/build:/work/build" "$IMAGE" bash -c '
    . "$IDF_PATH/export.sh" >/dev/null 2>&1
    export IDF_COMPONENT_MANAGER=0
    idf() { idf.py -C /work/app -B /work/$OUT/b -D SDKCONFIG=/work/$OUT/sdkconfig -D BOARD=cc700pro -D OV_DEV=$DEV -D OV_BLE=$BLE "$@"; }
    idf build > /work/$OUT/build.log 2>&1 || { grep -m30 -iE "error" /work/$OUT/build.log; exit 1; }
    echo "warnings: $(grep -c "warning:" /work/$OUT/build.log || true)"
    idf size > /work/$OUT/size.txt 2>&1'
grep -m1 "binary size" "$OUT/build.log"
cat "$OUT/size.txt"
