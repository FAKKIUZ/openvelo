# openvelo host build. SPDX-License-Identifier: GPL-3.0-or-later
# make test      host unit tests (no hardware, no network)
# make sim       headless simulator screenshots (needs LVGL, see tools/fetch_lvgl.sh)
# make fw-build  ESP-IDF build in a container (never flashes)
# make budget    memory measurements in a container and QEMU (never flashes; leaves firmware/sdkconfig alone)
CC      ?= cc
BUILD   := build
CFLAGS  = -std=gnu11 -D_GNU_SOURCE -pthread -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter -Wno-error=unused-function \
           $(SANFLAGS) \
           -Isim/shim $(addprefix -I,$(wildcard firmware/components/*/include))
LDLIBS  := -lm
# Sanitizers are used when the toolchain can link them (SAN=0 disables, SAN=1 forces).
SAN     ?= auto
ifeq ($(SAN),auto)
SAN := $(shell echo 'int main(void){return 0;}' | $(CC) -x c - -fsanitize=address,undefined -o /dev/null >/dev/null 2>&1 && echo 1 || echo 0)
endif
ifeq ($(SAN),1)
SANFLAGS := -fsanitize=address,undefined -fno-sanitize-recover=undefined
else
SANFLAGS :=
$(info note: sanitizers unavailable or disabled (SAN=$(SAN)); building tests without them)
endif

LIB_SRCS := $(wildcard firmware/components/activity/src/*.c firmware/components/geo/src/*.c firmware/components/core/src/*.c firmware/components/nav/src/*.c) sim/shim/shim.c
TESTS    := test_fit_roundtrip test_stats test_mapfile_errors test_datasource test_datasource_mt test_ovroute test_nrf_decode
HDRS     := $(wildcard firmware/components/*/include/*.h sim/shim/*.h sim/shim/*/*.h)
FW_VERSION := $(shell sed -n 's/^set(PROJECT_VER "\(.*\)")$$/\1/p' firmware/CMakeLists.txt)
UP_TESTS := test_map_zoom test_map_header
# upstream tests link only the module they exercise
up_srcs_test_map_zoom   := firmware/components/geo/src/map_zoom.c
up_srcs_test_map_header := firmware/components/geo/src/map_header.c

# make route-test  .ovroute generator, C reader and GPX fallback against each other, live climb replays (part of `make test`)
.PHONY: models-fit-test cell-test theme-zone-test nav-test rideroute-test datapage-test climbprof-test routeprof-test zonebar-test graph-test turncell-test turn-page-test back-page-test graph-page-test laps-page-test keys-page-test bar-page-test remind-page-test backwards-page-test elev-page-test climbauto-page-test phone-page-test editor-page-test newver-page-test first-run-page-test download-key-test receive-page-test phone-script-test mapdraw-test roads-test android-test elev-test fit-test fitread-test route-test size-test scan-test track-test perf-patch-check test sim check san policy gen gen-check tsan fw-build budget clean
test: $(addprefix $(BUILD)/,$(TESTS) $(UP_TESTS)) route-test slot-test store-test climb-c-test climb-app-test towns-test townsign-test upload-test turns-test back-test router-test recover-test bikes-test autobl-test actpages-test config-test first-store-test climbpage-test grid-test fieldfmt-test beep-test boot-test keys-test season-test logfiles-test climbauto-test eta-test remind-test hist-test ride-time-test health-test tracklog-test clock-test totcache-test notify-test notify-wire-test blebond-test ancs-test ble-test conn-test net-test netkeep-test autosync-test newver-test agnss-test autosync-esp-test gps-aid-test utc-test radio-test size-test scan-test track-test elev-test fit-test fitread-test
	@set -e; for t in $(TESTS) $(UP_TESTS); do $(BUILD)/$$t; done

$(BUILD)/ovdump: test/nav/ovdump.c $(LIB_SRCS) $(HDRS) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $< $(LIB_SRCS) $(LDLIBS)

$(BUILD)/test_ov_slot: test/app/test_ov_slot.c app/main/ov_slot.c app/main/ov_slot.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_slot.c app/main/ov_slot.c

slot-test: $(BUILD)/test_ov_slot
	$(BUILD)/test_ov_slot $(BUILD)

# ov_store.c on a folder of the PC in place of the card
$(BUILD)/test_ov_store: test/app/test_ov_store.c app/main/ov_store.c app/main/ov_store.h app/main/ov_slot.c app/main/ov_slot.h | $(BUILD)
	$(CC) -Isim/app/shim $(CFLAGS) -Iapp/main -Wl,--wrap=fopen,--wrap=mkdir,--wrap=stat,--wrap=remove,--wrap=rmdir -o $@ test/app/test_ov_store.c app/main/ov_store.c app/main/ov_slot.c

store-test: $(BUILD)/test_ov_store
	$(BUILD)/test_ov_store $(BUILD)/store_test

$(BUILD)/climbdump: test/nav/climbdump.c firmware/components/nav/src/ovclimb.c firmware/components/nav/include/ovclimb.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ test/nav/climbdump.c firmware/components/nav/src/ovclimb.c

climb-c-test: $(BUILD)/climbdump
	python3 -B -I test/nav/test_climb_c.py $(BUILD)/climbdump

CLIMB_SRCS := app/main/ov_climb.c firmware/components/nav/src/ovclimb.c firmware/components/nav/src/ovgpx.c firmware/components/nav/src/ovutil.c sim/shim/shim.c
$(BUILD)/test_ov_climb: test/app/test_ov_climb.c app/main/ov_climb.h $(CLIMB_SRCS) | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_climb.c $(CLIMB_SRCS) $(LDLIBS) -lm

$(BUILD)/test_ov_router: test/app/test_ov_router.c app/main/ov_router.c app/main/ov_router.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_router.c app/main/ov_router.c $(LDLIBS)

$(BUILD)/test_ov_recover: test/app/test_ov_recover.c app/main/ov_recover.c app/main/ov_recover.h app/main/fit.c app/main/fit.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -Isim/app/shim -o $@ test/app/test_ov_recover.c app/main/ov_recover.c app/main/fit.c

recover-test: $(BUILD)/test_ov_recover
	$(BUILD)/test_ov_recover

# do the probe patches in tools/perf/ still apply, each by itself? (not part of `make test`: they are development tools)
perf-patch-check:
	git apply --check tools/perf/perf-probes.patch
	git apply --check tools/perf/battery-probes.patch
	python3 -B -I tools/perf/battery_report.py --selftest

size-test:
	python3 -B -I test/app/test_size_tool.py

ROUTE_SCAN_SRCS := app/main/route.c app/main/ov_vroute.c app/main/mapfile.c app/main/fitread.c sim/shim/shim.c
$(BUILD)/test_route_scan: test/app/test_route_scan.c app/main/route.h $(ROUTE_SCAN_SRCS) | $(BUILD)
	$(CC) -O1 -g -std=gnu11 -D_GNU_SOURCE -pthread -w -include stdio.h -include stdlib.h -include esp_heap_caps.h -Isim/app/shim -Isim/shim -Iapp/main $(addprefix -I,$(wildcard firmware/components/*/include)) -Wl,--wrap=fopen,--wrap=opendir,--wrap=stat -o $@ test/app/test_route_scan.c $(ROUTE_SCAN_SRCS) $(LDLIBS) -lz

scan-test: $(BUILD)/test_route_scan
	mkdir -p $(BUILD)/scan_test
	$(BUILD)/test_route_scan $(BUILD)/scan_test

# the test includes route.c
$(BUILD)/test_route_track: test/app/test_route_track.c app/main/route.h $(ROUTE_SCAN_SRCS) | $(BUILD)
	$(CC) -O1 -g -std=gnu11 $(SANFLAGS) -D_GNU_SOURCE -pthread -w -include stdio.h -include stdlib.h -include esp_heap_caps.h -Isim/app/shim -Isim/shim -Iapp/main $(addprefix -I,$(wildcard firmware/components/*/include)) -Wl,--wrap=fopen -o $@ test/app/test_route_track.c $(filter-out app/main/route.c,$(ROUTE_SCAN_SRCS)) $(LDLIBS) -lz

track-test: $(BUILD)/test_route_track
	mkdir -p $(BUILD)/track_test
	$(BUILD)/test_route_track $(BUILD)/track_test

elev-test: $(BUILD)/test_ov_elev
	$(BUILD)/test_ov_elev

$(BUILD)/test_ov_elev: test/app/test_ov_elev.c app/main/ov_elev.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_elev.c

fit-test: $(BUILD)/test_ov_fit
	$(BUILD)/test_ov_fit

$(BUILD)/test_fitread: test/app/test_fitread.c app/main/fitread.h app/main/fitread.c sim/shim/shim.c | $(BUILD)
	$(CC) -O1 -g -std=gnu11 -D_GNU_SOURCE -w -include stdio.h -include stdlib.h -include esp_heap_caps.h -Isim/app/shim -Isim/shim -Iapp/main -o $@ test/app/test_fitread.c app/main/fitread.c sim/shim/shim.c $(LDLIBS) -lz

fitread-test: $(BUILD)/test_fitread
	mkdir -p $(BUILD)/fitread_test
	$(BUILD)/test_fitread $(BUILD)/fitread_test

$(BUILD)/test_ov_fit: test/app/test_ov_fit.c app/main/ov_fit.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_fit.c

back-test: $(BUILD)/test_ov_back
	$(BUILD)/test_ov_back

$(BUILD)/test_ov_back: test/app/test_ov_back.c app/main/ov_back.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_back.c

router-test: $(BUILD)/test_ov_router
	python3 -B test/app/test_ov_router.py $(BUILD)/test_ov_router $(BUILD)

turns-test: $(BUILD)/test_ov_turns
	$(BUILD)/test_ov_turns

$(BUILD)/test_ov_turns: test/app/test_ov_turns.c app/main/ov_turns.c app/main/ov_turns.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_turns.c app/main/ov_turns.c -lm

towns-test: $(BUILD)/test_ov_towns
	$(BUILD)/test_ov_towns

$(BUILD)/test_ov_townsign: test/app/test_ov_townsign.c app/main/ov_townsign.c app/main/ov_townsign.h app/main/ov_beep.h app/main/ov_towns.h app/main/ride.h | $(BUILD)
	$(CC) -Itest/app/stub -Iapp/main -Isim/app/shim $(CFLAGS) -D_GNU_SOURCE -o $@ test/app/test_ov_townsign.c

townsign-test: $(BUILD)/test_ov_townsign
	$(BUILD)/test_ov_townsign

$(BUILD)/test_ov_autobl: test/app/test_ov_autobl.c app/main/ov_autobl.c app/main/ov_autobl.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_autobl.c app/main/ov_autobl.c -lm

autobl-test: $(BUILD)/test_ov_autobl
	$(BUILD)/test_ov_autobl

$(BUILD)/test_ov_bikes: test/app/test_ov_bikes.c app/main/ov_bikes.c app/main/ov_bikes.h | $(BUILD)
	$(CC) $(CFLAGS) -Itest/app/stub -Iapp/main -Isim/app/shim -o $@ test/app/test_ov_bikes.c app/main/ov_bikes.c

bikes-test: $(BUILD)/test_ov_bikes
	$(BUILD)/test_ov_bikes

$(BUILD)/test_ov_actpages: test/app/test_ov_actpages.c app/main/ov_actpages.c app/main/ov_actpages.h app/main/ov_fieldfmt.c app/main/ov_grid.c | $(BUILD)
	$(CC) $(CFLAGS) -Itest/app/stub -Iapp/main -Isim/shim -Isim/app/shim -o $@ test/app/test_ov_actpages.c app/main/ov_actpages.c app/main/ov_fieldfmt.c app/main/ov_grid.c

actpages-test: $(BUILD)/test_ov_actpages
	$(BUILD)/test_ov_actpages

CFG_T := app/main/config.c app/main/ov_keys.c app/main/ov_actpages.c app/main/ov_fieldfmt.c app/main/ov_grid.c
$(BUILD)/test_config_load: test/app/test_config_load.c $(CFG_T) app/main/config.h app/main/ov_actpages.h | $(BUILD)
	$(CC) $(CFLAGS) -Wno-type-limits -Itest/app/stub -Iapp/main -Isim/shim -Isim/app/shim -o $@ test/app/test_config_load.c $(CFG_T)

config-test: $(BUILD)/test_config_load
	$(BUILD)/test_config_load

$(BUILD)/test_first_store: test/app/test_first_store.c $(CFG_T) app/main/ov_profile.c app/main/ov_bikes.c app/main/ov_profile.h app/main/config.h app/main/ov_actpages.h | $(BUILD)
	$(CC) $(CFLAGS) -Wno-type-limits -Itest/app/stub -Iapp/main -Isim/shim -Isim/app/shim -o $@ test/app/test_first_store.c $(CFG_T) app/main/ov_profile.c app/main/ov_bikes.c

first-store-test: $(BUILD)/test_first_store
	$(BUILD)/test_first_store

$(BUILD)/test_ov_climbpage: test/app/test_ov_climbpage.c app/main/ov_climbpage.c app/main/ov_climbpage.h app/main/ov_fieldfmt.c app/main/ov_grid.c | $(BUILD)
	$(CC) $(CFLAGS) -Itest/app/stub -Iapp/main -Isim/shim -Isim/app/shim -o $@ test/app/test_ov_climbpage.c app/main/ov_climbpage.c app/main/ov_fieldfmt.c app/main/ov_grid.c

climbpage-test: $(BUILD)/test_ov_climbpage
	$(BUILD)/test_ov_climbpage

$(BUILD)/test_ov_beep: test/app/test_ov_beep.c app/main/ov_beep.c app/main/ov_beep.h | $(BUILD)
	$(CC) $(CFLAGS) -Itest/app/stub -Iapp/main -Isim/shim -Isim/app/shim -o $@ test/app/test_ov_beep.c app/main/ov_beep.c

beep-test: $(BUILD)/test_ov_beep
	$(BUILD)/test_ov_beep

$(BUILD)/test_ov_boot: test/app/test_ov_boot.c app/main/ov_boot.c app/main/ov_boot.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_boot.c app/main/ov_boot.c

boot-test: $(BUILD)/test_ov_boot
	$(BUILD)/test_ov_boot

$(BUILD)/test_ov_keys: test/app/test_ov_keys.c app/main/ov_keys.c app/main/ov_keys.h app/main/config.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -Isim/shim -Isim/app/shim -o $@ test/app/test_ov_keys.c app/main/ov_keys.c

keys-test: $(BUILD)/test_ov_keys
	$(BUILD)/test_ov_keys

$(BUILD)/test_ov_season: test/app/test_ov_season.c app/main/ov_season.c app/main/ov_season.h | $(BUILD)
	$(CC) $(CFLAGS) -D_GNU_SOURCE -Iapp/main -o $@ test/app/test_ov_season.c app/main/ov_season.c

season-test: $(BUILD)/test_ov_season
	$(BUILD)/test_ov_season

# -Dunlink: the test decides when a file cannot be deleted
$(BUILD)/test_ov_logfiles: test/app/test_ov_logfiles.c app/main/ov_logfiles.c app/main/ov_logfiles.h | $(BUILD)
	$(CC) $(CFLAGS) -D_GNU_SOURCE -Dunlink=test_unlink -Iapp/main -o $@ test/app/test_ov_logfiles.c app/main/ov_logfiles.c

# the writer of the log; the test includes dbglog.c
$(BUILD)/test_dbglog: test/app/test_dbglog.c app/main/dbglog.c app/main/dbglog.h app/main/ov_logfiles.c app/main/ov_logfiles.h test/app/stub/esp_system.h test/app/stub/driver/usb_serial_jtag.h | $(BUILD)
	$(CC) -Itest/app/stub -Iapp/main -Isim/app/shim $(CFLAGS) -D_GNU_SOURCE -o $@ test/app/test_dbglog.c app/main/ov_logfiles.c

logfiles-test: $(BUILD)/test_ov_logfiles $(BUILD)/test_dbglog
	$(BUILD)/test_ov_logfiles
	$(BUILD)/test_dbglog

$(BUILD)/test_ov_climbauto: test/app/test_ov_climbauto.c app/main/ov_climbauto.c app/main/ov_climbauto.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_climbauto.c app/main/ov_climbauto.c

climbauto-test: $(BUILD)/test_ov_climbauto
	$(BUILD)/test_ov_climbauto

$(BUILD)/test_ov_eta: test/app/test_ov_eta.c app/main/ov_eta.c app/main/ov_eta.h app/main/units.c app/main/units.h app/main/route.h | $(BUILD)
	$(CC) -Isim/app/shim $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_eta.c app/main/ov_eta.c app/main/units.c -lm

eta-test: $(BUILD)/test_ov_eta
	$(BUILD)/test_ov_eta

$(BUILD)/test_ov_remind: test/app/test_ov_remind.c app/main/ov_remind.c app/main/ov_remind.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_remind.c app/main/ov_remind.c

remind-test: $(BUILD)/test_ov_remind
	$(BUILD)/test_ov_remind

$(BUILD)/test_ov_hist: test/app/test_ov_hist.c app/main/ov_hist.c app/main/ov_hist.h app/main/stats.c app/main/stats.h | $(BUILD)
	$(CC) -Iapp/main -Isim/app/shim $(CFLAGS) -D_GNU_SOURCE -o $@ test/app/test_ov_hist.c app/main/ov_hist.c app/main/stats.c -lm

# fields.c reads every part of the ride: what the test does not call stays undefined, and a call to it stops the test
$(BUILD)/test_fields: test/app/test_fields.c test/app/lvstub/lvgl.h app/main/fields.c app/main/fields.h app/main/ov_hist.h | $(BUILD)
	$(CC) -Iapp/main -Isim/app/shim -Itest/app/lvstub $(CFLAGS) -D_GNU_SOURCE -no-pie -Wl,--unresolved-symbols=ignore-all -o $@ test/app/test_fields.c app/main/fields.c -lm

hist-test: $(BUILD)/test_ov_hist $(BUILD)/test_fields
	$(BUILD)/test_ov_hist
	$(BUILD)/test_fields

$(BUILD)/test_ride_time: test/app/test_ride_time.c app/main/ride.c app/main/stats.c app/main/ov_hist.c app/main/ride.h app/main/stats.h app/main/ov_hist.h | $(BUILD)
	$(CC) -Iapp/main -Isim/app/shim $(CFLAGS) -D_GNU_SOURCE -o $@ test/app/test_ride_time.c app/main/ride.c app/main/stats.c app/main/ov_hist.c -lm

ride-time-test: $(BUILD)/test_ride_time
	$(BUILD)/test_ride_time

$(BUILD)/test_health: test/app/test_health.c app/main/health.c app/main/health.h app/main/stats.c app/main/stats.h | $(BUILD)
	$(CC) -Iapp/main -Isim/app/shim $(CFLAGS) -D_GNU_SOURCE -o $@ test/app/test_health.c app/main/health.c app/main/stats.c -lm

health-test: $(BUILD)/test_health
	$(BUILD)/test_health

$(BUILD)/test_tracklog: test/app/test_tracklog.c app/main/tracklog.c app/main/tracklog.h app/main/ov_recover.h test/app/stub/esp_mac.h | $(BUILD)
	$(CC) -Itest/app/stub -Iapp/main -Isim/app/shim $(CFLAGS) -Wno-stringop-truncation -o $@ test/app/test_tracklog.c app/main/tracklog.c -lm

tracklog-test: $(BUILD)/test_tracklog
	$(BUILD)/test_tracklog

$(BUILD)/test_ov_clock: test/app/test_ov_clock.c app/main/ov_clock.c app/main/ov_clock.h | $(BUILD)
	$(CC) $(CFLAGS) -D_GNU_SOURCE -Itest/app/stub -Iapp/main -Isim/shim -Isim/app/shim -Wl,--wrap=time,--wrap=settimeofday -o $@ test/app/test_ov_clock.c app/main/ov_clock.c

clock-test: $(BUILD)/test_ov_clock
	$(BUILD)/test_ov_clock

$(BUILD)/test_ov_totcache: test/app/test_ov_totcache.c app/main/ov_totcache.c app/main/ov_totcache.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_totcache.c app/main/ov_totcache.c -lm

totcache-test: $(BUILD)/test_ov_totcache
	$(BUILD)/test_ov_totcache

$(BUILD)/test_ov_notify: test/app/test_ov_notify.c app/main/ov_notify.c app/main/ov_notify.h app/main/ov_czech.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_notify.c app/main/ov_notify.c

notify-test: $(BUILD)/test_ov_notify
	$(BUILD)/test_ov_notify

$(BUILD)/test_ov_notify_wire: test/app/test_ov_notify_wire.c app/main/ov_notify_wire.c app/main/ov_notify_wire.h app/main/ov_notify.c app/main/ov_notify.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_notify_wire.c app/main/ov_notify_wire.c app/main/ov_notify.c

notify-wire-test: $(BUILD)/test_ov_notify_wire
	$(BUILD)/test_ov_notify_wire

# Kotlin encoder of the Android app; needs the tools and the container outside the repo (android/README.md), so not part of `make test`
android-test:
	android/test.sh

$(BUILD)/test_ov_blebond: test/app/test_ov_blebond.c app/main/ov_blebond.c app/main/ov_blebond.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_blebond.c app/main/ov_blebond.c

blebond-test: $(BUILD)/test_ov_blebond
	$(BUILD)/test_ov_blebond

$(BUILD)/test_ov_ancs: test/app/test_ov_ancs.c app/main/ov_ancs.c app/main/ov_ancs.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_ancs.c app/main/ov_ancs.c

ancs-test: $(BUILD)/test_ov_ancs
	$(BUILD)/test_ov_ancs

# ov_ble.c against a fake NimBLE: a copy of the file, next to stand-ins for every header it asks the ESP-IDF for
BLE_FAKE := $(BUILD)/blefake
BLE_FAKE_H := nimble/nimble_port.h nimble/nimble_port_freertos.h host/ble_hs.h host/util/util.h services/gap/ble_svc_gap.h \
              services/gatt/ble_svc_gatt.h store/config/ble_store_config.h freertos/FreeRTOS.h freertos/task.h esp_heap_caps.h ui.h ov_store.h
$(BUILD)/test_ov_ble: test/app/test_ov_ble.c test/app/fake_nimble.h app/main/ov_ble.c app/main/ov_ble.h app/main/ov_blebond.c app/main/ov_blebond.h app/main/ov_ancs.c app/main/ov_ancs.h app/main/ov_conn.c app/main/ov_conn.h | $(BUILD)
	@for h in $(BLE_FAKE_H); do mkdir -p $(BLE_FAKE)/$$(dirname $$h); echo '#include "fake_nimble.h"' > $(BLE_FAKE)/$$h; done
	cp app/main/ov_ble.c $(BLE_FAKE)/ov_ble_copy.c
	$(CC) $(CFLAGS) -DOV_BLE -I$(BLE_FAKE) -Itest/app -Iapp/main -o $@ test/app/test_ov_ble.c app/main/ov_blebond.c app/main/ov_ancs.c app/main/ov_conn.c

ble-test: $(BUILD)/test_ov_ble
	$(BUILD)/test_ov_ble

# the page that forgets the phone and the automatic updates row of Connections, in the firmware simulator (about a minute; needs build/deps/lvgl and build/preview/lv_conf.h)
phone-page-test:
	sh sim/app/build.sh
	python3 -B sim/app/phone_page_test.py

# where each tap of the data page editor leads, in the firmware simulator (about a minute; needs the same as phone-page-test)
editor-page-test:
	sh sim/app/build.sh
	python3 -B sim/app/editor_page_test.py

# the next turn cell on a page of the ride, with the directions on and off, in the firmware simulator (under a minute; needs the same as phone-page-test)
turn-page-test:
	sh sim/app/build.sh
	python3 -B sim/app/turn_page_test.py

# the yellow card of the way back: arrow and words when the line starts behind, far from its turn and near it, in the firmware simulator (about 90 seconds)
back-page-test:
	sh sim/app/build.sh
	python3 -B sim/app/back_page_test.py

# the status bar with everything on fits the screen, in the firmware simulator (about 20 seconds)
bar-page-test:
	sh sim/app/build.sh
	python3 -B sim/app/bar_page_test.py

# the drink and eat reminders in a ride: window, sound, pause and the wait near a turn, in the firmware simulator (about 100 seconds)
remind-page-test:
	sh sim/app/build.sh
	python3 -B sim/app/remind_page_test.py

# the keys on Home, in the settings, during a ride and paused, in the firmware simulator (about 30 seconds)
keys-page-test:
	sh sim/app/build.sh
	python3 -B sim/app/keys_page_test.py

# a loop ridden into a second lap: the arrival notice at the end of each, in the firmware simulator (about 80 seconds)
laps-page-test:
	sh sim/app/build.sh
	python3 -B sim/app/laps_page_test.py

# a climb ridden the wrong way, in the firmware simulator: the strip, and the climb page that stays closed (about 90 seconds)
backwards-page-test:
	sh sim/app/build.sh
	python3 -B sim/app/backwards_page_test.py

# the page of a route and of a ride (elevation chart, file that cannot be read) and the choice of a route for an activity,
# in the firmware simulator (about a minute)
elev-page-test:
	sh sim/app/build.sh
	python3 -B sim/app/elev_page_test.py

# the climb page over a pause, a short detour and a change of route, in the firmware simulator (about a minute)
climbauto-page-test:
	sh sim/app/build.sh
	python3 -B sim/app/climbauto_page_test.py

# a graph chosen in the editor, then in a ride and in pause, in the firmware simulator (about a minute; needs the same as phone-page-test)
graph-page-test:
	sh sim/app/build.sh
	python3 -B sim/app/graph_page_test.py

# when the window of a new version opens over Home, and when it must not, in the firmware simulator (under a minute; needs the same as phone-page-test)
newver-page-test:
	sh sim/app/build.sh
	python3 -B sim/app/newver_page_test.py

# preparing the storage keeps what was set before it, in the firmware simulator (about a minute; needs the same as phone-page-test)
first-run-page-test:
	sh sim/app/build.sh
	python3 -B sim/app/first_run_page_test.py

# the keys while a map or an update downloads, and what the page says before, in the firmware simulator (under a minute; needs the same as phone-page-test)
download-key-test:
	sh sim/app/build.sh
	python3 -B sim/app/download_key_test.py

# routes from the phone, during a paused ride and before one, in the firmware simulator (under a minute; needs the same as phone-page-test)
receive-page-test:
	sh sim/app/build.sh
	python3 -B sim/app/receive_page_test.py

# the script of the phone page in both languages, run by Node (already on the PC, not a dependency of the project; not part of `make check`)
phone-script-test: | $(BUILD)
	printf '#include <stdio.h>\n#include "ov_upload_page.inc"\nint main(int c, char **v) { (void)v; puts(c > 1 ? k_page_en : k_page_it); return 0; }\n' > $(BUILD)/phone_page.c
	$(CC) -Iapp/main -o $(BUILD)/phone_page $(BUILD)/phone_page.c
	$(BUILD)/phone_page > $(BUILD)/phone_it.html
	$(BUILD)/phone_page en > $(BUILD)/phone_en.html
	node test/app/phone_page_script.js $(BUILD)/phone_it.html $(BUILD)/phone_en.html

$(BUILD)/test_ov_conn: test/app/test_ov_conn.c app/main/ov_conn.c app/main/ov_conn.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_conn.c app/main/ov_conn.c

conn-test: $(BUILD)/test_ov_conn
	$(BUILD)/test_ov_conn

$(BUILD)/test_ov_net: test/app/test_ov_net.c app/main/ov_net.c app/main/ov_net.h | $(BUILD)
	$(CC) $(CFLAGS) -pthread -Iapp/main -o $@ test/app/test_ov_net.c app/main/ov_net.c

net-test: $(BUILD)/test_ov_net
	$(BUILD)/test_ov_net

$(BUILD)/test_ov_netkeep: test/app/test_ov_netkeep.c app/main/ov_netkeep.c app/main/ov_netkeep.h app/main/ov_wifi.c app/main/ov_wifi.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_netkeep.c app/main/ov_netkeep.c app/main/ov_wifi.c

$(BUILD)/test_ov_wifi_store: test/app/test_ov_wifi_store.c app/main/ov_wifi_store.c app/main/ov_wifi.c app/main/ov_wifi.h app/main/ov_store.h | $(BUILD)
	$(CC) -Isim/app/shim $(CFLAGS) -pthread -Iapp/main -o $@ test/app/test_ov_wifi_store.c app/main/ov_wifi_store.c app/main/ov_wifi.c

netkeep-test: $(BUILD)/test_ov_netkeep $(BUILD)/test_ov_wifi_store $(BUILD)/test_ov_netkeep_mt
	$(BUILD)/test_ov_netkeep
	$(BUILD)/test_ov_netkeep_mt
	$(BUILD)/test_ov_wifi_store

$(BUILD)/test_ov_autosync: test/app/test_ov_autosync.c app/main/ov_autosync.c app/main/ov_autosync.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_autosync.c app/main/ov_autosync.c

autosync-test: $(BUILD)/test_ov_autosync
	$(BUILD)/test_ov_autosync

NEWVER_DEP := app/main/ov_update.c app/main/ov_mapdl.c app/main/ov_sha256.c app/main/ov_mapfiles.c
$(BUILD)/test_ov_newver: test/app/test_ov_newver.c app/main/ov_newver.c app/main/ov_newver.h app/main/ov_update.h app/main/ov_store.h $(NEWVER_DEP) | $(BUILD)
	$(CC) -Isim/app/shim $(CFLAGS) -pthread -D_GNU_SOURCE -Iapp/main -I$(CJSON) -o $@ test/app/test_ov_newver.c $(NEWVER_DEP) $(CJSON)/cJSON.c $(LDLIBS)

newver-test: $(BUILD)/test_ov_newver
	$(BUILD)/test_ov_newver

# agnss.c (included by the test) with a fake server and receiver; the saved copy is in a folder of the PC
AGNSS_FAKE := $(BUILD)/agnssfake
$(BUILD)/test_agnss: test/app/test_agnss.c app/main/agnss.c app/main/agnss.h app/main/epo.c app/main/epo.h sim/shim/shim.c | $(BUILD)
	@mkdir -p $(AGNSS_FAKE)/freertos $(BUILD)/agnss_test; for h in esp_http_client.h esp_crt_bundle.h freertos/FreeRTOS.h freertos/task.h; do echo '/* in test_agnss.c */' > $(AGNSS_FAKE)/$$h; done
	$(CC) -I$(AGNSS_FAKE) -Iapp/main $(CFLAGS) -Isim/app/shim -DTEST_CACHE='"$(BUILD)/agnss_test"' -o $@ test/app/test_agnss.c app/main/epo.c sim/shim/shim.c

agnss-test: $(BUILD)/test_agnss
	$(BUILD)/test_agnss

# the task of the automatic updates (included by the test); it uses the stand-in headers of test_ov_radio
$(BUILD)/test_ov_autosync_esp: test/app/test_ov_autosync_esp.c app/main/ov_autosync_esp.c app/main/ov_autosync_esp.h app/main/ov_autosync.c app/main/ov_autosync.h app/main/ov_net.c app/main/ov_net.h app/main/agnss.h app/main/wifi_aid.h app/main/ov_mapdl.h app/main/ov_mapdl_esp.h app/main/ov_newver.h app/main/ov_update.h app/main/ov_update_sig.h test/app/fake_wifi.h $(BUILD)/test_ov_radio
	$(CC) -I$(BUILD)/wififake -Iapp/main $(CFLAGS) -Itest/app -o $@ test/app/test_ov_autosync_esp.c app/main/ov_autosync.c app/main/ov_net.c

autosync-esp-test: $(BUILD)/test_ov_autosync_esp
	$(BUILD)/test_ov_autosync_esp

# the requests to the receiver in gps.c (included by the test), on a clock moved by hand
GPSAID_FAKE := $(BUILD)/gpsaidfake
$(BUILD)/test_gps_aid: test/app/test_gps_aid.c app/main/gps.c app/main/gps.h app/main/gps_aid_protocol.c app/main/epo.c sim/shim/shim.c | $(BUILD)
	@mkdir -p $(GPSAID_FAKE)/freertos $(GPSAID_FAKE)/driver; for h in freertos/FreeRTOS.h freertos/task.h freertos/semphr.h freertos/queue.h freertos/event_groups.h driver/uart.h esp_check.h; do echo '/* in test_gps_aid.c */' > $(GPSAID_FAKE)/$$h; done
	$(CC) -I$(GPSAID_FAKE) -Iapp/main $(CFLAGS) -Isim/app/shim -o $@ test/app/test_gps_aid.c app/main/gps_aid_protocol.c app/main/epo.c sim/shim/shim.c

$(BUILD)/test_utc: test/app/test_utc.c app/main/utc.c app/main/utc.h app/main/gps.h sim/shim/shim.c | $(BUILD)
	$(CC) -Isim/app/shim -Iapp/main $(CFLAGS) -o $@ test/app/test_utc.c app/main/utc.c sim/shim/shim.c

utc-test: $(BUILD)/test_utc
	$(BUILD)/test_utc

gps-aid-test: $(BUILD)/test_gps_aid
	$(BUILD)/test_gps_aid

# ov_net_esp.c, ov_scan.c, wifi_aid.c, ov_mapnet.c, ov_upload.c and ov_netkeep_esp.c against a fake Wi-Fi: stand-ins for every ESP-IDF header they use
WIFI_FAKE := $(BUILD)/wififake
WIFI_FAKE_H := freertos/FreeRTOS.h freertos/task.h freertos/event_groups.h esp_event.h esp_netif.h esp_netif_sntp.h esp_wifi.h esp_log.h esp_heap_caps.h \
               esp_app_desc.h esp_system.h esp_vfs_fat.h driver/sdmmc_host.h lvgl.h \
               esp_http_server.h esp_random.h
RADIO_SRCS := app/main/ov_scan.c app/main/wifi_aid.c app/main/ov_mapnet.c app/main/ov_upload.c app/main/ov_net.c app/main/ov_net_esp.c \
              app/main/ov_wifi.c app/main/ov_form.c app/main/ov_upload_name.c app/main/ov_netkeep.c app/main/ov_netkeep_esp.c
$(BUILD)/test_ov_radio: test/app/test_ov_radio.c test/app/fake_wifi.h $(RADIO_SRCS) app/main/ov_scan.h app/main/wifi_aid.h app/main/ov_mapnet.h app/main/ov_upload.h app/main/ov_upload_page.inc app/main/ov_mapdl.h app/main/ov_update.h app/main/ov_newver.h app/main/utc.h app/main/ov_net.h app/main/ov_netkeep.h app/main/ov_netkeep_esp.h app/main/ov_wifi.h app/main/ov_form.h app/main/ov_czech.h app/main/ov_conn.h app/main/ride.h app/main/route.h | $(BUILD)
	@for h in $(WIFI_FAKE_H); do mkdir -p $(WIFI_FAKE)/$$(dirname $$h); echo '#include "fake_wifi.h"' > $(WIFI_FAKE)/$$h; done
	$(CC) -I$(WIFI_FAKE) -Iapp/main $(CFLAGS) -Wno-format-truncation -Itest/app -Wl,--wrap=fopen,--wrap=stat,--wrap=unlink,--wrap=rename -o $@ test/app/test_ov_radio.c $(RADIO_SRCS)

# the task of the idle link with real threads (also in tsan); it includes ov_netkeep_esp.c. The stand-in headers are those of test_ov_radio.
NETKEEP_MT := test/app/test_ov_netkeep_mt.c app/main/ov_net.c app/main/ov_netkeep.c app/main/ov_wifi.c
NETKEEP_MT_DEP := $(NETKEEP_MT) app/main/ov_netkeep_esp.c app/main/ov_netkeep_esp.h app/main/ov_netkeep.h app/main/ov_net.h app/main/ov_wifi.h test/app/fake_wifi.h $(BUILD)/test_ov_radio
NETKEEP_MT_CC = $(CC) -I$(WIFI_FAKE) -Iapp/main $(CFLAGS) -Itest/app
$(BUILD)/test_ov_netkeep_mt: $(NETKEEP_MT_DEP) | $(BUILD)
	$(NETKEEP_MT_CC) -o $@ $(NETKEEP_MT)

$(BUILD)/tsan_netkeep: $(NETKEEP_MT_DEP) | $(BUILD)
	$(NETKEEP_MT_CC) -fsanitize=thread -o $@ $(NETKEEP_MT)

$(BUILD)/tsan_netkeep_noalive: $(NETKEEP_MT_DEP) | $(BUILD)
	$(NETKEEP_MT_CC) -fsanitize=thread -DOV_TEST_NO_ALIVE -o $@ $(NETKEEP_MT)

radio-test: $(BUILD)/test_ov_radio
	$(BUILD)/test_ov_radio

$(BUILD)/test_ov_grid: test/app/test_ov_grid.c app/main/ov_grid.c app/main/ov_grid.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_grid.c app/main/ov_grid.c

grid-test: $(BUILD)/test_ov_grid
	$(BUILD)/test_ov_grid

$(BUILD)/test_ov_fieldfmt: test/app/test_ov_fieldfmt.c app/main/ov_fieldfmt.c app/main/ov_fieldfmt.h app/main/ov_grid.c app/main/ov_grid.h app/main/fields.h | $(BUILD)
	$(CC) $(CFLAGS) -Itest/app/stub -Iapp/main -Isim/shim -Isim/app/shim -o $@ test/app/test_ov_fieldfmt.c app/main/ov_fieldfmt.c app/main/ov_grid.c

fieldfmt-test: $(BUILD)/test_ov_fieldfmt
	$(BUILD)/test_ov_fieldfmt

$(BUILD)/test_ov_towns: test/app/test_ov_towns.c app/main/ov_towns.c app/main/ov_towns.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_towns.c app/main/ov_towns.c -lm

upload-test: $(BUILD)/test_ov_tr_fit $(BUILD)/test_mapnames_fold $(BUILD)/test_mapnames_place $(BUILD)/test_mapfile_poi $(BUILD)/test_ov_mapdl $(BUILD)/test_ov_mapdl_esp $(BUILD)/test_ov_update $(BUILD)/test_ov_update_write $(BUILD)/test_ov_mapfiles $(BUILD)/test_ov_upload $(BUILD)/test_ov_form $(BUILD)/test_ov_wifi $(BUILD)/test_ov_t9 $(BUILD)/test_ov_calib
	$(BUILD)/test_ov_tr_fit
	$(BUILD)/test_mapnames_fold
	$(BUILD)/test_mapnames_place
	$(BUILD)/test_mapfile_poi
	$(BUILD)/test_ov_mapdl
	$(BUILD)/test_ov_mapdl_esp
	$(BUILD)/test_ov_update
	$(BUILD)/test_ov_update_write
	$(BUILD)/test_ov_mapfiles
	$(BUILD)/test_ov_upload
	$(BUILD)/test_ov_form
	$(BUILD)/test_ov_wifi
	$(BUILD)/test_ov_t9
	$(BUILD)/test_ov_calib
	python3 -B -I test/app/test_ov_tr.py
	python3 -B -I test/app/test_l10n.py
	python3 -B -I test/app/test_map_catalog.py
	python3 -B -I test/app/test_map_tags.py
	python3 -B -I test/app/test_release_fw.py

# ov_mapdl_esp.c (included by the test) with a fake server
MAPDLESP_FAKE := $(BUILD)/mapdlespfake
$(BUILD)/test_ov_mapdl_esp: test/app/test_ov_mapdl_esp.c app/main/ov_mapdl_esp.c app/main/ov_mapdl_esp.h app/main/ov_mapdl.h | $(BUILD)
	@mkdir -p $(MAPDLESP_FAKE); for h in esp_http_client.h esp_crt_bundle.h; do echo '/* in test_ov_mapdl_esp.c */' > $(MAPDLESP_FAKE)/$$h; done
	$(CC) -I$(MAPDLESP_FAKE) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_mapdl_esp.c

$(BUILD)/test_ov_wifi: test/app/test_ov_wifi.c app/main/ov_wifi.c app/main/ov_wifi.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_wifi.c app/main/ov_wifi.c

$(BUILD)/test_ov_t9: test/app/test_ov_t9.c app/main/ov_t9.c app/main/ov_t9.h app/main/ov_czech.h app/main/l10n.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_t9.c app/main/ov_t9.c

$(BUILD)/test_ov_calib: test/app/test_ov_calib.c app/main/ov_calib.c app/main/ov_calib.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_calib.c app/main/ov_calib.c

$(BUILD)/test_ov_form: test/app/test_ov_form.c app/main/ov_form.c app/main/ov_form.h app/main/ov_czech.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_form.c app/main/ov_form.c

$(BUILD)/test_ov_upload: test/app/test_ov_upload.c app/main/ov_upload_name.c app/main/ov_upload_name.h app/main/ov_upload.h app/main/ov_upload_page.inc | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_upload.c app/main/ov_upload_name.c

$(BUILD)/test_ov_update: test/app/test_ov_update.c app/main/ov_update.c app/main/ov_update.h app/main/ov_mapdl.c app/main/ov_sha256.c app/main/ov_mapfiles.c | $(BUILD)
	$(CC) $(CFLAGS) -D_GNU_SOURCE -Iapp/main -I$(CJSON) -o $@ test/app/test_ov_update.c app/main/ov_update.c app/main/ov_mapdl.c app/main/ov_sha256.c app/main/ov_mapfiles.c $(CJSON)/cJSON.c $(LDLIBS)

$(BUILD)/test_ov_update_write: test/app/test_ov_update_write.c app/main/ov_update_write.c app/main/ov_update_write.h | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -o $@ test/app/test_ov_update_write.c app/main/ov_update_write.c

$(BUILD)/test_ov_mapfiles: test/app/test_ov_mapfiles.c app/main/ov_mapfiles.c app/main/ov_mapfiles.h | $(BUILD)
	$(CC) $(CFLAGS) -D_GNU_SOURCE -Iapp/main -o $@ test/app/test_ov_mapfiles.c app/main/ov_mapfiles.c

$(BUILD)/test_mapfile_poi: test/app/test_mapfile_poi.c app/main/mapfile.c app/main/mapfile.h | $(BUILD)
	$(CC) $(CFLAGS) -D_GNU_SOURCE -ffunction-sections -fdata-sections -Wl,--gc-sections -Itest/app/mapshot/shim -Isim/shim -Iapp/main -o $@ test/app/test_mapfile_poi.c -lm

# The drawing code of app/main/mapview.c. Needs the LVGL headers (tools/fetch_lvgl.sh), so it runs in `make check`, not in `make test`.
mapdraw-test: $(BUILD)/test_mapdraw
	$(BUILD)/test_mapdraw

$(BUILD)/test_mapdraw: test/app/test_mapdraw.c app/main/mapview.c app/main/ov_icons.c $(wildcard app/main/*.h firmware/components/*/include/*.h sim/shim/*.h sim/shim/freertos/*.h test/app/mapshot/shim/*.h test/app/mapshot/shim/*/*.h) | $(BUILD)
	$(CC) -std=gnu11 -O1 -g -D_GNU_SOURCE -DLV_CONF_SKIP -DLV_FONT_MONTSERRAT_12=1 -DLV_FONT_MONTSERRAT_20=1 -ffunction-sections -fdata-sections -Wl,--gc-sections -Itest/app/mapshot/shim -Isim/shim -Iapp/main $(addprefix -I,$(wildcard firmware/components/*/include)) -isystem build/deps/lvgl -o $@ test/app/test_mapdraw.c app/main/ov_icons.c -lm

# The roads around a point, for the roundabouts: tiles read, errors. mapview.c needs LVGL's headers, so it runs in `make check`.
roads-test: $(BUILD)/test_mapview_roads
	$(BUILD)/test_mapview_roads

$(BUILD)/test_mapview_roads: test/app/test_mapview_roads.c app/main/mapview.c app/main/mapfile.c app/main/ov_turns.c $(wildcard app/main/*.h firmware/components/*/include/*.h sim/shim/*.h sim/shim/freertos/*.h test/app/mapshot/shim/*.h test/app/mapshot/shim/*/*.h) | $(BUILD)
	$(CC) -std=gnu11 -O1 -g -D_GNU_SOURCE -DLV_CONF_SKIP -DLV_FONT_MONTSERRAT_12=1 -DLV_FONT_MONTSERRAT_20=1 -ffunction-sections -fdata-sections -Wl,--gc-sections -Itest/app/mapshot/shim -Isim/shim -Iapp/main $(addprefix -I,$(wildcard firmware/components/*/include)) -isystem build/deps/lvgl -Wl,--wrap=mapfile_read_base_tile -o $@ test/app/test_mapview_roads.c app/main/mapfile.c app/main/ov_turns.c -lm

# The names of the page models in their cells, measured with the real fonts. Needs LVGL, so it runs in `make check`.
models-fit-test: $(BUILD)/test_models_fit
	$(BUILD)/test_models_fit

MF_SIZES := 8 12 14 18 20 28 48
MF_SRCS := test/app/test_models_fit.c app/main/ov_grid.c app/main/ov_tr.c app/main/ui_fonts.c $(wildcard app/main/font_cyrillic_*.c app/main/font_latin_*.c)
MF_LV := $(addprefix build/deps/lvgl/src/,$(MF_SIZES:%=font/lv_font_montserrat_%.c) font/lv_font.c font/lv_font_fmt_txt.c misc/lv_text.c misc/lv_utils.c)
$(BUILD)/test_models_fit: $(MF_SRCS) app/main/ov_tr.inc app/main/ov_tr.h app/main/ov_grid.h app/main/ui_fonts.h app/main/l10n.h | $(BUILD)
	$(CC) -std=gnu11 -O1 -g -Wall -DLV_CONF_SKIP $(MF_SIZES:%=-DLV_FONT_MONTSERRAT_%=1) -ffunction-sections -fdata-sections -Wl,--gc-sections -Iapp/main -isystem build/deps/lvgl -o $@ $(MF_SRCS) $(MF_LV)

# Name, value and unit of the data page cells, for every field, format and language. Needs LVGL, so it runs in `make check`.
cell-test: $(BUILD)/test_ov_cell
	$(BUILD)/test_ov_cell

CELL_SRCS := test/app/test_ov_cell.c $(addprefix app/main/,ov_cell.c ov_grid.c ov_fieldfmt.c fields.c stats.c units.c l10n.c ui_fonts.c) firmware/components/ui_engine/src/ov_fonts.c $(wildcard app/main/font_cyrillic_*.c app/main/font_latin_*.c)
$(BUILD)/test_ov_cell: $(CELL_SRCS) $(wildcard app/main/l10n_*.inc app/main/*.h) | $(BUILD)
	$(CC) -std=gnu11 -O1 -g -Wall -D_GNU_SOURCE -DLV_CONF_SKIP $(MF_SIZES:%=-DLV_FONT_MONTSERRAT_%=1) -ffunction-sections -fdata-sections -Wl,--gc-sections -Isim/app/shim -Isim/shim -Iapp/main -Ifirmware/components/ui_engine/src $(addprefix -I,$(wildcard firmware/components/*/include)) -isystem build/deps/lvgl -o $@ $(CELL_SRCS) $(MF_LV) -lm

# Which turns get a card while riding: the search task of app/main/ov_nav.c. Needs the LVGL headers, so it runs in `make check`.
nav-test: $(BUILD)/test_ov_nav
	$(BUILD)/test_ov_nav

NAV_SRCS := test/app/test_ov_nav.c app/main/ov_turns.c app/main/ov_icons.c
$(BUILD)/test_ov_nav: $(NAV_SRCS) app/main/ov_nav.c $(wildcard app/main/*.h) | $(BUILD)
	$(CC) -std=gnu11 -O1 -g -Wall $(SANFLAGS) -D_GNU_SOURCE -DLV_CONF_SKIP -DLV_FONT_MONTSERRAT_20=1 -DLV_FONT_MONTSERRAT_28=1 -ffunction-sections -fdata-sections -Wl,--gc-sections -Isim/app/shim -Isim/shim -Iapp/main -isystem build/deps/lvgl -o $@ $(NAV_SRCS) -lm

# Climbs and next point against the place on the route: app/main/ov_ride.c. Needs the LVGL headers, so it runs in `make check`.
rideroute-test: $(BUILD)/test_ov_ride
	$(BUILD)/test_ov_ride

RIDE_EX := $(addprefix app/main/,fields.c units.c stats.c l10n.c)   # field_example()
$(BUILD)/test_ov_ride: test/app/test_ov_ride.c app/main/ov_ride.c $(RIDE_EX) $(wildcard app/main/l10n_*.inc) $(wildcard app/main/*.h) | $(BUILD)
	$(CC) -std=gnu11 -O1 -g -Wall $(SANFLAGS) -D_GNU_SOURCE -DLV_CONF_SKIP -ffunction-sections -fdata-sections -Wl,--gc-sections -Isim/app/shim -Isim/shim -Iapp/main -Ifirmware/components/ui_engine/src $(addprefix -I,$(wildcard firmware/components/*/include)) -isystem build/deps/lvgl -o $@ test/app/test_ov_ride.c $(RIDE_EX) -lm

# The colours of the training zones on both themes. Needs LVGL, so it runs in `make check`.
theme-zone-test: $(BUILD)/test_theme_zone
	$(BUILD)/test_theme_zone

TZ_SRCS := test/app/test_theme_zone.c app/main/theme.c firmware/components/ui_engine/src/ov_theme.c
$(BUILD)/test_theme_zone: $(TZ_SRCS) app/main/theme.h firmware/components/ui_engine/include/ov_theme.h | $(BUILD)
	$(CC) -std=gnu11 -O1 -g -Wall -DLV_CONF_SKIP -ffunction-sections -fdata-sections -Wl,--gc-sections -Iapp/main -Ifirmware/components/ui_engine/include -isystem build/deps/lvgl -o $@ $(TZ_SRCS) $(addprefix build/deps/lvgl/src/misc/,lv_color.c lv_palette.c lv_style_gen.c) -lm

# The cells of a page as LVGL objects (clock, missing data, name of the next point, zone bars, next turn, graphs). Uses the simulator build, not part of `make check`.
# `make san` builds these with the sanitizers in a folder of its own: the simulator in build/appsim stays without
APPSIM ?= build/appsim
SIMSAN = $(if $(filter build/appsim,$(APPSIM)),,$(SANFLAGS))
DP_OBJS := $(addprefix $(APPSIM)/obj/,datapage.o ov_mappic.o ov_icons.o ov_cell.o ov_grid.o theme.o ov_theme.o l10n.o ui_fonts.o ov_fonts.o font_*.o)
datapage-test: | $(BUILD)
	O=$(APPSIM) EXTRA="$(SIMSAN)" sh sim/app/build.sh
	$(CC) -std=gnu11 -O1 -g -Wall $(SIMSAN) -D_GNU_SOURCE -DLV_CONF_INCLUDE_SIMPLE -I$(APPSIM) -Isim/app/shim -Isim/shim -Iapp/main $(addprefix -I,$(wildcard firmware/components/*/include)) -isystem build/deps/lvgl -o $(BUILD)/test_datapage test/app/test_datapage.c $(DP_OBJS) $(APPSIM)/liblvgl.a -lm
	$(BUILD)/test_datapage

# The header of the climb profile cell in every language and both themes. Uses the simulator build, not part of `make check`.
CP_OBJS := $(addprefix $(APPSIM)/obj/,ov_screen.o ov_style.o ov_theme.o ov_glyph.o ov_fonts.o datasource.o cJSON.o ovutil.o theme.o l10n.o ov_tr.o ui_fonts.o font_*.o)
climbprof-test: | $(BUILD)
	O=$(APPSIM) EXTRA="$(SIMSAN)" sh sim/app/build.sh
	$(CC) -std=gnu11 -O1 -g -Wall $(SIMSAN) -D_GNU_SOURCE -DLV_CONF_INCLUDE_SIMPLE -I$(APPSIM) -Isim/app/shim -Isim/shim -Iapp/main -Ifirmware/components/ui_engine/src $(addprefix -I,$(wildcard firmware/components/*/include)) -isystem build/deps/lvgl -o $(BUILD)/test_climbprof test/app/test_climbprof.c $(CP_OBJS) $(APPSIM)/liblvgl.a -lm
	$(BUILD)/test_climbprof

# The route profile cell: texts, colours, columns ridden, when it draws again. Uses the simulator build, not part of `make check`.
routeprof-test: | $(BUILD)
	O=$(APPSIM) EXTRA="$(SIMSAN)" sh sim/app/build.sh
	$(CC) -std=gnu11 -O1 -g -Wall $(SIMSAN) -D_GNU_SOURCE -DLV_CONF_INCLUDE_SIMPLE -I$(APPSIM) -Isim/app/shim -Isim/shim -Iapp/main -Ifirmware/components/ui_engine/src $(addprefix -I,$(wildcard firmware/components/*/include)) -isystem build/deps/lvgl -o $(BUILD)/test_routeprof test/app/test_routeprof.c $(CP_OBJS) $(APPSIM)/liblvgl.a -lm
	$(BUILD)/test_routeprof

# The zone bar cell: place of the mark, colours, missing sensors, both themes. Uses the simulator build, not part of `make check`.
ZB_OBJS := $(addprefix $(APPSIM)/obj/,ov_zonebar.o ov_cell.o theme.o ov_theme.o l10n.o ui_fonts.o ov_fonts.o font_*.o)
zonebar-test: | $(BUILD)
	O=$(APPSIM) EXTRA="$(SIMSAN)" sh sim/app/build.sh
	$(CC) -std=gnu11 -O1 -g -Wall $(SIMSAN) -D_GNU_SOURCE -DLV_CONF_INCLUDE_SIMPLE -I$(APPSIM) -Isim/app/shim -Isim/shim -Iapp/main $(addprefix -I,$(wildcard firmware/components/*/include)) -isystem build/deps/lvgl -o $(BUILD)/test_zonebar test/app/test_zonebar.c $(ZB_OBJS) $(APPSIM)/liblvgl.a -lm
	$(BUILD)/test_zonebar

# The graph cells: scale, gaps, colours, names in every language, both themes. Uses the simulator build, not part of `make check`.
GR_OBJS := $(addprefix $(APPSIM)/obj/,ov_graph.o ov_cell.o theme.o ov_theme.o l10n.o ui_fonts.o ov_fonts.o font_*.o)
graph-test: | $(BUILD)
	O=$(APPSIM) EXTRA="$(SIMSAN)" sh sim/app/build.sh
	$(CC) -std=gnu11 -O1 -g -Wall $(SIMSAN) -D_GNU_SOURCE -DLV_CONF_INCLUDE_SIMPLE -I$(APPSIM) -Isim/app/shim -Isim/shim -Iapp/main $(addprefix -I,$(wildcard firmware/components/*/include)) -isystem build/deps/lvgl -o $(BUILD)/test_graph test/app/test_graph.c $(GR_OBJS) $(APPSIM)/liblvgl.a -lm
	$(BUILD)/test_graph $(GRAPH_PICTURES)

# The next turn cell: messages, arrow, distance, long names, all languages. Uses the simulator build, not part of `make check`.
TC_OBJS := $(addprefix $(APPSIM)/obj/,ov_turncell.o ov_cell.o ov_tr.o theme.o ov_theme.o l10n.o ui_fonts.o ov_fonts.o font_*.o)
turncell-test: | $(BUILD)
	O=$(APPSIM) EXTRA="$(SIMSAN)" sh sim/app/build.sh
	$(CC) -std=gnu11 -O1 -g -Wall $(SIMSAN) -D_GNU_SOURCE -DLV_CONF_INCLUDE_SIMPLE -I$(APPSIM) -Isim/app/shim -Isim/shim -Iapp/main $(addprefix -I,$(wildcard firmware/components/*/include)) -isystem build/deps/lvgl -o $(BUILD)/test_turncell test/app/test_turncell.c $(TC_OBJS) $(APPSIM)/liblvgl.a -lm
	$(BUILD)/test_turncell

$(BUILD)/test_ov_tr_fit: test/app/test_ov_tr_fit.c test/app/lvstub/lvgl.h app/main/ov_tr.c app/main/ov_tr.h app/main/ov_tr.inc app/main/l10n.h | $(BUILD)
	$(CC) $(CFLAGS) -Itest/app/lvstub -Iapp/main -o $@ test/app/test_ov_tr_fit.c app/main/ov_tr.c

$(BUILD)/test_mapnames_place: test/app/test_mapnames_place.c test/app/lvstub/lvgl.h app/main/mapnames.c app/main/mapnames.h app/main/mapfold.inc | $(BUILD)
	$(CC) $(CFLAGS) -Itest/app/lvstub -Iapp/main -o $@ test/app/test_mapnames_place.c app/main/mapnames.c -lm

$(BUILD)/test_mapnames_fold: test/app/test_mapnames_fold.c app/main/mapfold.inc app/main/mapnames.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ test/app/test_mapnames_fold.c

CJSON = firmware/components/ui_engine/third_party/cJSON
$(BUILD)/test_ov_mapdl: test/app/test_ov_mapdl.c app/main/ov_mapdl.c app/main/ov_mapdl.h app/main/ov_sha256.c app/main/ov_mapfiles.c | $(BUILD)
	$(CC) $(CFLAGS) -D_GNU_SOURCE -Iapp/main -I$(CJSON) -o $@ test/app/test_ov_mapdl.c app/main/ov_mapdl.c app/main/ov_sha256.c app/main/ov_mapfiles.c $(CJSON)/cJSON.c $(LDLIBS)

climb-app-test: $(BUILD)/test_ov_climb
	$(BUILD)/test_ov_climb

route-test: $(BUILD)/ovdump
	python3 -B -I test/nav/test_route.py $(BUILD)/ovdump
	python3 -B -I test/nav/test_climb_live.py

$(BUILD)/test_%: test/test_%.c $(LIB_SRCS) $(HDRS) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $< $(LIB_SRCS) $(LDLIBS)

$(BUILD)/test_map_zoom $(BUILD)/test_map_header: $(BUILD)/%: test/upstream/%.c | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $< $(up_srcs_$*) $(LDLIBS)

# datasources.json and caps.json: `gen` rewrites the committed copies, `gen-check` fails if they are out of date
$(BUILD)/gen_caps: tools/gen_caps.c $(LIB_SRCS) $(HDRS) firmware/CMakeLists.txt | $(BUILD)
	$(CC) $(CFLAGS) -DOV_FIRMWARE_VERSION='"$(FW_VERSION)"' -o $@ $< $(LIB_SRCS) $(LDLIBS)

gen: $(BUILD)/gen_caps
	mkdir -p generated
	$(BUILD)/gen_caps generated

gen-check: $(BUILD)/gen_caps
	mkdir -p $(BUILD)/generated
	$(BUILD)/gen_caps $(BUILD)/generated
	cmp $(BUILD)/generated/datasources.json generated/datasources.json
	cmp $(BUILD)/generated/caps.json generated/caps.json

$(BUILD):
	mkdir -p $(BUILD)

clean:
	rm -rf $(BUILD)

sim:
	$(MAKE) -C sim

# everything that does not need hardware or a container: host tests + simulator golden screenshots
# policy checks (Python standard library only; no device access): unit tests, repository guard, compat.json validation, schema corpus, sample configuration, budget sums
policy: gen-check
	python3 -B -I -m unittest discover -s test/policy -p 'test_*.py'
	python3 -B -I tools/guard_no_vendor_firmware.py
	python3 -B -I tools/check_compat.py validate compat/compat.json
	python3 -B -I tools/ovschema.py corpus schemas
	python3 -B -I tools/ovconfig_check.py samples/openvelo
	python3 -B -I tools/budget.py

check: test policy mapdraw-test roads-test models-fit-test cell-test theme-zone-test nav-test rideroute-test
	$(MAKE) -s -C sim check

# ThreadSanitizer on the registry concurrency test, plus a negative control: without the lock it MUST report a race,
# otherwise the passing run proves nothing. Run with SAN=0 (TSan cannot be combined with ASan).
DS_MT := test/test_datasource_mt.c firmware/components/core/src/datasource.c sim/shim/shim.c
$(BUILD)/tsan_ds: $(DS_MT) $(HDRS) | $(BUILD)
	$(CC) $(CFLAGS) -fsanitize=thread -o $@ $(DS_MT) $(LDLIBS)

$(BUILD)/tsan_ds_nolock: $(DS_MT) $(HDRS) | $(BUILD)
	$(CC) $(CFLAGS) -fsanitize=thread -DOV_SHIM_NO_LOCK -o $@ $(DS_MT) $(LDLIBS)

# the same pair for the waypoint list of ov_climb.c, read by the map while the route changes
TSAN_CLIMB := test/app/test_ov_climb.c $(CLIMB_SRCS)
$(BUILD)/tsan_climb: $(TSAN_CLIMB) app/main/ov_climb.h $(HDRS) | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -fsanitize=thread -o $@ $(TSAN_CLIMB) $(LDLIBS)

$(BUILD)/tsan_climb_nolock: $(TSAN_CLIMB) app/main/ov_climb.h $(HDRS) | $(BUILD)
	$(CC) $(CFLAGS) -Iapp/main -fsanitize=thread -DOV_SHIM_NO_LOCK -o $@ $(TSAN_CLIMB) $(LDLIBS)

# A run without the lock can miss the race, or stop on the test's own assertion first: up to 5 runs, one report is enough.
define must_race
for i in 1 2 3 4 5; do \
    out=$$(TSAN_OPTIONS=halt_on_error=1 $(1) 2>&1) || true; \
    if echo "$$out" | grep -q 'WARNING: ThreadSanitizer: data race'; then \
        echo "tsan $(2): race detected without the lock, as expected (run $$i)"; exit 0; fi; \
done; \
echo "$$out"; echo "FAIL $(2): no race reported without the lock in 5 runs"; exit 1
endef

tsan: $(BUILD)/tsan_ds $(BUILD)/tsan_ds_nolock $(BUILD)/tsan_climb $(BUILD)/tsan_climb_nolock $(BUILD)/tsan_netkeep $(BUILD)/tsan_netkeep_noalive
	TSAN_OPTIONS=halt_on_error=1 $(BUILD)/tsan_ds
	@$(call must_race,$(BUILD)/tsan_ds_nolock,negative control)
	TSAN_OPTIONS=halt_on_error=1 $(BUILD)/tsan_climb
	@$(call must_race,$(BUILD)/tsan_climb_nolock,waypoint negative control)
	TSAN_OPTIONS=halt_on_error=1 $(BUILD)/tsan_netkeep
	@$(call must_race,$(BUILD)/tsan_netkeep_noalive,idle link negative control)

# host tests with ASan+UBSan inside the ESP-IDF container (the host may lack libasan); no device is passed through
IDF_IMAGE ?= docker.io/espressif/idf:v5.4.2
SAN_IMAGE ?= localhost/openvelo-san
# builds the image once (downloads zlib1g-dev), later runs take it from the cache
san:
	podman build --build-arg IDF_IMAGE=$(IDF_IMAGE) -t $(SAN_IMAGE) tools/san
	podman run --rm --network=none --security-opt label=disable -v "$(CURDIR):/work" -w /work --entrypoint make $(SAN_IMAGE) test nav-test rideroute-test gen-check SAN=1 BUILD=build/san
	podman run --rm --network=none --security-opt label=disable -v "$(CURDIR):/work" -w /work --entrypoint make $(SAN_IMAGE) datapage-test climbprof-test routeprof-test zonebar-test graph-test turncell-test SAN=1 BUILD=build/san APPSIM=build/san/appsim
	podman run --rm --network=none --security-opt label=disable -v "$(CURDIR):/work" -w /work --entrypoint make $(SAN_IMAGE) tsan SAN=0 BUILD=build/tsan

budget:
	tools/budget_probe/run.sh

fw-build:
	tools/build_podman.sh
