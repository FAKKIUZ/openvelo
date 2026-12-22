#!/bin/sh
# Plain JVM test of the language choice and of Encoder against samples/notify-records.txt (same file as test/app/test_ov_notify_wire.c). No network.
# SPDX-License-Identifier: GPL-3.0-or-later
set -e
cd "$(dirname "$0")"
T=${OV_ANDROID:-$HOME/.cache/openvelo-android}
mkdir -p build
exec podman run --rm --userns=keep-id --security-opt label=disable --network=none -e HOME=/tmp \
  -v "$T":/tools -v "$PWD/..":/repo -w /repo/android docker.io/library/eclipse-temurin:17-jdk sh -ec '
/tools/kotlinc/bin/kotlinc -jvm-target 17 src/it/openvelo/notify/Encoder.kt src/it/openvelo/notify/Text.kt test/EncoderTest.kt -d build/test-classes
java -cp build/test-classes:/tools/kotlinc/lib/kotlin-stdlib.jar EncoderTestKt ../samples/notify-records.txt'
