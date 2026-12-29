# OpenVelo

An independent, open-source firmware for the **GEOID CC700 Pro** bike computer.

> **Status: early release (0.4.x).** OpenVelo runs on a real CC700 Pro, but it is young software: expect rough edges.
> Installing it replaces the application slot of your device. **Make a verified backup first** ([guide](docs/guide/backup.md)) and know how to [go back](docs/guide/restore.md).
> The install procedure has been used on one unit only.
>
> **No warranty, no liability.** You install and use OpenVelo entirely at your own risk. The authors and contributors accept no responsibility or liability for any damage, data loss, malfunction, voided warranty or other harm to your device or to anything else, however it happens. See also the [licence](LICENSE) (GPL-3.0, sections 15 and 16: no warranty, limitation of liability).

| Home | Data page | Map | Climb |
|:--:|:--:|:--:|:--:|
| ![Home](docs/guide/images/home.png) | ![Data page with a turn card](docs/guide/images/ride-turn-card.png) | ![Map with a route](docs/guide/images/ride-map-day.png) | ![Climb page](docs/guide/images/climb.png) |

*Screenshots of the simulator, not of a device; made-up ride, map data © OpenStreetMap contributors.*

## What it does

- **Data pages**: per-activity pages on a grid of cells, with several layouts and a field per cell: values, graphs, zone bars, route and climb profiles, next turn. You edit them on the device.
- **Offline maps** in the Mapsforge format, with street and town names and points useful on a ride. Maps for Italy and other countries: [openvelo-maps](https://github.com/FAKKIUZ/openvelo-maps), also downloadable from the device over Wi-Fi.
- **Routes from GPX**, turn guidance, and a way back to the route when you leave it.
- **ClimbPro-style climbs**: profile, gradient and remaining ascent while you ride.
- **Recording** to standard FIT files, ride history with a map, statistics and laps, bikes, activities, ANT+ sensors, heart-rate and power zones.
- **Phone notifications** over Bluetooth: iPhone without any app, Android with the companion app [OpenVelo Notify](android/README.md) (APK in the [Releases](https://github.com/FAKKIUZ/openvelo/releases)).
- **Phone transfer** over Wi-Fi (routes in, rides out), day and night themes, Italian, English, Spanish, French, German, Czech and Russian.
- **Updates from the device**: signed releases from this repository, checked and installed only when you ask.
- **Your data stays yours**: OpenVelo writes only inside the `openvelo/` folder on the device's eMMC, and the original firmware can be put back.

## Guides

| | |
|---|---|
| [Back up before installing](docs/guide/backup.md) | complete flash and eMMC copy, how to check it |
| [Install](docs/guide/install.md) | what to download, the commands, first start, updates |
| [Go back to the original software](docs/guide/restore.md) | restore, and what to do if something goes wrong |
| [User guide](docs/guide/user-guide.md) | keys, pages, maps, routes, climbs, sensors, settings |
| [Maps](docs/guide/maps.md) | where to get them and how to install them |

Only the **GEOID CC700 Pro** is supported. Other models are not.

## Non-negotiable safety requirement

The original GEOID firmware and all data on the device must always be fully recoverable.
No tool or procedure in this project may modify a device without a complete, verified backup,
a verified restore procedure and the owner's explicit authorisation.
See [docs/architecture/device-safety-and-recovery.md](docs/architecture/device-safety-and-recovery.md).

## Relationship to other projects

The application base and the hardware layer (display, touch, nRF link, GNSS, storage, ANT+, FIT, Mapsforge reader) build on the reverse-engineering work in
[HighwayStar/c606-oss](https://github.com/HighwayStar/c606-oss) (GPL-3.0-or-later). Please credit and support it.
Maps: [openvelo-maps](https://github.com/FAKKIUZ/openvelo-maps). On top of that this project adds maps with names and points of interest, GPX routes and rejoin, climb analysis, Wi-Fi and phone transfer, history, activities and self-update.
See [CREDITS.md](CREDITS.md), [UPSTREAM.md](UPSTREAM.md) and [NOTICE](NOTICE).

This project is **not affiliated with GEOID, Magene or Onelap**. Use of third-party names is only to identify compatible hardware.

## Repository layout

| Path | Purpose |
|---|---|
| `app/` | the firmware that runs on the device (c606-oss base plus OpenVelo code) |
| `firmware/` | clean modules: `core`, `nav`, `ui_engine`, `hal_esp32s3` |
| `android/` | OpenVelo Notify, the Android companion app for phone notifications |
| `sim/` | host simulators of the interface (`sim/app/`, `sim/preview/`) |
| `schemas/` | JSON Schemas for configuration, widgets, profiles, data manifests |
| `tools/` | Developer scripts (reference fetch, build, test) |
| `test/` | Host tests |
| `installer/`, `desktop/` | placeholders: no installer or desktop tool yet |
| `docs/guide/` | user guides |
| `docs/` | architecture, ADRs, hardware notes, licence audit |

## Known limits

OpenVelo 0.5.x is early software. Be aware of these before you install it:

- Tested on **one unit** and one install procedure. Other hardware revisions and original-firmware versions are untested ([compat](compat/compat.json) lists them as `untested`).
- Several features have been tried only in the simulator, or only briefly on a device. Do not rely on any of them for something important.
- Wi-Fi can be unstable: the device has little free internal RAM. The phone transfer page is in Italian or English only.
- English, Spanish, French, German, Czech and Russian texts are drafts and need review.
- Sensors, power calibration and sound are not fully verified on a device. Strava is not supported.
- Bluetooth is used for phone notifications only, not for sensors. It has been tried with one iPhone and one Android phone, not during a ride. The Android app is not in a store: Play Protect blocks its install until you turn it off for a moment.
- Much of what is new in 0.4.0 and 0.5.0 has been tried only on a computer or indoors, not on a ride. From 0.4.0: turn cards for close turns, the wrong way warning, route colours, the new cells of the data pages. From 0.5.0: roundabouts, the map that moves at every position (its battery use has not been measured), the new calorie estimate, the gradient recorded on slow climbs.
- Rejoin, the arrival popup and changing route during a ride have not been tried on the road yet.
- Climb thresholds are provisional.
- A power cut during a self-update has not been tested.
- Maps for many countries are built by the maintainer, not for every country on every release.
- Installing needs a PC with `esptool` and a manual backup; there is no installer yet.

Never apply a vendor (GEOID) firmware update after installing OpenVelo.

## Build and test (host)

You need `git`, `python3`, a C compiler and `podman` (the device build runs in the ESP-IDF container `docker.io/espressif/idf:v5.4.2`). The build itself runs without a network, so fetch the pinned sources first, in this order:

```sh
tools/fetch_lvgl.sh       # LVGL v9.2.2, commit checked
tools/fetch_tinyusb.sh    # esp_tinyusb 1.7.6~2 and tinyusb 0.21, hashes checked (uses the container)
make test                 # host unit tests
make check                # tests, policy checks and simulator reference images
tools/app_build/run.sh    # device application into build/ (container; it never flashes a device)
```

The interface simulator (`sim/app/run.sh`, http://127.0.0.1:8701/) also needs map files that are not in this repository; see [docs/guide/maps.md](docs/guide/maps.md).

## Reporting problems

Open an issue on GitHub for bugs and questions. Say which firmware version you run, what you did, and what you expected. **Never post a device backup, a vendor firmware image or personal ride data.** Security problems: see [SECURITY.md](SECURITY.md).

## Licence

GPL-3.0-or-later. See [LICENSE](LICENSE).
