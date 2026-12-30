#!/bin/sh
# Compiles the firmware interface (app/main) for the PC into build/appsim/. Downloads nothing.
# Only what changed is compiled again (sources, headers, options); two builds at the same time wait for each other.
# To compile everything again: rm -r build/appsim/obj build/appsim/lvgl
# SPDX-License-Identifier: GPL-3.0-or-later
set -e
cd "$(dirname "$0")/../.."
O=${O:-build/appsim}
mkdir -p $O/obj $O/lvgl
if command -v flock >/dev/null; then exec 9>$O/.lock; flock 9; fi
# LV_MEM_SIZE: the device takes LVGL memory from malloc (PSRAM), not from a 256 KB pool; with the pool the simulator
# froze on a screen six pages deep (Settings > Activities > one > Data pages > page > Layout)
sed 's/^\(#define LV_FONT_MONTSERRAT_\(8\|12\|14\|18\|20\|28\|48\)\) .*/\1 1/; s/^\(#define LV_USE_QRCODE\) .*/\1 1/; s/^\( *#define LV_MEM_SIZE\) .*/\1 (4096 * 1024U)/' build/preview/lv_conf.h > $O/lv_conf.h.new
if cmp -s $O/lv_conf.h.new $O/lv_conf.h; then rm $O/lv_conf.h.new; else mv $O/lv_conf.h.new $O/lv_conf.h; fi   # an unchanged file keeps its date
C=firmware/components
FLAGS="$EXTRA -O1 -g -std=gnu11 -D_GNU_SOURCE -pthread -DLV_CONF_INCLUDE_SIMPLE -I$O -Ibuild/deps/lvgl"
INC="-Isim/app/shim -Isim/shim -Iapp/main -I$C/ui_engine/include -I$C/ui_engine/src -I$C/core/include -I$C/nav/include -I$C/ui_engine/third_party/cJSON"
# LVGL: again only when its settings, its version, the options or the compiler change
{ echo "$FLAGS"; cc --version; cat $O/lv_conf.h build/deps/lvgl/lv_version.h; } > $O/lvgl/options.new
if [ -f $O/liblvgl.a ] && cmp -s $O/lvgl/options.new $O/lvgl/options; then rm $O/lvgl/options.new
else
    rm -f $O/lvgl/*.o $O/lvgl/options $O/liblvgl.a
    find build/deps/lvgl/src -name '*.c' | xargs -P4 -I{} sh -c 'cc '"$FLAGS"' -c "$1" -o '"$O"'/lvgl/$(basename "$1" .c).o' _ {}
    ar rcs $O/liblvgl.a $O/lvgl/*.o
    mv $O/lvgl/options.new $O/lvgl/options   # last: an interrupted build starts again
fi
APP="utc ui stats units fields config datapage ov_cell theme ride trip mapfile mapview mapnames route trail sun fitread history health shifting ov_slot ov_store ov_ride ov_climb ov_profile ov_actpages ov_climbpage ov_grid ov_fieldfmt ov_towns ov_townsign ov_turns ov_nav ov_turncell ov_router ov_back ov_recover ov_totals ov_totcache ov_goal ov_beep ov_upload_name ov_vroute ov_mapfiles ov_mapdl ov_update ov_sha256 ov_keys ov_keyflow ov_t9 ov_calib ov_tr ov_wifi ov_wifi_store ov_home ov_bikes ov_autobl ov_button ov_conn ov_net ov_newver ov_season ov_climbauto ov_eta ov_remind ov_hist ov_zonebar ov_graph ov_mappic ov_pages ov_notify ov_notify_wire ov_lock ov_power ov_icons map_zoom map_header l10n ui_fonts sensor_list font_latin_12 font_latin_14 font_latin_18 font_latin_20 font_latin_28 font_cyrillic_8 font_cyrillic_14 font_cyrillic_20 font_cyrillic_28 font_cyrillic_48"
SRC=""
for f in $APP; do SRC="$SRC app/main/$f.c"; done
for f in ov_screen ov_style ov_mini ov_theme ov_glyph ov_fonts; do SRC="$SRC $C/ui_engine/src/$f.c"; done
SRC="$SRC $C/core/src/datasource.c $C/nav/src/ovclimb.c $C/nav/src/ovgpx.c $C/nav/src/ovutil.c $C/ui_engine/third_party/cJSON/cJSON.c"
SRC="$SRC sim/app/sim_app.c sim/app/sim_mapnet.c"
OPTS="$FLAGS $INC -include stdio.h -include stdlib.h -include esp_heap_caps.h -w"
{ echo "$OPTS"; cc --version; } > $O/obj/options.new
if cmp -s $O/obj/options.new $O/obj/options; then rm $O/obj/options.new
else rm -f $O/obj/*.o $O/obj/*.d; mv $O/obj/options.new $O/obj/options; fi

# true when the object is there and nothing it was made from (list written by the compiler) is newer or gone
fresh() {
    [ -f "$1.o" ] && [ -f "$1.d" ] || return 1
    newer=$(find $(sed 's/^[^:]*: //; s/\\$//' "$1.d") -newer "$1.o" 2>&1) && [ -z "$newer" ]
}
OBJS=""
TODO=""
for s in $SRC; do
    o=$O/obj/$(basename $s .c)
    fresh $o || TODO="$TODO $s"
    OBJS="$OBJS $o.o"
done
if [ -n "$TODO" ]; then   # through a temporary name: an interrupted build leaves no half object
    # the object takes the time its compilation began: a file saved meanwhile is newer, and compiled next time
    printf '%s\n' $TODO | xargs -P4 -I{} sh -c 'o='"$O"'/obj/$(basename "$1" .c); touch $o.start; cc '"$OPTS"' -MMD -MF $o.d -MT $o.o -c "$1" -o $o.tmp && touch -r $o.start $o.tmp && rm $o.start && mv $o.tmp $o.o' _ {}
fi
WRAP="-Wl,--wrap=fopen,--wrap=opendir,--wrap=stat,--wrap=mkdir,--wrap=rename,--wrap=remove,--wrap=rmdir,--wrap=unlink"
if [ ! -f $O/sim_app ] || [ -n "$(find $OBJS $O/liblvgl.a sim/app/build.sh -newer $O/sim_app)" ]; then
    cc $EXTRA -pthread $WRAP $OBJS $O/liblvgl.a -lm -lz -o $O/sim_app.new
    mv $O/sim_app.new $O/sim_app
fi
