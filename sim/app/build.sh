#!/bin/sh
# Compiles the firmware interface (app/main) for the PC into build/appsim/. Downloads nothing.
# SPDX-License-Identifier: GPL-3.0-or-later
set -e
cd "$(dirname "$0")/../.."
O=${O:-build/appsim}
mkdir -p $O/obj $O/lvgl
# LV_MEM_SIZE: the device takes LVGL memory from malloc (PSRAM), not from a 256 KB pool; with the pool the simulator
# froze on a screen six pages deep (Settings > Activities > one > Data pages > page > Layout)
sed 's/^\(#define LV_FONT_MONTSERRAT_\(8\|12\|14\|18\|20\|28\|48\)\) .*/\1 1/; s/^\(#define LV_USE_QRCODE\) .*/\1 1/; s/^\( *#define LV_MEM_SIZE\) .*/\1 (4096 * 1024U)/' build/preview/lv_conf.h > $O/lv_conf.h
C=firmware/components
FLAGS="$EXTRA -O1 -g -std=gnu11 -D_GNU_SOURCE -pthread -DLV_CONF_INCLUDE_SIMPLE -I$O -Ibuild/deps/lvgl"
INC="-Isim/app/shim -Isim/shim -Iapp/main -I$C/ui_engine/include -I$C/ui_engine/src -I$C/core/include -I$C/nav/include -I$C/ui_engine/third_party/cJSON"
if [ ! -f $O/liblvgl.a ]; then
    find build/deps/lvgl/src -name '*.c' | xargs -P8 -I{} sh -c 'cc '"$FLAGS"' -c "$1" -o '"$O"'/lvgl/$(basename "$1" .c).o' _ {}
    ar rcs $O/liblvgl.a $O/lvgl/*.o
fi
APP="utc ui stats units fields config datapage ov_cell theme ride trip mapfile mapview mapnames route trail sun fitread history health shifting ov_slot ov_store ov_ride ov_climb ov_profile ov_actpages ov_climbpage ov_grid ov_fieldfmt ov_towns ov_townsign ov_turns ov_nav ov_router ov_back ov_recover ov_totals ov_totcache ov_goal ov_beep ov_upload_name ov_vroute ov_mapfiles ov_mapdl ov_update ov_sha256 ov_keys ov_t9 ov_calib ov_tr ov_wifi ov_wifi_store ov_home ov_bikes ov_autobl ov_button ov_conn ov_net ov_newver ov_season ov_pages ov_notify ov_notify_wire ov_lock ov_power ov_icons map_zoom map_header l10n ui_fonts sensor_list font_latin_12 font_latin_14 font_latin_18 font_latin_20 font_latin_28 font_cyrillic_8 font_cyrillic_14 font_cyrillic_20 font_cyrillic_28 font_cyrillic_48"
SRC=""
for f in $APP; do SRC="$SRC app/main/$f.c"; done
for f in ov_screen ov_style ov_mini ov_theme ov_glyph ov_fonts; do SRC="$SRC $C/ui_engine/src/$f.c"; done
SRC="$SRC $C/core/src/datasource.c $C/nav/src/ovclimb.c $C/nav/src/ovgpx.c $C/nav/src/ovutil.c $C/ui_engine/third_party/cJSON/cJSON.c"
SRC="$SRC sim/app/sim_app.c sim/app/sim_mapnet.c"
OBJS=""
for s in $SRC; do
    o=$O/obj/$(basename $s .c).o
    cc $FLAGS $INC -include stdio.h -include stdlib.h -include esp_heap_caps.h -w -c $s -o $o
    OBJS="$OBJS $o"
done
WRAP="-Wl,--wrap=fopen,--wrap=opendir,--wrap=stat,--wrap=mkdir,--wrap=rename,--wrap=remove,--wrap=rmdir,--wrap=unlink"
cc $EXTRA -pthread $WRAP $OBJS $O/liblvgl.a -lm -lz -o $O/sim_app
