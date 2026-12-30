# Code derived from upstream projects

Source: **HighwayStar/c606-oss**, commit `ec9f1ee6ef88bda847091ef94180399831e63f87` (2026-11-01), GPL-3.0-or-later,
Copyright (C) Vitalii Tomin (HighwayStar) and contributors (Marius Schiffer, Giovanni Harting).
Policy: [docs/adr/003-upstream-code-policy.md](docs/adr/003-upstream-code-policy.md). Every file below starts with an `Origin:` header.

## Imported, unmodified except for the added `Origin:` header
| Our path | Upstream path | Notes |
|---|---|---|
| `firmware/components/activity/{src/fit.c,include/fit.h}` | `main/fit.c`, `main/fit.h` | FIT encoder |
| `firmware/components/activity/{src/fitread.c,include/fitread.h}` | `main/fitread.c`, `main/fitread.h` | FIT reader |
| `firmware/components/geo/{src/mapfile.c,include/mapfile.h}` | `main/mapfile.c`, `main/mapfile.h` | Mapsforge reader (v3-v5); openvelo: POI callback with the point name |
| `firmware/components/geo/{src/map_zoom.c,include/map_zoom.h}` | `main/map_zoom.c`, `.h` | speed-based zoom policy |
| `firmware/components/geo/{src/map_header.c,include/map_header.h}` | `main/map_header.c`, `.h` | |
| `firmware/components/core/{src/stats.c,include/stats.h}` | `main/stats.c`, `main/stats.h` | to be replaced by the data-source registry (ADR 002) |
| `firmware/components/hal_esp32s3/src/{lcd,backlight,nrf_link,sdcard,gps,epo,gps_aid_protocol}.c` and matching `include/*.h` | same names in `main/` | hardware drivers |
| `firmware/components/hal_esp32s3/include/{board_c606pro.h,board_cc700pro.h}` | `main/board_c606pro.h`, `main/board_cc700pro.h` | pin maps from the upstream reverse engineering |
| `test/upstream/{test_map_zoom.c,test_map_header.c}` | `tools/tests/` | upstream unit tests, run unchanged |

## Imported with modifications
| Our path | Modification |
|---|---|
| `firmware/components/hal_esp32s3/include/board.h` | Only the CC700 Pro profile is kept; Kconfig symbol renamed `OPENVELO_BOARD_CC700PRO`. |
| `firmware/sdkconfig.defaults` | Derived from upstream `sdkconfig.defaults` + `sdkconfig.defaults.cc700pro`; partition table is a size-check reference only. |

## Not imported yet (candidates, needing decoupling first)
`touch`, `usb_msc`, `ui_port`, `utc`, `ant`, `shifting`, `tracklog`, `route`, `trail`, `health`, `trip`, `ride`, `history`, `dbglog`, `wifi_aid`/`agnss`, `devcon`.

## Deliberately not imported
`config`, `fields`, `datapage`, `menu`, `ui`, `theme`, `l10n` (aggiunto l'italiano: `l10n_it.inc`), `main`, `mapview` (rewritten: see docs/architecture/overview.md), fonts. `layouts` (c606-oss layout table) was removed on 2026-12-15: pages are now a 2x5 widget grid (`ov_grid.c`).

## Changes in `app/` (11/12/2026)
`fit.c`/`fit.h`: `fit_raw()`. `tracklog.c`/`tracklog.h`: interrupted ride recovery (reader in our own `ov_recover.c`), summer time, activity name in the sport message, ascent readable without waiting for the card. `fitread.c`/`fitread.h`: reads the sport message name; temperature, grade, average altitude, moving time and work from session/lap/records; `fitread_file_laps()` gives every lap. `fields.c`/`fields.h`: data fields `FIELD_GOAL` (`ov_goal.c`), `FIELD_ASCENT` (`tracklog.c`), `FIELD_TIME_LEFT` and `FIELD_ARRIVAL` (`ov_eta.c`). `mapfile.c`/`mapfile.h`: `ours`, a map made by our script (header comment). `route.c`/`route.h`: `route_info_t` keeps the distance of its points and the last point of the track; `route_tracked_within()`, the age of the position on the route; `route_behind()` and `route_left()`, the memory of what is ridden; `route_track()` takes course and speed and tells apart stretches on the same road. `route_ride_start()`, called by `ride.c`: a ride that starts close to the start of the route starts there, not at the end of a loop. A loop ridden again in the same ride goes back to its start. `ui.c`, `ui_port.c`, `main.c`: buzzer calls (`ov_beep.c`). `ui_port.c`/`ui_port.h`: `ui_lock_for()`, a lock that gives up after a time.
`datapage.c`: flat grid and bold digits of our design; name, value and unit placed by our `ov_cell.c` (unit beside the name, short names, "--" muted without a unit).

## Changes in `app/` (15/12/2026)
`fields.c`/`fields.h`: the climb fields `FIELD_CLIMB_*` (data from `ov_climb_info`; "Grade 100 m" is the average of the next 100 m), `FIELD_CLIMB_PROFILE` (the cell draws the climb). `datapage.c`/`datapage.h`: the cells of `FIELD_CLIMB_PROFILE` (`ov_ride_climbprof_create`) and of `FIELD_ROUTE_PROFILE`, the whole route (`ov_ride_routeprof_create`), and of `FIELD_HR_ZONE_BAR` and `FIELD_PWR_ZONE_BAR`, the training zones as a bar (our `ov_zonebar.c`), and of `FIELD_NEXT_TURN`, the next turn of the route (our `ov_turncell.c`), and of `FIELD_HR_GRAPH`, `FIELD_PWR_GRAPH` and `FIELD_SPEED_GRAPH`, the last 18 minutes (our `ov_graph.c`). `fields.c`/`fields.h`, `datapage.c`/`datapage.h`: `field_example()` and the drawing of the map (our `ov_mappic.c`), examples in the editor where data is missing. `fields.c`/`fields.h`: `FIELD_TOTAL_TIME`, and the chooser in 8 groups instead of one category per parameter. `stats.c`/`stats.h`, `ride.c`: total time of the ride (`stats_elapsed_ms()`, `stats_end()`). `fields.c`/`fields.h`, `ride.c`, `main.c`: `FIELD_PWR_3S`, `FIELD_PWR_10S` and `FIELD_PWR_30S`, the average power of the last seconds (our `ov_hist.c`). `ui.c`: the climb page is a data page made of cells (`ov_climbpage.c`).

## Changes in `app/` and `firmware/components/hal_esp32s3/` (18/12/2026)
Comments only, no code: internal vendor symbol names, function addresses and Ghidra names removed from the files above that carry `Origin:` (board headers, `lcd.c`, `touch.c`, `nrf_link.*`, `gps.c`, `sdcard.c`, `backlight.c`, `health.*`, `shifting.*`, `sensor_list.c`, `ant.c`, `main.c`); references to upstream `docs/HARDWARE.md` now say so.

## Changes in `app/` (27/12/2026)
`health.c`/`health.h`: calories and time in zones count the session time between two ticks (at most 5 s), not a fixed second. Calories from the heart rate: fitness from the resting HR, a line down to the consumption at rest at low heart rates. Without sensors: power estimated from speed, slope and weight instead of the MET table. `stats.c`/`stats.h`: `stats_baro_alt()`, the altitude from the pressure, moved out of `tracklog.c`. `tracklog.c`: slope in the records below 11 km/h too (up to 30 records back instead of 10); from the satellites over at least 60 m; the altitudes of the pressure and of the satellites are never compared with each other, also in the average of laps and ride; it starts again after a pause of more than 30 s, and what the altitude changed in such a pause is not in the averages. `dbglog.c`/`dbglog.h`: with 10 logs the oldest is deleted (our `ov_logfiles.c`; it used to stop); after a failure one warning and a pause of a minute, then the same file goes on.

## Hardware facts
Pin maps, panel init, nRF frame format, ANT+ handling and eMMC behaviour come from upstream's reverse engineering of the vendor firmware
(`docs/HARDWARE.md` upstream). Facts we rely on must be re-verified on our hardware before release (docs/hardware/README.md).

## Reference only (not imported)
- `dhiwarya/C700-pro-oss` @ `5ed46b3` (GPL-3.0-or-later): "Daylight" UI, `tools/uisim`. Visual reference only.

## cJSON 1.7.18
`firmware/components/ui_engine/third_party/cJSON/{cJSON.c,cJSON.h,LICENSE}`: MIT, unmodified, copied on 2026-12-08 from `$IDF_PATH/components/json/cJSON` of the `espressif/idf:v5.4.2` image. Built with `CJSON_NESTING_LIMIT=16`.

## Application base: `app/` (2026-12-08)
Copy of `main/`, `CMakeLists.txt`, `partitions.csv`, `sdkconfig.defaults` and `sdkconfig.defaults.cc700pro` of
HighwayStar/c606-oss @ `ec9f1ee6ef88bda847091ef94180399831e63f87`, GPL-3.0-or-later. Every C file carries an `Origin:`
header stating whether it is modified. Changes: LVGL from `build/deps` (9.2.2) with `lvgl_compat.h`; no component
manager; `usb_msc.c` built with `espressif/esp_tinyusb` 1.7.6~2 and `espressif/tinyusb` (approved by the owner 2026-12-11,
fetched by `tools/fetch_tinyusb.sh` into `build/deps`, hashes pinned); Unscii font replaced by Montserrat 8.
`font_cyrillic_*.c` are generated from DejaVu Sans (licence in `app/main/DejaVu-LICENSE.txt`).
Storage changes (2026-12-08): settings and position moved from NVS to `openvelo/` (new `ov_slot.[ch]`,
`ov_store.[ch]`, ours), all other writes under `openvelo/`, ride deletion and log rotation removed, console write
commands removed, Wi-Fi credentials not stored, NVS options off. Since then the rider can
delete rides and save Wi-Fi networks, both inside `openvelo/`. Current rules in `app/README.md`.
`ui.c` shows our ride screen first (2026-12-08).
Mini menu and CC700 Pro key roles (2026-12-08): `main.c`, `ui.c`, `ride.c`, `board_cc700pro.h`. `menu.c`/`menu.h` (c606-oss settings menu) removed 2026-12-11: every screen was redrawn in `ov_pages.c`. `ov_keyflow.c`: `on_key()` of `main.c`, moved to its own file (2026-12-26) and used by the simulator too; the actions are settings (our `ov_keys.c`).
`ui.c` shows up to ten of our pages, editable box by box (2026-12-08; removed 2026-12-26: they were never shown, the data pages cover them).
`ui.c`: the drink and eat reminders (our `ov_remind.c`), a small window during a ride (2026-12-30). `stats.c`: `stats_session_ms()` reads under the lock (2026-12-30).

openvelo changes to `usb_msc.c`: USB descriptor strings; `ov_townsign_stop()` before the card is unmounted, so that the
background read of the town borders has no file open; `agnss_card_close()` for the
same reason, for the saved copy of the GPS data (2026-12-23).

## Changes of 2026-12-11 (openvelo)
- `ant.c`, `ant.h`: `ant_power_zero()` sends the ANT+ manual zero request (data page 0x01) with the device type as the frame's
  command; received power pages are also given to `ov_calib.c`. The outgoing frame is inferred from a static reading of the
  vendor firmware and has never been tried on a device.
- `ui_fonts.c`: the 12 px slot falls back to the 14 px Cyrillic font.
- `l10n_it.inc`, `l10n_ru.inc` (upstream file): the strings of the removed menu are deleted (166 each), 127 are left.

## Mapsforge tag styles (separate source)
Source: **mapsforge/mapsforge** `tag-mapping.xml`, LGPL-3.0-or-later (compatible with GPL-3.0-or-later). Build tool input only; nothing here is linked into the firmware.
| Our path | Upstream | Notes |
|---|---|---|
| `tools/maps/tag-openvelo.xml`, `tag-openvelo-light.xml`, `tag-openvelo-viaggio.xml` | `tag-mapping.xml` (mapsforge-map-writer) | tags kept/dropped for our map styles; each file has an `Origin:` comment |

- `agnss.c/.h` (modified): cache in `openvelo/cache`. 2026-12-23: a valid download is saved before the receiver is asked, so it is kept even if the receiver does not answer; `agnss_download` (no receiver) and `agnss_apply_cached` can be stopped between two steps.
- `gps.c/.h` (modified, 2026-12-23): a request for time or GPS data waits its turn while another task's is under way, instead of failing.
- `utc.c/.h` (modified, 2026-12-23): `utc_from_network`, the time that may be sent to the receiver by itself (not the nRF RTC).
- `wifi_aid.c/.h` (modified, 2026-12-16): `wifi_aid_claim` / `wifi_aid_release`, so the map download can hold the radio under the same busy flag. 2026-12-22: the link up/down events are also reported to `ov_conn`, for the status bar icon. 2026-12-23: `wifi_aid_claim` / `wifi_aid_release` removed, the radio is claimed, turned on, joined and turned off through `ov_net`. 2026-12-23: name and password are no longer passed in, the job picks the network among the saved ones (the linked one, else the strongest nearby). 2026-12-23: the network time on its own (`wifi_aid_ntp`), also for the automatic updates (`ov_autosync_esp.c`).
