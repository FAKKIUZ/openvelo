#!/bin/sh
# Builds the OpenVelo Notify APK without Gradle: kotlinc + the Android SDK tools, in the temurin container (no network).
# Tools live outside the repo in $OV_ANDROID (default ~/.cache/openvelo-android): sdk/ (platform 34, build-tools 34.0.0), kotlinc/.
# Output: android/build/openvelo-notify.apk (self-signed with a local key in $OV_ANDROID, never in the repo).
# SPDX-License-Identifier: GPL-3.0-or-later
set -e
cd "$(dirname "$0")"
T=${OV_ANDROID:-$HOME/.cache/openvelo-android}
[ -d "$T/sdk/build-tools/34.0.0" ] && [ -x "$T/kotlinc/bin/kotlinc" ] || { echo "missing tools in $T (see android/README.md)"; exit 1; }
rm -rf build && mkdir -p build
exec podman run --rm --userns=keep-id --security-opt label=disable --network=none -e HOME=/tmp \
  -v "$T":/tools -v "$PWD":/src -w /src docker.io/library/eclipse-temurin:17-jdk sh -ec '
BT=/tools/sdk/build-tools/34.0.0; AJ=/tools/sdk/platforms/android-34/android.jar; KL=/tools/kotlinc/lib/kotlin-stdlib.jar
KS=/tools/openvelo-android.jks
if [ ! -f $KS ]; then   # first build: a local signing key, random password kept next to it
  head -c 24 /dev/urandom | base64 | tr -d "=+/" > /tools/openvelo-android.pass; chmod 600 /tools/openvelo-android.pass
  keytool -genkeypair -keystore $KS -alias openvelo -keyalg RSA -keysize 2048 -validity 10000 \
    -storepass "$(cat /tools/openvelo-android.pass)" -dname "CN=OpenVelo Notify local" >/dev/null
fi
/tools/kotlinc/bin/kotlinc -jvm-target 17 -classpath $AJ -d build/classes src/it/openvelo/notify/*.kt
jar cf build/classes.jar -C build/classes .
$BT/aapt2 link -o build/base.apk -I $AJ --manifest AndroidManifest.xml --min-sdk-version 26 --target-sdk-version 34 --version-code 1 --version-name 0.1.0
mkdir build/dex && $BT/d8 --lib $AJ --min-api 26 --output build/dex build/classes.jar $KL
(cd build/dex && jar --update --no-manifest --file ../base.apk classes.dex)
$BT/zipalign -f 4 build/base.apk build/aligned.apk
$BT/apksigner sign --ks $KS --ks-pass file:/tools/openvelo-android.pass --out build/openvelo-notify.apk build/aligned.apk
rm -f build/*.idsig build/base.apk build/aligned.apk
ls -l build/openvelo-notify.apk'
