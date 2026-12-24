# The OpenVelo application

This is the firmware that runs on the GEOID CC700 Pro and is published in the
[Releases](https://github.com/FAKKIUZ/openvelo/releases). It started as a copy of
[HighwayStar/c606-oss](https://github.com/HighwayStar/c606-oss) (GPL-3.0-or-later); what comes from there and how it was
changed is in [UPSTREAM.md](../UPSTREAM.md).

To **use** OpenVelo, start from the [user guides](../README.md#guides). This page is for people who work on the code.

## Build

```sh
tools/app_build/run.sh          # the build for users, in build/app/
DEV=1 tools/app_build/run.sh    # development build, in build/app-dev/: console and screen copy; never publish it
BLE=0 tools/app_build/run.sh    # without Bluetooth, in build/app-noble/, to compare size and memory
```

The build runs in a container and never touches a device. Fetch the pinned sources first (see
[Build and test](../README.md#build-and-test-host)). `tools/app_build/size.py` reports the size of the image and of the
static memory. The version number is `PROJECT_VER` in `CMakeLists.txt`.

**Do not use the `write_flash` line that ESP-IDF prints after a build**, nor the addresses in `partitions.csv`: that table
is only for the build. On the CC700 Pro `ota_0` starts at `0x20000`, and the bootloader and the partition table must not be
written. Follow the [install guide](../docs/guide/install.md), after a [verified backup](../docs/guide/backup.md).

## Where things are (`main/`)

| Files | What |
|---|---|
| `main.c`, `ui.c`, `ui_port.c`, `ov_boot.c`, `ov_power.c` | start, main screens, display task, power on and off |
| `ov_home.c`, `ov_pages.c` | Home, and every menu and settings page |
| `ov_ride.c`, `datapage.c`, `ov_cell.c`, `fields.c`, `ov_actpages.c`, `ov_grid.c` | data pages, their cells and fields, per activity |
| `mapview.c`, `mapfile.c`, `mapnames.c`, `ov_townsign.c` | map drawing, Mapsforge reader, names, town sign |
| `route.c`, `ov_vroute.c`, `ov_nav.c`, `ov_turns.c`, `ov_back.c`, `ov_router.c` | GPX routes, routes of the original firmware, turns, way back to the route |
| `ov_climb.c`, `ov_climbpage.c` | climbs and waypoints of the route; the search is in `firmware/components/nav` |
| `tracklog.c`, `fit.c`, `fitread.c`, `history.c`, `ov_totals.c`, `ov_recover.c` | recording, FIT files, history, totals, interrupted rides |
| `ant.c`, `nrf_link.c`, `gps.c`, `touch.c`, `lcd.c`, `sdcard.c` | hardware |
| `ov_wifi.c`, `ov_upload.c`, `ov_mapnet.c`, `ov_mapdl.c` | Wi-Fi, phone transfer page, downloads |
| `ov_ble.c`, `ov_ancs.c`, `ov_notify.c`, `ov_notify_wire.c`, `ov_blebond.c` | Bluetooth phone notifications |
| `ov_update*.c` | signed updates ([ADR 010](../docs/adr/010-self-update.md)) |
| `config.c`, `ov_store.c`, `ov_slot.c` | settings and how they are saved |
| `l10n*`, `ov_tr.*` | languages (Italian text is the key in `ov_tr.inc`) |

`ov_icons.c`, `font_latin_*` and `font_cyrillic_*` are generated: do not edit them by hand. Colours come from `theme.c`,
and spacing and corner sizes from `ov_style.h`.

## Storage rules

- The firmware writes only inside `openvelo/` on the eMMC, and only when `openvelo/LAYOUT` is valid. That folder is made
  only from Settings > System, after the owner confirms. Everything else on the eMMC is read only, including the rides and
  routes of the original firmware. See [emmc-file-policy.md](../docs/architecture/emmc-file-policy.md).
- Settings use two copies of each file (`ov_slot.c`), so a power cut leaves one good copy.
- Rides, routes and maps are deleted only when the rider asks for it, always after a confirmation.
- Internal flash: no settings are saved there and NVS is not used
  ([ADR 008](../docs/adr/008-internal-flash-no-write.md)). The one exception is the update, which writes `ota_0` and only
  that, after the signature is checked and the rider confirms.
- Saved Wi-Fi passwords (`openvelo/config/`) and the Bluetooth pairing key (`openvelo/ble/`) are readable by anyone who
  opens the USB disk.

## Tests

`make test` runs the host tests and `make check` adds the policy checks and the reference images. `sim/app/run.sh` starts
the simulator, which runs this same interface on the PC. It says nothing about sensors, Wi-Fi, battery or speed on the
device.

What has not been tried on a device yet is listed under [Known limits](../README.md#known-limits).
