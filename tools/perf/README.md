# Performance probes

`perf-probes.patch` adds log lines (INFO, tag `PERF`) to a development build. It is not part of the firmware for users.

What it logs:

- `ui_port.c`: the slowest `lv_timer_handler` and how many calls took more than 30 ms, every 5 s.
- `mapview.c`: the map render time (read, draw, fill) and how long `refresh_cb` waits on the map mutex before its `s_busy` test (over 20 ms).
- `main.c`: the free stack of the main tasks, every 5 s, next to the existing heap log.

Use:

```sh
git apply tools/perf/perf-probes.patch      # add the probes
DEV=1 tools/app_build/run.sh                # development build in build/app-dev/ (console and screen copy too)
git apply -R tools/perf/perf-probes.patch   # remove them again
make perf-patch-check                       # does the patch still apply to the current sources?
```

A build with the probes is not a release: never publish or install it as one. Numbers it prints are measured on the
device only when the build is flashed there; every write to the device needs the owner's explicit OK
(see `docs/architecture/device-safety-and-recovery.md`).

If `make perf-patch-check` fails on this patch, the code around the probes changed: add the probe lines by hand to the current
sources, then regenerate the patch with `git diff -- app/main > tools/perf/perf-probes.patch`. Do that only when the
probes are the only uncommitted change in `app/main` (commit or stash the rest first), or the patch would carry it too.
`make perf-patch-check` is not part of `make test` or `make check`: run it when you want the probes.

# Battery probes

`battery-probes.patch` writes one CSV line a minute to `openvelo/logs/battery-NNN.csv` on the device, a new file at each
start: voltage and charge, brightness, screen, page, map renders, idle share of each core, Wi-Fi, Bluetooth, GPS, ANT+ and
free internal RAM. `write_ms` is how long the interface waited for the previous line. No position, names or networks. It has not been run on a device yet.

```sh
git apply tools/perf/battery-probes.patch      # add the probes
tools/app_build/run.sh                         # the normal build: DEV=1 adds a console task that would change the result
git apply -R tools/perf/battery-probes.patch   # remove them again
python3 -B -I tools/perf/battery_report.py battery-001.csv --skip 15   # drain in %/h and mV/h, averages (--help)
```

This build goes to `build/app/`, the folder a release is made from: build again without the patch before publishing.
The probes also turn on the FreeRTOS run-time statistics, so compare only builds that both carry them. Measure without the
cable, which charges the battery, and for 2 h or more: the charge comes in whole points.

After an update of the code around them, regenerate with `git add -N app/main/ov_batprobe.c app/main/ov_batprobe.h`, then
`git diff -- app > tools/perf/battery-probes.patch`, with the probes as the only uncommitted change in `app`.
Use one patch at a time: the two together are not checked.

# Router probe

Not a patch: `app/main/ov_routeprobe.c`, compiled only with `DEV=1`. It times the router of the firmware (`ov_router.c`,
compiled a second time with counted reads) on the `.ovroads` files of the device. It reads only. Build with
`DEV=1 tools/app_build/run.sh`, then send one line on the serial console, with no ride running:

```
route bench                                  # 6 fixed searches in the province of Bergamo, road and mtb profile
route <lat> <lon> <lat> <lon> [profile 0-3]  # one search
```

Each search prints one `ROUTE` line: `result` (points; -1 no road within 100 m, -2 not reached, -3 error), metres,
`nodes` seen, tile `reads` and `kb`, `total_ms`, `io_ms` (the part spent reading), `open_ms` (open the file and find the
destination, not in the total) and `psram_low` (lowest free PSRAM seen while reading). The tile cache starts empty every
time. `ROUTE_END` gives the stack left. A search of more than 5 s may also log a task watchdog warning: it does not restart.

The same searches on a PC, to compare nodes and results (times say nothing about the device):

```sh
make router-test
build/test_ov_routeprobe FILE.ovroads bench
```
