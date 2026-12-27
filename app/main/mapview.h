/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/mapview.h
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo; see UPSTREAM.md. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "lvgl.h"
#include "ov_turns.h"

/* Map page: draws the vendor's vector maps (MAP/ directory on the eMMC, see
 * mapfile.h) around the current GPS position into an LVGL canvas.
 *
 * Rendering (file reads + line drawing) runs in its own low-priority task
 * into a back buffer; the LVGL task only copies the finished frame. The
 * view re-renders when the position moved by more than a few pixels or the
 * zoom changed. Zoom 10..17 (data above the file's top zoom is reused,
 * scaled). Maps whose file name contains "china" are treated as GCJ-02 and
 * the WGS-84 fix is shifted to match them. */

esp_err_t mapview_init(void);          /* after the card is mounted: scans MAP/ and opens the maps */
void mapview_close(void);              /* before the card is unmounted */
/* openvelo: a position is known and no opened map covers it ("Mappa non disponibile"). */
bool mapview_off_map(void);
bool mapview_available(void);          /* at least one map opened */
int mapview_map_count(void);
/* openvelo: i-th map on the card: file name, size, and whether the current position is inside it. */
bool mapview_map_info(int i, char *name, size_t n, uint32_t *size_kb, bool *here);

/* Creates the canvas and the zoom buttons inside `parent` at (0, y), w x h.
 * Called under the LVGL lock. Only one instance is supported. */
lv_obj_t *mapview_create(lv_obj_t *parent, int32_t y, int32_t w, int32_t h);
/* openvelo: the map is a cell of a data page (field FIELD_MAP). mapview_create() makes it hidden;
 * attach puts it into the w x h cell at (x, y) of `parent` (above the page's own cells and
 * re-applies the theme colours), detach hides it. Only one page shows it at a time. */
void mapview_attach(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h);
void mapview_detach(void);
bool mapview_owns(const lv_obj_t *obj);   /* a widget of the attached map (a drag there pans, it is no page swipe) */
void mapview_set_visible(bool visible);   /* the page is shown / hidden */
void mapview_zoom_by(int delta);
void mapview_recenter(void);       /* back to the GPS position (button "Recenter", start and end of a ride); LVGL task */
/* openvelo: close-up while a turn is near; the previous zoom comes back, a manual zoom wins. */
void mapview_turn_zoom(bool near);
bool mapview_visible(void);
/* openvelo: town sign on the map, where Recenter sits (above it when shown). False when the map is not on screen. */
bool mapview_sign_show(const char *name);
void mapview_sign_hide(void);
void mapview_compass_low(bool low);   /* openvelo: out of the way of the turn card */
/* openvelo: roads around a position, from the map files (reads the card: not from the UI).
 * False when no map covers it. */
bool mapview_arms(double lat, double lon, ov_arms_t *arms);
/* The same for roundabouts (ov_ring_find): the roads up to OV_RING_REACH_M. `roads` is about 18 KB: PSRAM.
 * False also when a tile could not be read: what is there may be only a part. A way too large for the reader
 * (MAPFILE_WAY_BUF) is left out without a word: it may be a wood or a lake, so it is no reason to say no. */
bool mapview_roads(double lat, double lon, ov_roads_t *roads);
typedef void (*mapview_snap_cb_t)(void *ctx, bool ok);
/* A still picture of the map around a track (box in zoom 20 pixels) for a detail page: w x h pixels, RGB565, into out.
 * Drawn by the map task when it can; done(ctx, ok) follows, with the interface lock held (ok false: no map there).
 * A newer request replaces one that has not started. False: not possible now, no callback will come.
 * out and ctx must stay valid until done runs; there is no cancel, so done checks that its page still exists. */
bool mapview_snapshot(int32_t x0, int32_t x1, int32_t y0, int32_t y1, int w, int h, uint16_t *out,
                      mapview_snap_cb_t done, void *ctx);
uint8_t mapview_zoom(void);
/* Called at ~1 Hz with wheel-sensor speed preferred over a fresh GPS speed. */
void mapview_update_speed(float speed_kmh, bool valid);

/* Position to centre on (WGS-84). A fixed override (developer console
 * `pos lat lon`, `pos off`) wins over the GPS. */
void mapview_set_position(double lat, double lon, bool valid);
/* openvelo: draws again if the position moved enough; at every fix, under the interface lock. Does not wait. */
void mapview_follow(void);
void mapview_set_override(double lat, double lon, bool on);

/* Layer groups (Settings -> Map layers): bit i of config_get()->map_layers
 * enables group i. */
int mapview_layer_count(void);
const char *mapview_layer_name(int i);
const char *mapview_layer_name_it(int i);   /* "" = not offered to the user */
bool mapview_any_poi_on(void);               /* some point layer is switched on in the settings */
bool mapview_layer_is_poi(int i);           /* point layers (water, bars, ...) are their own setting */
uint32_t mapview_poi_rgb(int i);            /* colour of the symbol disc, 0xRRGGBB */
const lv_image_dsc_t *mapview_poi_glyph(int i);   /* white glyph mask, 18 px, NULL if not a point layer */

/* For the header: "z15 1200 ways 87 ms" style status of the last render. */
const char *mapview_status(void);
