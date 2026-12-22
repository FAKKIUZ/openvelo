# OpenVelo Notify (Android)

Companion app for the OpenVelo firmware on the GEOID CC700 Pro. It reads the phone notifications of the apps you pick
and sends them to the device over Bluetooth LE. The record format is in `Encoder.kt` (the device side is
`app/main/ov_ble.c` and `app/main/ov_notify_wire.c`). iPhones do not need this app (they use ANCS).

- Kotlin, no AndroidX, no third-party library; only the Android framework and the Kotlin standard library
  (Apache-2.0, bundled in the APK). No `INTERNET` permission: the app cannot reach the network.
- Keeps only the list of chosen apps and the device address. Notification text is never stored or logged.
- In Italian on an Italian phone, in English on every other one (`Text.kt`).
- minSdk 26 (Android 8), targetSdk 34. The permissions asked depend on the Android version (Android 12+: Bluetooth scan and connect;
  Android 11 and older: location, only for the Bluetooth scan).

## Build and test

Tools stay outside the repo in `~/.cache/openvelo-android` (`OV_ANDROID` changes it): `sdk/` (platform `android-34`,
`build-tools;34.0.0`), `kotlinc/` (Kotlin 2.5.0 compiler) and the podman image `docker.io/library/eclipse-temurin:17-jdk`.
No Gradle: `build.sh` runs `kotlinc`, `aapt2`, `d8`, `zipalign` and `apksigner` in the container, without network.

    android/test.sh     # language choice, and Encoder against samples/notify-records.txt (the C test parses the same file: make notify-wire-test)
    android/build.sh    # android/build/openvelo-notify.apk

The APK is signed with a local key made on the first build (`openvelo-android.jks` and its password file in the tools folder,
never in the repo). Keep a copy: an update of the app must be signed with the same key. `d8` 8.2 prints warnings about Kotlin 2.5
metadata; they do not stop the build [on-device behaviour not tested yet].

## Install and use (Xiaomi / MIUI)

1. Get `openvelo-notify-<version>.apk` from the [Releases page](https://github.com/FAKKIUZ/openvelo/releases) (or build it), copy it to the phone and open it (allow "install unknown apps" for the file manager).
   Play Protect blocks the install, because the APK does not come from a store (seen on a Redmi, Android 13, HyperOS 1).
   To install it, turn off app scanning (Play Store > profile > Play Protect > settings) and turn it on again afterwards.
   This removes a protection for every app while it is off: install only an APK you built yourself or trust. The release notes give the SHA-256 of the file.
   [Not tested yet: whether the app keeps working with scanning turned on again.]
2. Android 13+ on sideloaded apps: in Settings > Apps > OpenVelo Notify > menu "Allow restricted settings", or the notification access switch stays grey.
3. In the app: 1 notification access, 2 permissions, then on the GEOID turn Bluetooth on (Settings > Connections), then 3 "Connect to OpenVelo".
   Both screens show a 6-digit code: compare and accept.
4. Pick the apps to forward. "Send a test notification" checks the link.
5. MIUI closes background apps: Settings > Apps > OpenVelo Notify > Battery saver "No restrictions" and "Autostart" on.
If it will not pair: forget "OpenVelo" in the phone's Bluetooth settings, and the phone on the device (Settings > Connections > Phone > Forget phone), then press 3 again. The device keeps one bond: pairing the iPhone drops the Android one and the other way round.
