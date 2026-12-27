/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/mapview.c
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (LVGL 9.2 compatibility include; cycling map style: casings, dashes,
 * unpaved surfaces, route arrows, street names, heading-up view and compass);
 * see UPSTREAM.md. */
/* Map page, see mapview.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <math.h>
#include <dirent.h>
#include <sys/stat.h>
#include "units.h"
#include "lvgl_compat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"

#include "board.h"
#include "sdcard.h"
#include "mapfile.h"
#include "ov_icons.h"
#include "mapview.h"
#include "ov_mapfiles.h"
#include "ov_icons.h"
#include "ov_icons.h"
#include "ui_port.h"
#include "theme.h"
#include "config.h"
#include "ride.h"
#include "route.h"
#include "ov_pages.h"
#include "ov_back.h"
#include "ov_climb.h"
#include "ov_power.h"
#include "trail.h"
#include "l10n.h"
#include "ui_fonts.h"
#include "map_zoom.h"
#include "mapnames.h"
#include "ov_fit.h"

static const char *TAG = "mapview";

#define MAP_DIR      SD_MOUNT_POINT "/MAP"           /* vendor maps, only read */
#define OV_MAP_DIR   SD_MOUNT_POINT "/openvelo/maps" /* ours: used first */
#define MAX_MAPS     4
#define ZOOM_MIN     MAP_ZOOM_MIN
#define ZOOM_MAX     MAP_ZOOM_MAX
#define ZOOM_DEFAULT MAP_ZOOM_NORMAL
#define MOVE_PX      12          /* a drag, or the screen is off: re-render once the centre moved this far */
#define FOLLOW_PX    3           /* the same while the map follows the rider: above 18 km/h at zoom 16, every fix */
#define REFRESH_MS   500
#define TRAIL_REFRESH_MS 5000    /* new trail points alone re-render at most this often */
#define RECENTER_IDLE_MS 10000   /* after a drag, the map goes back to the position once the GPS moves and this long passed */
#define RECENTER_MOVE_M  5.0     /* a fix this far from the last one counts as moving */

typedef struct {
    mapfile_t mf;
    bool gcj02;
    char name[48];
    char path[OV_MAPFILE_PATH];
    uint32_t size_kb;     /* file size, for the maps list */
    uint8_t *tag_style;   /* per way tag id (n_way_tags): index into k_styles, NO_STYLE if none */
    uint32_t layers;      /* layer mask of the current render */
    uint8_t zoom;         /* display zoom of the current render */
} map_t;

/* Layer groups the user can switch off (bit i of app_cfg_t::map_layers). */
enum { L_MOTORWAY, L_PRIMARY, L_SECONDARY, L_TERTIARY, L_RESIDENTIAL, L_SERVICE, L_PEDESTRIAN,
       L_FOOTWAY, L_PATH, L_TRACK, L_CYCLEWAY, L_WATER, L_COASTLINE, L_OTHER,
       L_LANDUSE, L_GREEN, L_BUILDINGS, L_FILL, L_DRINKING_WATER, L_BARS, L_BIKE_SHOPS, L_TOILETS, L_SHOPS, L_LODGING, L_PHARMACY, L_RESTAURANTS, L_STATIONS, L_COUNT };   /* append only: bits are stored in the config */
static const char *k_layer_names[L_COUNT] = {
    "Motorway / trunk", "Primary", "Secondary", "Tertiary", "Residential", "Service", "Pedestrian",
    "Footway", "Path", "Track", "Cycleway", "Water", "Coastline", "Other",
    "Land use", "Parks / forest", "Buildings", "Fill areas",   /* off: areas as outlines */
    "Drinking water", "Bars", "Bike shops", "Toilets", "Supermarkets", "Lodging", "Pharmacies", "Restaurants", "Train stations",
};

/* openvelo: roads, water and filled areas are always drawn; footways, "other", land use and buildings never (and our maps
 * are built without them, tools/maps/tag-openvelo.xml). The stored bits count for the rest. */
#define B(l) (1u << (l))
#define LAYERS_ALWAYS (B(L_MOTORWAY) | B(L_PRIMARY) | B(L_SECONDARY) | B(L_TERTIARY) | B(L_RESIDENTIAL) | B(L_SERVICE) | \
                       B(L_PEDESTRIAN) | B(L_WATER) | B(L_COASTLINE) | B(L_FILL))
#define LAYERS_NEVER  (B(L_FOOTWAY) | B(L_OTHER) | B(L_LANDUSE) | B(L_BUILDINGS))

/* Layers that are clutter at overview zooms (and costly to decode): only
 * drawn from this zoom on, 0 = always. */
static const uint8_t k_layer_min_zoom[L_COUNT] = {
    /* openvelo: less clutter when zooming out (100 m scale = zoom 16, 200 m = 15) */
    [L_FOOTWAY] = 16, [L_PATH] = 15, [L_PEDESTRIAN] = 15, [L_SERVICE] = 15, [L_TRACK] = 14,
    [L_BUILDINGS] = 15,
    [L_DRINKING_WATER] = 14, [L_BARS] = 16, [L_BIKE_SHOPS] = 15,
    [L_TOILETS] = 16, [L_SHOPS] = 16, [L_LODGING] = 15, [L_PHARMACY] = 16, [L_RESTAURANTS] = 16, [L_STATIONS] = 15,
};

/* Drawing order: every pixel of the back buffer remembers the priority of
 * what was drawn there (s_prio) and only equal or higher priorities paint
 * over it, so the ways can be drawn in whatever order the file delivers
 * them. Areas lowest, then lines, major roads on top. */
enum { P_SEA = 1, P_NOSEA, P_LANDUSE, P_GREEN, P_WATER, P_BUILDING, P_BUILDING_OUTLINE,
       P_WATERWAY = 10, P_OTHER, P_CASING, P_MINOR, P_MAJOR, P_BIKE, P_ROUTE_CASING = 250, P_ROUTE, P_ARROW, P_POINT,
       P_OVERLAY = 255 };

/* colour (light theme, dark theme), width, priority and layer group per way
 * tag; the first matching prefix wins. Area styles fill closed ways (open
 * ones are drawn as 1 px lines in the fill colour); `width` > 0 adds an
 * outline in (ol_light, ol_dark) from zoom 16 on. */
typedef struct {
    const char *tag;
    uint16_t light, dark; /* RGB565 */
    uint8_t width;
    uint8_t prio;
    uint8_t layer;
    bool area;
    uint16_t ol_light, ol_dark;   /* area outline, or road casing */
    uint8_t dash, gap;            /* pixels, 0 = solid line */
} style_t;

#define RGB(r, g, b) ((uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
#define LINE(tag, l, d, w, prio, layer)       { tag, l, d, w, prio, layer, false, 0, 0, 0, 0 }
#define CASED(tag, l, d, ol, od, w, prio, layer) { tag, l, d, w, prio, layer, false, ol, od, 0, 0 }
#define DASHED(tag, l, d, w, on, off, layer)  { tag, l, d, w, P_MINOR, layer, false, 0, 0, on, off }
#define AREA(tag, l, d, prio, layer)          { tag, l, d, 0, prio, layer, true, 0, 0, 0, 0 }
#define AREA_OL(tag, l, d, ol, od, prio, layer) { tag, l, d, 1, prio, layer, true, ol, od, 0, 0 }

#define C_MAIN_L   RGB(0xf7, 0xc9, 0x48)
#define C_MAIN_D   RGB(0xe3, 0xb2, 0x2a)
#define C_MCASE_L  RGB(0xc8, 0x96, 0x1e)
#define C_MCASE_D  RGB(0x5c, 0x48, 0x08)
#define C_ROAD_L   RGB(0xff, 0xff, 0xff)
#define C_ROAD_D   RGB(0x74, 0x7a, 0x84)
#define C_RCASE_L  RGB(0xb9, 0xb6, 0xad)
#define C_RCASE_D  RGB(0x30, 0x34, 0x3a)
#define C_PATH_L   RGB(0xc8, 0x10, 0x2e)
#define C_PATH_D   RGB(0xff, 0x5c, 0x6c)
#define C_GRAVEL_L RGB(0xa0, 0x56, 0x0f)
#define C_GRAVEL_D RGB(0xd9, 0x8a, 0x3d)
#define C_WATER_L  RGB(0xb4, 0xd7, 0xec)
#define C_WATER_D  RGB(0x1f, 0x44, 0x68)
#define C_GREEN_L  RGB(0xcb, 0xe7, 0xb6)
#define C_GREEN_D  RGB(0x1e, 0x30, 0x22)
#define C_WOOD_L   RGB(0xb2, 0xdb, 0xa0)
#define C_WOOD_D   RGB(0x1a, 0x36, 0x20)
#define C_LAND_L   RGB(0xe7, 0xe6, 0xde)   /* residential & co. */
#define C_LAND_D   RGB(0x21, 0x24, 0x28)
#define C_WORK_L   RGB(0xe9, 0xe1, 0xe4)   /* industrial, commercial, retail */
#define C_WORK_D   RGB(0x2a, 0x24, 0x2a)

static const style_t k_styles[] = {
    CASED("highway=motorway",      C_MAIN_L, C_MAIN_D, C_MCASE_L, C_MCASE_D, 6, P_MAJOR, L_MOTORWAY),
    CASED("highway=trunk",         C_MAIN_L, C_MAIN_D, C_MCASE_L, C_MCASE_D, 6, P_MAJOR, L_MOTORWAY),
    CASED("highway=primary",       C_MAIN_L, C_MAIN_D, C_MCASE_L, C_MCASE_D, 6, P_MAJOR, L_PRIMARY),
    CASED("highway=secondary",     C_MAIN_L, C_MAIN_D, C_MCASE_L, C_MCASE_D, 5, P_MAJOR, L_SECONDARY),
    CASED("highway=tertiary",      C_MAIN_L, C_MAIN_D, C_MCASE_L, C_MCASE_D, 5, P_MAJOR, L_TERTIARY),
    CASED("highway=residential",   C_ROAD_L, C_ROAD_D, C_RCASE_L, C_RCASE_D, 4, P_MINOR, L_RESIDENTIAL),
    CASED("highway=unclassified",  C_ROAD_L, C_ROAD_D, C_RCASE_L, C_RCASE_D, 4, P_MINOR, L_RESIDENTIAL),
    CASED("highway=living_street", C_ROAD_L, C_ROAD_D, C_RCASE_L, C_RCASE_D, 4, P_MINOR, L_RESIDENTIAL),
    CASED("highway=pedestrian",    C_ROAD_L, C_ROAD_D, C_RCASE_L, C_RCASE_D, 4, P_MINOR, L_PEDESTRIAN),
    CASED("highway=service",       C_ROAD_L, C_ROAD_D, C_RCASE_L, C_RCASE_D, 3, P_MINOR, L_SERVICE),
    CASED("highway=road",          C_ROAD_L, C_ROAD_D, C_RCASE_L, C_RCASE_D, 3, P_MINOR, L_SERVICE),
    LINE("highway=cycleway",       RGB(0x7a, 0x1f, 0xd6), RGB(0xc2, 0x7b, 0xff), 4, P_BIKE, L_CYCLEWAY),
    DASHED("highway=footway",      C_PATH_L, C_PATH_D, 2, 2, 3, L_FOOTWAY),
    DASHED("highway=bridleway",    C_PATH_L, C_PATH_D, 2, 2, 3, L_PATH),
    DASHED("highway=steps",        C_PATH_L, C_PATH_D, 2, 2, 3, L_FOOTWAY),
    DASHED("highway=path",         C_PATH_L, C_PATH_D, 2, 2, 3, L_PATH),
    DASHED("highway=track",        C_GRAVEL_L, C_GRAVEL_D, 3, 7, 3, L_TRACK),
    LINE("railway=rail",          RGB(0x90, 0x90, 0x90), RGB(0x70, 0x70, 0x70), 1, P_OTHER, L_MOTORWAY),   /* always drawn, like roads; no other railway=: not abandoned lines or platforms */
    LINE("railway=light_rail",     RGB(0x90, 0x90, 0x90), RGB(0x70, 0x70, 0x70), 1, P_OTHER, L_MOTORWAY),
    LINE("railway=narrow_gauge",   RGB(0x90, 0x90, 0x90), RGB(0x70, 0x70, 0x70), 1, P_OTHER, L_MOTORWAY),
    LINE("railway=funicular",      RGB(0x90, 0x90, 0x90), RGB(0x70, 0x70, 0x70), 1, P_OTHER, L_MOTORWAY),
    LINE("bicycle=designated",    RGB(0x7a, 0x1f, 0xd6), RGB(0xc2, 0x7b, 0xff), 4, P_BIKE, L_CYCLEWAY),   /* shared with walkers: our maps have no highway=footway */
    LINE("natural=coastline",     RGB(0x30, 0x60, 0xa0), RGB(0x40, 0x70, 0xb0), 2, P_WATERWAY, L_COASTLINE),
    LINE("waterway=river",        C_WATER_L, C_WATER_D, 4, P_WATERWAY, L_WATER),
    LINE("waterway=canal",        C_WATER_L, C_WATER_D, 3, P_WATERWAY, L_WATER),
    LINE("waterway=stream",       C_WATER_L, C_WATER_D, 1, P_WATERWAY, L_WATER),
    LINE("waterway=drain",        C_WATER_L, C_WATER_D, 1, P_WATERWAY, L_WATER),
    LINE("waterway=ditch",        C_WATER_L, C_WATER_D, 1, P_WATERWAY, L_WATER),
    /* areas */
    AREA("natural=water",         C_WATER_L, C_WATER_D, P_WATER, L_WATER),
    AREA("waterway=riverbank",    C_WATER_L, C_WATER_D, P_WATER, L_WATER),
    AREA("landuse=reservoir",     C_WATER_L, C_WATER_D, P_WATER, L_WATER),
    AREA("landuse=basin",         C_WATER_L, C_WATER_D, P_WATER, L_WATER),
    AREA("natural=sea",           C_WATER_L, C_WATER_D, P_SEA, L_WATER),
    AREA("natural=nosea",         0, 0, P_NOSEA, L_WATER),   /* colour 0 = map background */
    AREA_OL("building=",          RGB(0xdc, 0xd6, 0xcc), RGB(0x38, 0x38, 0x40),
                                  RGB(0xc8, 0xc0, 0xb4), RGB(0x50, 0x50, 0x5a), P_BUILDING, L_BUILDINGS),
    AREA("natural=wood",          C_WOOD_L, C_WOOD_D, P_GREEN, L_GREEN),
    AREA("landuse=forest",        C_WOOD_L, C_WOOD_D, P_GREEN, L_GREEN),
    AREA("leisure=park",          C_GREEN_L, C_GREEN_D, P_GREEN, L_GREEN),
    AREA("leisure=garden",        C_GREEN_L, C_GREEN_D, P_GREEN, L_GREEN),
    AREA("leisure=playground",    C_GREEN_L, C_GREEN_D, P_GREEN, L_GREEN),
    AREA("leisure=pitch",         RGB(0xb0, 0xdc, 0xc4), RGB(0x1e, 0x36, 0x30), P_GREEN, L_GREEN),
    AREA("leisure=nature_reserve", 0, 0, 0, L_GREEN),   /* huge, would hide everything: not drawn */
    AREA("landuse=grass",         C_GREEN_L, C_GREEN_D, P_GREEN, L_GREEN),
    AREA("landuse=meadow",        C_GREEN_L, C_GREEN_D, P_GREEN, L_GREEN),
    AREA("landuse=recreation_ground", C_GREEN_L, C_GREEN_D, P_GREEN, L_GREEN),
    AREA("landuse=village_green", C_GREEN_L, C_GREEN_D, P_GREEN, L_GREEN),
    AREA("landuse=cemetery",      RGB(0xb0, 0xcc, 0xb0), RGB(0x22, 0x30, 0x26), P_GREEN, L_GREEN),
    AREA("landuse=allotments",    RGB(0xd4, 0xe0, 0xb8), RGB(0x26, 0x2e, 0x22), P_GREEN, L_GREEN),
    AREA("landuse=orchard",       RGB(0xc0, 0xe0, 0xa8), RGB(0x22, 0x32, 0x22), P_GREEN, L_GREEN),
    AREA("natural=grassland",     C_GREEN_L, C_GREEN_D, P_GREEN, L_GREEN),
    AREA("natural=scrub",         RGB(0xc4, 0xd8, 0xa8), RGB(0x22, 0x2e, 0x22), P_GREEN, L_GREEN),
    AREA("natural=heath",         RGB(0xd4, 0xd8, 0xa8), RGB(0x2a, 0x2e, 0x22), P_GREEN, L_GREEN),
    AREA("natural=wetland",       RGB(0xc4, 0xd8, 0xcc), RGB(0x20, 0x2e, 0x2e), P_GREEN, L_GREEN),
    AREA("landuse=farmland",      RGB(0xec, 0xe4, 0xc8), RGB(0x2a, 0x2a, 0x22), P_LANDUSE, L_LANDUSE),
    AREA("landuse=industrial",    C_WORK_L, C_WORK_D, P_LANDUSE, L_LANDUSE),
    AREA("landuse=commercial",    C_WORK_L, C_WORK_D, P_LANDUSE, L_LANDUSE),
    AREA("landuse=retail",        C_WORK_L, C_WORK_D, P_LANDUSE, L_LANDUSE),
    AREA("landuse=military",      RGB(0xe8, 0xcc, 0xc4), RGB(0x30, 0x24, 0x24), P_LANDUSE, L_LANDUSE),
    AREA("natural=beach",         RGB(0xf0, 0xe4, 0xb4), RGB(0x34, 0x30, 0x24), P_LANDUSE, L_LANDUSE),
    AREA("natural=sand",          RGB(0xf0, 0xe4, 0xb4), RGB(0x34, 0x30, 0x24), P_LANDUSE, L_LANDUSE),
    AREA("amenity=parking",       RGB(0xe8, 0xe8, 0xe8), RGB(0x30, 0x30, 0x34), P_LANDUSE, L_LANDUSE),
    AREA("amenity=school",        RGB(0xf0, 0xf0, 0xd8), RGB(0x2e, 0x2e, 0x26), P_LANDUSE, L_LANDUSE),
    AREA("amenity=kindergarten",  RGB(0xf0, 0xf0, 0xd8), RGB(0x2e, 0x2e, 0x26), P_LANDUSE, L_LANDUSE),
    AREA("amenity=university",    RGB(0xf0, 0xf0, 0xd8), RGB(0x2e, 0x2e, 0x26), P_LANDUSE, L_LANDUSE),
    AREA("amenity=hospital",      RGB(0xf0, 0xf0, 0xd8), RGB(0x2e, 0x2e, 0x26), P_LANDUSE, L_LANDUSE),
    AREA("landuse=",              C_LAND_L, C_LAND_D, P_LANDUSE, L_LANDUSE),   /* residential and the rest */
};
#define NO_STYLE 0xFF
static const style_t k_default_style = LINE("", RGB(0x90, 0x90, 0x90), RGB(0x70, 0x70, 0x70), 1, P_OTHER, L_OTHER);
static const uint16_t k_route_light = RGB(0x17, 0x69, 0xff), k_route_dark = RGB(0x3d, 0x8b, 0xff);
static const uint16_t k_again_light = RGB(0x8c, 0xb8, 0xff), k_again_dark = RGB(0x25, 0x56, 0xa0);   /* ridden, comes back later */
static const uint16_t k_trail_light = RGB(0x6c, 0x74, 0x80), k_trail_dark = RGB(0x9a, 0xa0, 0xaa);
static const uint16_t k_bg_light = RGB(0xef, 0xee, 0xe7);
static const uint16_t k_bg_dark  = RGB(0x16, 0x18, 0x1b);
static bool s_dark;                    /* palette of the current render */
static bool s_shown_dark;
static uint8_t names_off(void) { return (uint8_t)(config_get()->map_no_street_names | config_get()->map_no_place_names << 1); }
static uint32_t s_shown_layers, s_shown_route, s_shown_trail;

/* The stored layer bits, without the points of interest while the pause menu hides them all. */
static uint32_t stored_layers(void)
{
    const app_cfg_t *c = config_get();
    uint32_t poi = 0;
    for (int i = L_DRINKING_WATER; i < L_COUNT; i++) poi |= 1u << i;
    return c->map_poi_hidden ? c->map_layers & ~poi : c->map_layers;
}
static uint8_t s_shown_names;   /* bit 0 street names, bit 1 place names: switched off when drawn */
static int64_t s_shown_at;             /* esp_timer time of the last render */

static inline uint16_t style_color(const style_t *st) { return s_dark ? st->dark : st->light; }

static map_t s_maps[MAX_MAPS];
static int s_nmaps;

static uint16_t *s_front, *s_back;    /* canvas buffer, render target (PSRAM) */
static int32_t s_w, s_h, s_max_w, s_max_h;
static int32_t s_x;                    /* left edge of the map area inside the page */
static bool s_attached, s_tiles;       /* shown in a page cell; the last render drew map tiles */
static lv_obj_t *s_canvas, *s_nomap, *s_offbox;   /* s_offbox: "Mappa non disponibile" in the middle of the map */
static lv_timer_t *s_timer;
static TaskHandle_t s_task;
static SemaphoreHandle_t s_mtx;       /* maps open/close vs. render, position updates */
/* A still picture of a track for a detail page (mapview_snapshot): one job waits, a newer request replaces it.
 * s_job_mtx only guards the slot (short), never the render, so the interface does not wait on s_mtx. */
typedef struct { int32_t x0, x1, y0, y1; int w, h; uint16_t *out; mapview_snap_cb_t done; void *ctx; } snap_job_t;
static SemaphoreHandle_t s_job_mtx;
static snap_job_t s_job;
static bool s_job_pending;
/* True only while a snapshot is drawn (under s_mtx, so never during a live render): thin roads without casing,
 * minor roads only from zoom 15, no woods and meadows, no street names. The live map is not touched. */
static bool s_snap;
static bool s_visible;

/* Heading-up view. The heading is the course between GPS positions at least
 * HEADING_STEP_M apart, so it is kept while standing still. */
#define HEADING_STEP_M   8.0
#define HEADING_REDRAW   12.0f   /* degrees */
static bool s_heading_up = true;         /* tap on the compass; not stored */
static float s_heading;                  /* degrees clockwise from north */
static double s_anchor_lat, s_anchor_lon;
static bool s_have_anchor;
static float s_cos = 1, s_sin = 0;       /* map rotation of the current render */
static float s_shown_heading;
static bool s_shown_heading_up;
/* The position arrow of the last picture: its usual row, in percent of the map height, and the px it was dragged from there.
 * Good for a map of any size: it holds when the page changes, before the new picture. */
static int s_arrow_pct = 50;
static float s_arrow_dx, s_arrow_dy;
static lv_obj_t *s_compass;              /* invisible touch area over the drawn compass */
#define COMPASS_Y      20
#define COMPASS_LOW_Y  56
static volatile int s_compass_cy = COMPASS_Y;
static bool s_compass_is_low;
int32_t mapview_top_y(void);
/* The turn card (ov_nav.c) is fixed on the screen, whatever the size or place of the map: the compass only
 * moves down when the card would cover it (the card ends 84 px below the top of a full page map). */
static int compass_cy(void)
{
    int low = COMPASS_LOW_Y + 28 - mapview_top_y();
    return s_compass_is_low && low > COMPASS_Y ? low : COMPASS_Y;
}

/* Where the position is drawn, in percent of the map height: lower in heading-up view, to see more of the road ahead. */
#define POS_PCT_AHEAD 75
static float s_mid_y;                    /* row of the position in the current render */

static void rotate_view(float heading_deg, bool ahead)
{
    s_mid_y = s_h * (ahead ? POS_PCT_AHEAD : 50) / 100.0f;
    float a = heading_deg * (float)M_PI / 180.0f;
    s_cos = cosf(a);
    s_sin = sinf(a);
}

/* Turns a screen point around the position. */
static inline void turn(float *x, float *y)
{
    float dx = *x - s_w / 2.0f, dy = *y - s_mid_y;
    *x = s_w / 2.0f + dx * s_cos + dy * s_sin;
    *y = s_mid_y - dx * s_sin + dy * s_cos;
}

/* The map area seen from the position, in display pixels of the unturned map: x0, y0 (left, top) to x1, y1. */
static void view_box(double *x0, double *y0, double *x1, double *y1)
{
    *x0 = *y0 = 1e9;
    *x1 = *y1 = -1e9;
    double m = s_snap ? 0 : 16;          /* the symbols reach 15 px out of their point */
    for (int i = 0; i < 4; i++) {
        double sx = i & 1 ? s_w / 2.0 + m : -s_w / 2.0 - m, sy = i & 2 ? s_h - s_mid_y + m : -s_mid_y - m;
        double x = sx * s_cos - sy * s_sin, y = sx * s_sin + sy * s_cos;   /* turn() backwards */
        *x0 = fmin(*x0, x); *x1 = fmax(*x1, x);
        *y0 = fmin(*y0, y); *y1 = fmax(*y1, y);
    }
}

static float angle_diff(float a, float b)
{
    return fabsf(remainderf(a - b, 360.0f));
}

/* shared with the render task (under s_mtx): set by the UI, read at the start of a render */
static double s_lat, s_lon;
static bool s_have_pos, s_override;
static bool s_panned;                   /* the user dragged the map away from the position */
static int64_t s_pan_us;                /* time of the last drag (esp_timer), under s_mtx */
static volatile uint8_t s_zoom = ZOOM_DEFAULT;
/* Accessed only under the LVGL lock, including calls from main/devcon. */
static map_zoom_state_t s_auto_zoom = {
    .zoom = MAP_ZOOM_NORMAL, .candidate = MAP_ZOOM_NORMAL, .auto_was_enabled = true,
};
static volatile bool s_busy;          /* render in progress (refresh_cb waits for it) */
static double s_gps_lat, s_gps_lon;   /* last GPS fix, used when the override is removed */
#define TURN_ZOOM 17
static bool s_turn_near, s_turn_zoomed;   /* under the LVGL lock */
static uint8_t s_before_turn;

/* what the front buffer shows */
static double s_shown_lat, s_shown_lon;
static uint8_t s_shown_zoom;
static bool s_shown;
static char s_status[64] = "no position";

/* ---- WGS-84 -> GCJ-02 (the usual "eviltransform") ------------------------ */

static double gcj_tf_lat(double x, double y)
{
    double r = -100.0 + 2.0 * x + 3.0 * y + 0.2 * y * y + 0.1 * x * y + 0.2 * sqrt(fabs(x));
    r += (20.0 * sin(6.0 * x * M_PI) + 20.0 * sin(2.0 * x * M_PI)) * 2.0 / 3.0;
    r += (20.0 * sin(y * M_PI) + 40.0 * sin(y / 3.0 * M_PI)) * 2.0 / 3.0;
    r += (160.0 * sin(y / 12.0 * M_PI) + 320.0 * sin(y * M_PI / 30.0)) * 2.0 / 3.0;
    return r;
}

static double gcj_tf_lon(double x, double y)
{
    double r = 300.0 + x + 2.0 * y + 0.1 * x * x + 0.1 * x * y + 0.1 * sqrt(fabs(x));
    r += (20.0 * sin(6.0 * x * M_PI) + 20.0 * sin(2.0 * x * M_PI)) * 2.0 / 3.0;
    r += (20.0 * sin(x * M_PI) + 40.0 * sin(x / 3.0 * M_PI)) * 2.0 / 3.0;
    r += (150.0 * sin(x / 12.0 * M_PI) + 300.0 * sin(x / 30.0 * M_PI)) * 2.0 / 3.0;
    return r;
}

static void wgs_to_gcj(double lat, double lon, double *olat, double *olon)
{
    const double a = 6378245.0, ee = 0.00669342162296594323;
    double dlat = gcj_tf_lat(lon - 105.0, lat - 35.0);
    double dlon = gcj_tf_lon(lon - 105.0, lat - 35.0);
    double rlat = lat / 180.0 * M_PI;
    double magic = sin(rlat);
    magic = 1 - ee * magic * magic;
    double sq = sqrt(magic);
    dlat = (dlat * 180.0) / ((a * (1 - ee)) / (magic * sq) * M_PI);
    dlon = (dlon * 180.0) / (a / sq * cos(rlat) * M_PI);
    *olat = lat + dlat;
    *olon = lon + dlon;
}

/* ---- rasteriser (into s_back) -------------------------------------------- */

typedef struct {
    map_t *map;
    uint8_t zoom;            /* display zoom */
    uint8_t data_zoom;       /* zoom the ways are read for */
    double cx, cy;           /* global pixel coordinates (display zoom) of the position */
    /* per base tile: linearised projection around the tile origin */
    float ox, oy;            /* screen coordinates of the tile origin */
    float sx, sy;            /* pixels per microdegree */
    int32_t olat, olon;
    uint32_t blocks, points;
    bool filling;            /* the current polygon is being filled */
    int64_t t_draw;          /* us spent in the drawing callback */
    int64_t t_fill;          /* of which in fill_edges() */
} render_t;

static uint8_t *s_prio;      /* drawing priority per pixel of s_back (P_*) */

static inline void put_px(int x, int y, uint16_t c, uint8_t prio)
{
    if ((unsigned)x < (unsigned)s_w && (unsigned)y < (unsigned)s_h) {
        int i = y * s_w + x;
        if (s_prio[i] <= prio) {
            s_back[i] = c;
            s_prio[i] = prio;
        }
    }
}

/* Anti-aliased line of `width` pixels, from float end points (pixel centres on integers).
 * It steps along the longer axis; per step the cover of the two edge pixels is
 * worked out from the exact position, so the thickness is the same at every angle.
 * `phase` carries the dash pattern across the segments of one way. */
static inline uint16_t mix565(uint16_t d, uint16_t c, int a)
{
    int dr = d >> 11, dg = (d >> 5) & 63, db = d & 31;
    int cr = c >> 11, cg = (c >> 5) & 63, cb = c & 31;
    dr += ((cr - dr) * a) >> 8; dg += ((cg - dg) * a) >> 8; db += ((cb - db) * a) >> 8;
    return (uint16_t)((dr << 11) | (dg << 5) | db);
}

static inline void put_aa(int x, int y, uint16_t c, uint8_t prio, int a)
{
    if (a <= 0 || (unsigned)x >= (unsigned)s_w || (unsigned)y >= (unsigned)s_h) return;
    int i = y * s_w + x;
    if (s_prio[i] > prio) return;
    if (a >= 250) {
        s_back[i] = c;
        s_prio[i] = prio;
    } else {
        s_back[i] = mix565(s_back[i], c, a);
        if (a >= 128) s_prio[i] = prio;
    }
}

static inline void put_aa_at(bool xmajor, int a, int j, uint16_t c, uint8_t prio, int al)
{
    if (xmajor) put_aa(a, j, c, prio, al); else put_aa(j, a, c, prio, al);
}

static void draw_dashed(float x0, float y0, float x1, float y1, uint16_t c, int width, uint8_t prio,
                        int dash, int gap, int *phase)
{
    float m = (float)width;
    if ((x0 < -m && x1 < -m) || (x0 >= s_w + m && x1 >= s_w + m) ||
        (y0 < -m && y1 < -m) || (y0 >= s_h + m && y1 >= s_h + m)) {
        return;
    }
    float dx = x1 - x0, dy = y1 - y0;
    bool xmajor = fabsf(dx) >= fabsf(dy);
    float a0 = xmajor ? x0 : y0, b0 = xmajor ? y0 : x0;
    float da = xmajor ? dx : dy, db = xmajor ? dy : dx;
    float slope = da != 0 ? db / da : 0;
    float half = 0.5f * width * sqrtf(1 + slope * slope);   /* half thickness along the minor axis */
    int ia = (int)lroundf(a0), ib = (int)lroundf(a0 + da);
    int step = ib >= ia ? 1 : -1;
    for (int a = ia;; a += step) {
        bool on = !dash || (*phase)++ % (dash + gap) < dash;
        if (on) {
            float b = b0 + ((float)a - a0) * slope;
            float lo = b - half + 0.5f, hi = b + half + 0.5f;   /* covered span in pixel units */
            int j0 = (int)floorf(lo), j1 = (int)floorf(hi);
            int a0c = (int)((1.0f - (lo - (float)j0)) * 255.0f);   /* cover of the first pixel */
            int a1c = (int)((hi - (float)j1) * 255.0f);            /* cover of the last pixel */
            if (j0 == j1) {
                put_aa_at(xmajor, a, j0, c, prio, (int)((hi - lo) * 255.0f));
            } else {
                put_aa_at(xmajor, a, j0, c, prio, a0c);
                for (int j = j0 + 1; j < j1; j++) put_aa_at(xmajor, a, j, c, prio, 255);
                put_aa_at(xmajor, a, j1, c, prio, a1c);
            }
        }
        if (a == ib) break;
    }
}

static void draw_line(float x0, float y0, float x1, float y1, uint16_t c, int width, uint8_t prio)
{
    draw_dashed(x0, y0, x1, y1, c, width, prio, 0, 0, NULL);
}

static const style_t *style_for_tag(const char *tag)
{
    for (size_t i = 0; i < sizeof k_styles / sizeof k_styles[0]; i++) {
        if (strncmp(tag, k_styles[i].tag, strlen(k_styles[i].tag)) == 0) return &k_styles[i];
    }
    return &k_default_style;
}

/* Style of a way: the first of its tags that has one (tags like oneway=yes
 * or building:levels come in any order). railway= and bicycle=designated only
 * count when no other tag has a style: a path on an old line is a path. */
static const style_t *style_of_tags(const map_t *map, const uint16_t *tags, int ntags)
{
    if (!map->tag_style) return &k_default_style;
    const style_t *weak = &k_default_style;
    for (int i = 0; i < ntags; i++) {
        if (tags[i] >= map->mf.n_way_tags || map->tag_style[tags[i]] == NO_STYLE) continue;
        const style_t *st = &k_styles[map->tag_style[tags[i]]];
        if (strncmp(st->tag, "railway=", 8) && strncmp(st->tag, "bicycle=", 8)) return st;
        if (weak == &k_default_style) weak = st;
    }
    return weak;
}

static bool has_surface(const map_t *map, const uint16_t *tags, int ntags, const char *const *values)
{
    for (int i = 0; i < ntags; i++) {
        if (tags[i] >= map->mf.n_way_tags) continue;
        const char *t = map->mf.way_tags[tags[i]];
        if (strncmp(t, "surface=", 8) != 0) continue;
        for (const char *const *v = values; *v; v++) if (strcmp(t + 8, *v) == 0) return true;
    }
    return false;
}

/* How a way looks: the surface wins over the road class (an unpaved road is
 * drawn as a track, a paved track as a road). Layer switches still follow
 * style_of_tags(). */
static const style_t *look_of_tags(const map_t *map, const uint16_t *tags, int ntags)
{
    static const char *const unpaved[] = { "unpaved", "compacted", "fine_gravel", "gravel", "pebblestone", "ground",
                                           "dirt", "earth", "grass", "sand", "mud", "rock", NULL };
    static const char *const paved[] = { "asphalt", "paved", "concrete", "paving_stones", NULL };
    const style_t *st = style_of_tags(map, tags, ntags);
    if (st->area) return st;
    if (st->layer <= L_PEDESTRIAN && has_surface(map, tags, ntags, unpaved)) return style_for_tag("highway=track");
    if (st->layer == L_TRACK && has_surface(map, tags, ntags, paved)) return style_for_tag("highway=service");
    return st;
}

/* Per map: the style of every way tag id, looked up once so styling a way
 * during a render is an array read per tag. */
static void map_apply_layers(map_t *map, uint32_t layers)
{
    map->layers = layers;
    if (map->tag_style) return;
    uint16_t n = map->mf.n_way_tags;
    map->tag_style = malloc(n ? n : 1);
    if (!map->tag_style) {
        ESP_LOGW(TAG, "no memory for the style table, drawing everything plain");
        return;
    }
    for (int i = 0; i < n; i++) {
        const style_t *st = style_for_tag(map->mf.way_tags[i]);
        map->tag_style[i] = st == &k_default_style ? NO_STYLE : (uint8_t)(st - k_styles);
    }
}

#define SNAP_MINOR_ZOOM 15   /* below this zoom a snapshot leaves out residential and service roads */

/* A snapshot is only the ground of a track: no woods and meadows, and main roads only on a long one (this also drops
 * dashed tracks, shown from zoom 14). */
static bool snap_skips(const map_t *map, const uint16_t *tags, int ntags)
{
    const style_t *st = look_of_tags(map, tags, ntags);
    return st->area ? st->prio == P_GREEN : st->prio == P_MINOR && map->zoom < SNAP_MINOR_ZOOM;
}

/* mapfile filter: a way is drawn when the layer group of its style is
 * enabled; ways without a styled tag count as "Other" */
static bool way_filter(const uint16_t *tags, int ntags, void *ctx)
{
    const map_t *map = ctx;
    if (!map->tag_style) return true;   /* no memory for the style table: everything plain, not an empty map */
    const style_t *st = style_of_tags(map, tags, ntags);
    if (map->zoom < k_layer_min_zoom[st->layer]) return false;
    if (s_snap && snap_skips(map, tags, ntags)) return false;   /* here, before the points are decoded */
    return (map->layers & (1u << st->layer)) && st->prio;
}

int mapview_layer_count(void) { return L_COUNT; }

/* openvelo: names for the settings pages ("" = not offered: always or never drawn, see LAYERS_ALWAYS / LAYERS_NEVER). */
static const char *const k_layer_it[L_COUNT] = {
    "", "", "", "", "", "", "", "", "Sentieri", "Sterrati", "Ciclabili", "", "", "", "", "Parchi e boschi", "", "",
    "Fontane", "Bar", "Negozi bici", "Toilette", "Supermercati", "Alloggi", "Farmacie", "Ristoranti", "Stazioni",
};
const char *mapview_layer_name_it(int i) { return i >= 0 && i < L_COUNT ? k_layer_it[i] : ""; }
bool mapview_any_poi_on(void)
{
    for (int i = L_DRINKING_WATER; i < L_COUNT; i++)
        if (config_get()->map_layers & (1u << i)) return true;
    return false;
}
bool mapview_layer_is_poi(int i) { return i >= L_DRINKING_WATER && i < L_COUNT; }

const char *mapview_layer_name(int i) { return i >= 0 && i < L_COUNT ? k_layer_names[i] : ""; }

static inline float clampf(float v)
{
    return v < -32000.0f ? -32000.0f : v > 32000.0f ? 32000.0f : v;
}

/* ---- polygon fill: scanline, even-odd rule (holes are just more edges) --- */

typedef struct {
    float x, dxdy;           /* x at the centre of scanline y0, step per line */
    int16_t y0, y1;          /* scanlines [y0, y1) */
} edge_t;

#define EDGE_MAX 8192
static edge_t *s_edges;
static uint16_t *s_active;
static float *s_xs;
static uint32_t s_n_edges;

static void add_edge(float xa, float ya, float xb, float yb)
{
    if (ya == yb) return;
    if (ya > yb) {
        float t = xa; xa = xb; xb = t;
        t = ya; ya = yb; yb = t;
    }
    /* entirely right of the screen: changes no span inside it */
    if (xa >= s_w && xb >= s_w) return;
    if (yb < 0 || ya > s_h) return;
    int y0 = (int)ceilf(ya - 0.5f), y1 = (int)ceilf(yb - 0.5f);
    if (y0 < 0) y0 = 0;
    if (y1 > s_h) y1 = s_h;
    if (y0 >= y1 || s_n_edges >= EDGE_MAX) return;
    edge_t *e = &s_edges[s_n_edges++];
    e->dxdy = (xb - xa) / (yb - ya);
    e->x = xa + ((float)y0 + 0.5f - ya) * e->dxdy;
    e->y0 = (int16_t)y0;
    e->y1 = (int16_t)y1;
}

static int edge_cmp(const void *a, const void *b)
{
    return ((const edge_t *)a)->y0 - ((const edge_t *)b)->y0;
}

/* Fills the polygon made of the collected edges and forgets them. */
static void fill_edges(uint16_t c, uint8_t prio)
{
    uint32_t n = s_n_edges;
    s_n_edges = 0;
    if (n < 1) return;
    qsort(s_edges, n, sizeof *s_edges, edge_cmp);
    uint32_t next = 0, n_act = 0;
    for (int y = s_edges[0].y0; y < s_h; y++) {
        while (next < n && s_edges[next].y0 == y) s_active[n_act++] = (uint16_t)next++;
        uint32_t k = 0, nx = 0;
        for (uint32_t i = 0; i < n_act; i++) {
            edge_t *e = &s_edges[s_active[i]];
            if (e->y1 <= y) continue;
            s_active[k++] = s_active[i];
            float x = e->x;
            e->x += e->dxdy;
            uint32_t j = nx++;   /* insertion sort, a row crosses few edges */
            while (j && s_xs[j - 1] > x) { s_xs[j] = s_xs[j - 1]; j--; }
            s_xs[j] = x;
        }
        n_act = k;
        /* edges right of the screen were dropped by add_edge(): an unpaired
         * crossing means the span runs to the right border */
        if ((nx & 1) && nx < EDGE_MAX) s_xs[nx++] = (float)s_w + 1;
        uint16_t *row = s_back + y * s_w;
        uint8_t *prow = s_prio + y * s_w;
        for (uint32_t i = 0; i + 1 < nx; i += 2) {
            float fa = s_xs[i] - 0.5f, fb = s_xs[i + 1] - 0.5f;
            int xa = fa <= 0 ? 0 : (int)ceilf(fa);
            int xb = fb >= s_w ? s_w : (int)ceilf(fb);
            for (int x = xa; x < xb; x++) {
                if (prow[x] <= prio) {
                    row[x] = c;
                    prow[x] = prio;
                }
            }
        }
        if (!n_act && next >= n) break;
    }
}

static inline void project(const render_t *r, int32_t lat, int32_t lon, float *x, float *y)
{
    *x = r->ox + (float)(lon - r->olon) * r->sx;
    *y = r->oy - (float)(lat - r->olat) * r->sy;
    turn(x, y);
}

/* Filled disc for the joint of two segments of a line `width` px wide: a half pixel smaller than
 * the line, so its edge stays inside the anti-aliased edge of the segments. */
static void joint_disc(float fx, float fy, int width, uint16_t c, uint8_t prio)
{
    float rad = 0.5f * width - 0.5f, rr = rad * rad + 0.25f;
    int cx = (int)lroundf(fx), cy = (int)lroundf(fy), n = (int)rad + 1;
    if (cx + n < 0 || cy + n < 0 || cx - n >= s_w || cy - n >= s_h) return;   /* most points of a base tile are off the screen */
    for (int y = -n; y <= n; y++) {
        for (int x = -n; x <= n; x++) {
            if ((float)(x * x + y * y) <= rr) put_px(cx + x, cy + y, c, prio);
        }
    }
}

/* Line widths in pixels, casing not counted, at the zooms of the live map (scale bar 500, 200, 100, 50, 20 m): thinner
 * when zoomed out, a more important road never thinner than a lesser one, the route (route_width) on top of them all.
 * Lines not listed keep the width of their style. */
static int line_width(const style_t *st, uint8_t zoom)
{
    static const uint8_t k_width[][MAP_ZOOM_MAX - MAP_ZOOM_MIN + 1] = {
        [L_MOTORWAY]    = { 3, 5, 6, 8, 10 },
        [L_PRIMARY]     = { 3, 5, 6, 8, 10 },
        [L_SECONDARY]   = { 2, 4, 5, 7, 9 },
        [L_TERTIARY]    = { 1, 3, 5, 6, 8 },
        [L_RESIDENTIAL] = { 1, 2, 4, 5, 7 },
        [L_SERVICE]     = { 1, 1, 2, 3, 4 },
        [L_PEDESTRIAN]  = { 1, 1, 2, 3, 4 },
        [L_TRACK]       = { 2, 2, 3, 3, 4 },
        [L_CYCLEWAY]    = { 2, 3, 3, 4, 5 },
        [L_WATER]       = { 2, 3, 4, 4, 5 },
    };
    if (st->width <= 1 || st->layer >= sizeof k_width / sizeof *k_width) return st->width;   /* railways, streams */
    int z = zoom < MAP_ZOOM_MIN ? 0 : zoom > MAP_ZOOM_MAX ? MAP_ZOOM_MAX - MAP_ZOOM_MIN : zoom - MAP_ZOOM_MIN;
    int w = k_width[st->layer][z];
    return w ? w : st->width;
}

/* The route and the way back to it: never thinner than the widest road. */
static int route_width(uint8_t zoom) { return zoom >= 18 ? 10 : zoom >= 17 ? 8 : zoom >= 16 ? 6 : zoom >= 15 ? 5 : 4; }

static void way_cb(const mapfile_way_t *w, void *ctx)
{
    render_t *r = ctx;
    int64_t t0 = esp_timer_get_time();
    const style_t *st = look_of_tags(r->map, w->tags, w->tag_count);
    r->blocks++;
    r->points += w->n_points;
    uint16_t color = style_color(st);
    if (st->area && st->light == 0 && st->dark == 0) color = s_dark ? k_bg_dark : k_bg_light;
    /* areas: rings of one polygon arrive as consecutive blocks, the first
     * one decides whether it is closed (fill) or not (outline only) */
    if (w->block == 0) {
        r->filling = st->area && s_edges && (r->map->layers & (1u << L_FILL)) && w->n_points >= 3 &&
                     (w->n_blocks > 1 || (w->lat[0] == w->lat[w->n_points - 1] &&
                                          w->lon[0] == w->lon[w->n_points - 1]));
        s_n_edges = 0;
    }
    bool outline = !st->area || !r->filling || (st->width && r->zoom >= 16);
    uint16_t lc = st->area && (r->filling || st->width) ? (s_dark ? st->ol_dark : st->ol_light) : color;
    uint8_t lprio = st->area && r->filling ? st->prio + 1 : st->prio;
    int lw = st->area ? 1 : st->width;
    bool cased = !st->area && (st->ol_light || st->ol_dark);
    cased = cased && r->zoom >= 14;
    if (s_snap && !st->area && !st->dash && (st->prio == P_MAJOR || st->prio == P_MINOR || st->prio == P_BIKE)) {
        lw = st->prio == P_MINOR ? 1 : 2;
        cased = false;
    }
    if (!s_snap && !st->area) {
        lw = line_width(st, r->zoom);
        if (lw == 1 && st->prio == P_MINOR && !st->dash) {   /* thin: no casing; by day in its colour, white would not show */
            cased = false;
            if (!s_dark) lc = st->ol_light;
        }
    }
    int phase = 0;
    bool named = !s_snap && !config_get()->map_no_street_names && !st->area && r->zoom >= 15 && (st->prio == P_MINOR || st->prio == P_MAJOR || st->prio == P_BIKE);
    mapnames_begin(named ? w->name : NULL);
    float fx0 = 0, fy0 = 0, fpx = 0, fpy = 0;
    for (int i = 0; i < w->n_points; i++) {
        float fx, fy;
        project(r, w->lat[i], w->lon[i], &fx, &fy);
        mapnames_point(fx, fy);
        if (r->filling) {
            if (i) add_edge(fpx, fpy, fx, fy);
            else { fx0 = fx; fy0 = fy; }
        }
        if (outline && i) {
            float cx0 = clampf(fpx), cy0 = clampf(fpy), cx1 = clampf(fx), cy1 = clampf(fy);
            if (cased) draw_line(cx0, cy0, cx1, cy1, s_dark ? st->ol_dark : st->ol_light, lw + 2, P_CASING);
            draw_dashed(cx0, cy0, cx1, cy1, lc, lw, lprio, st->dash, st->gap, &phase);
            if (lw >= 3 && !st->dash) {   /* round joints, so bends of wide roads have no notch */
                if (cased) joint_disc(cx1, cy1, lw + 2, s_dark ? st->ol_dark : st->ol_light, P_CASING);
                joint_disc(cx1, cy1, lw, lc, lprio);
            }
        }
        fpx = fx;
        fpy = fy;
    }
    if (r->filling) {
        add_edge(fpx, fpy, fx0, fy0);   /* close the ring */
        if (w->block + 1 == w->n_blocks) {
            int64_t t1 = esp_timer_get_time();
            fill_edges(color, st->prio);
            r->t_fill += esp_timer_get_time() - t1;
        }
    }
    r->t_draw += esp_timer_get_time() - t0;
}

static void fill_disc(int cx, int cy, int r, uint16_t c, uint8_t prio)
{
    for (int y = -r; y <= r; y++) {
        for (int x = -r; x <= r; x++) {
            if (x * x + y * y <= r * r) put_px(cx + x, cy + y, c, prio);
        }
    }
}

/* Symbol of a point layer: coloured rounded square with a white edge, the glyph is an alpha mask (ov_icons). */
static const struct { uint16_t color; const lv_image_dsc_t *big; } k_poi_style[L_COUNT] = {
    [L_DRINKING_WATER] = {RGB(0x00, 0x78, 0xd0), &ov_icon_poi_water_18},
    [L_BARS] = {RGB(0x8a, 0x4b, 0x12), &ov_icon_poi_bar_18},
    [L_BIKE_SHOPS] = {RGB(0x20, 0x20, 0x20), &ov_icon_poi_bike_18},
    [L_TOILETS] = {RGB(0x00, 0x7a, 0x5a), &ov_icon_poi_wc_18},
    [L_SHOPS] = {RGB(0xc0, 0x30, 0x60), &ov_icon_poi_shop_18},
    [L_LODGING] = {RGB(0x6a, 0x3a, 0xa0), &ov_icon_poi_bed_18},
    [L_PHARMACY] = {RGB(0x00, 0x9a, 0x50), &ov_icon_poi_pharm_18},
    [L_RESTAURANTS] = {RGB(0xb4, 0x3c, 0x1e), &ov_icon_poi_restaurant_18},
    [L_STATIONS] = {RGB(0x37, 0x47, 0x4f), &ov_icon_poi_train_18},
};

/* symbol of a point layer for the settings: disc colour as 0xRRGGBB and the white glyph */
uint32_t mapview_poi_rgb(int i)
{
    uint16_t c = k_poi_style[i].color;
    return (uint32_t)(((c >> 11) & 31) * 255 / 31) << 16 | (uint32_t)(((c >> 5) & 63) * 255 / 63) << 8 | ((c & 31) * 255 / 31);
}
const lv_image_dsc_t *mapview_poi_glyph(int i) { return mapview_layer_is_poi(i) ? k_poi_style[i].big : NULL; }

/* White over the pixel already there, `a` = 0..255 coverage. */
static inline uint16_t whiten(uint16_t c, int a)
{
    int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    r += (31 - r) * a / 255; g += (63 - g) * a / 255; b += (31 - b) * a / 255;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

/* Coverage 0..255 of a rounded square of half-size `h` and corner radius `r` at (px, py) from its centre. */
static int rrect_cover(float px, float py, float h, float r)
{
    float qx = fabsf(px) - (h - r), qy = fabsf(py) - (h - r);
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    float d = hypotf(ox, oy) + fminf(fmaxf(qx, qy), 0) - r;   /* signed distance, < 0 inside */
    float c = 0.5f - d;
    return c <= 0 ? 0 : c >= 1 ? 255 : (int)(c * 255);
}

/* Same symbol as the settings list (ov_pages.c poi_disc): 30 px rounded square, 2 px white edge, 18 px glyph. */
static void poi_draw(int layer, int x, int y)
{
    /* The shape is the same for every symbol: worked out once (cover of the edge square, of the inner one). */
    static uint8_t (*shape)[2];   /* under s_mtx; PSRAM, taken on first use */
    if (!shape) {
        shape = heap_caps_malloc(30 * 30 * sizeof *shape, MALLOC_CAP_SPIRAM);
        if (!shape) {   /* tried again at the next symbol; logged once */
            static bool warned;
            if (!warned) ESP_LOGW(TAG, "no memory for the point symbols");
            warned = true;
            return;
        }
        for (int k = 0; k < 30 * 30; k++) {
            float px = k % 30 - 14.5f, py = k / 30 - 14.5f;
            shape[k][0] = (uint8_t)rrect_cover(px, py, 15, 9);
            shape[k][1] = (uint8_t)rrect_cover(px, py, 13, 7);
        }
    }
    for (int j = 0; j < 30; j++) {
        for (int i = 0; i < 30; i++) {
            int ao = shape[j * 30 + i][0], ai = shape[j * 30 + i][1];
            if (ao) put_aa(x - 15 + i, y - 15 + j, RGB(0xff, 0xff, 0xff), P_POINT, ao);
            if (ai) put_aa(x - 15 + i, y - 15 + j, k_poi_style[layer].color, P_POINT, ai);
        }
    }
    const lv_image_dsc_t *g = k_poi_style[layer].big;
    for (int j = 0; j < (int)g->header.h; j++) {
        for (int i = 0; i < (int)g->header.w; i++) {
            int a = g->data[j * g->header.stride + i];
            int px = x - (int)g->header.w / 2 + i, py = y - (int)g->header.h / 2 + j;
            if (a && (unsigned)px < (unsigned)s_w && (unsigned)py < (unsigned)s_h)
                s_back[py * s_w + px] = whiten(s_back[py * s_w + px], a);
        }
    }
}

/* Rank of a `place=*` point for mapnames_place, -1 = not written at this zoom. */
static int place_rank(const char *tag, uint8_t zoom)
{
    if (strncmp(tag, "place=", 6)) return -1;
    static const char *const k_kind[] = { "city", "town", "village", "suburb", "hamlet" };
    for (int i = 0; i < 5; i++)
        if (!strcmp(tag + 6, k_kind[i])) return i < MAPNAMES_SMALL || zoom >= 15 ? i : -1;
    return -1;
}

/* Point-of-interest symbols (water, bars, restaurants, bike shops, toilets, shops, lodging) and place names. */
static void poi_cb(int32_t lat, int32_t lon, const uint16_t *tags, int ntags, const char *name, void *ctx)
{
    render_t *r = ctx;
    if (name[0] && !config_get()->map_no_place_names) {
        for (int i = 0; i < ntags; i++) {
            int rank = place_rank(r->map->mf.poi_tags[tags[i]], r->zoom);
            if (rank < 0) continue;
            float fx, fy;
            project(r, lat, lon, &fx, &fy);
            mapnames_place(fx, fy, name, rank);
            return;
        }
    }
    int layer = -1;
    for (int i = 0; i < ntags && layer < 0; i++) {
        const char *t = r->map->mf.poi_tags[tags[i]];
        if (!strcmp(t, "amenity=drinking_water")) layer = L_DRINKING_WATER;
        else if (!strcmp(t, "amenity=bar") || !strcmp(t, "amenity=cafe") || !strcmp(t, "amenity=pub")) layer = L_BARS;
        else if (!strcmp(t, "amenity=restaurant") || !strcmp(t, "amenity=fast_food")) layer = L_RESTAURANTS;
        else if (!strcmp(t, "amenity=toilets")) layer = L_TOILETS;
        else if (!strcmp(t, "shop=supermarket") || !strcmp(t, "shop=convenience")) layer = L_SHOPS;
        else if (!strcmp(t, "amenity=pharmacy")) layer = L_PHARMACY;
        else if (!strcmp(t, "tourism=hotel") || !strcmp(t, "tourism=hostel") || !strcmp(t, "tourism=alpine_hut") ||
                 !strcmp(t, "tourism=camp_site") || !strcmp(t, "tourism=caravan_site")) layer = L_LODGING;
        else if (!strcmp(t, "shop=bicycle") || !strcmp(t, "amenity=bicycle_repair_station")) layer = L_BIKE_SHOPS;
        else if (!strcmp(t, "railway=station") || !strcmp(t, "railway=halt")) layer = L_STATIONS;
    }
    if (layer < 0 || r->zoom < k_layer_min_zoom[layer] || !(r->map->layers & (1u << layer))) return;
    float fx, fy;
    project(r, lat, lon, &fx, &fy);
    int x = (int)lroundf(fx), y = (int)lroundf(fy);
    if (x < -16 || y < -16 || x > s_w + 16 || y > s_h + 16) return;   /* the symbol is 30 px wide */
    poi_draw(layer, x, y);
}

/* Renders one map around (lat, lon) into s_back. Returns the number of base tiles read. */
static int render_map(map_t *map, double lat, double lon, uint8_t zoom, uint32_t layers)
{
    map_apply_layers(map, layers);
    map->zoom = zoom;
    map->mf.filter = way_filter;
    map->mf.filter_ctx = map;
    if (map->gcj02) wgs_to_gcj(lat, lon, &lat, &lon);
    if (!mapfile_contains(&map->mf, (int32_t)(lat * 1e6), (int32_t)(lon * 1e6))) return 0;

    render_t r = { .map = map, .zoom = zoom };
    const mapfile_zoom_interval_t *z = NULL;
    /* our maps add only minor roads at zoom 11 (and ferries): a snapshot, which drops them, reads the ways of zoom 10 */
    for (uint8_t dz = s_snap && map->mf.ours && zoom == 11 ? 10 : zoom; dz > 0 && !z; dz--) {
        z = mapfile_interval(&map->mf, dz);
        if (z) r.data_zoom = dz;
    }
    if (!z) return 0;

    r.cx = mapfile_lon_to_px(lon, zoom);
    r.cy = mapfile_lat_to_py(lat, zoom);
    /* base tiles covering the screen */
    double f = ldexp(1.0, (int)z->base_zoom - (int)zoom) / 256.0;   /* display px -> base tile */
    double bx0, by0, bx1, by1;
    view_box(&bx0, &by0, &bx1, &by1);
    double tx0 = floor((r.cx + bx0) * f), tx1 = floor((r.cx + bx1) * f);
    double ty0 = floor((r.cy + by0) * f), ty1 = floor((r.cy + by1) * f);
    if (tx0 < 0) tx0 = 0;
    if (ty0 < 0) ty0 = 0;
    int tiles = 0;
    map->mf.ways = map->mf.skipped = map->mf.filtered = 0;
    int64_t t0 = esp_timer_get_time();

    for (double ty = ty0; ty <= ty1; ty++) {
        for (double tx = tx0; tx <= tx1; tx++) {
            uint32_t btx = (uint32_t)tx, bty = (uint32_t)ty;
            if (btx < z->tx0 || btx >= z->tx0 + z->tw || bty < z->ty0 || bty >= z->ty0 + z->th) continue;
            /* tile origin in microdegrees exactly as the file encodes it, and
             * the projection linearised around it (the lat scale is taken at
             * the tile's middle so the error stays below a pixel) */
            double olat_deg = mapfile_py_to_lat(bty * 256.0, z->base_zoom);
            double olon_deg = mapfile_px_to_lon(btx * 256.0, z->base_zoom);
            double mid_lat = mapfile_py_to_lat((bty + 0.5) * 256.0, z->base_zoom);
            map->mf.poi = poi_cb;
            map->mf.poi_ctx = &r;
            r.olat = (int32_t)(olat_deg * 1e6);
            r.olon = (int32_t)(olon_deg * 1e6);
            r.ox = (float)(mapfile_lon_to_px(r.olon / 1e6, zoom) - r.cx + s_w / 2.0);
            r.oy = (float)(mapfile_lat_to_py(r.olat / 1e6, zoom) - r.cy + s_mid_y);
            double map_px = 256.0 * ldexp(1.0, zoom);
            r.sx = (float)(map_px / 360e6);
            r.sy = (float)(map_px / 360e6 / cos(mid_lat * M_PI / 180.0));
            esp_err_t err = mapfile_read_base_tile(&map->mf, z, btx, bty, r.data_zoom, NULL, way_cb, &r);
            if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
                ESP_LOGW(TAG, "%s tile %lu/%lu: %s", map->name, (unsigned long)btx, (unsigned long)bty,
                         esp_err_to_name(err));
            }
            tiles++;
        }
    }
    int64_t t1 = esp_timer_get_time();
    ESP_LOGD(TAG, "%s z%u: %d tiles, %lu ways, %lu pts: read %d ms, draw %d ms (fill %d)", map->name, zoom, tiles,
             (unsigned long)map->mf.ways, (unsigned long)r.points, (int)((t1 - t0 - r.t_draw) / 1000),
             (int)(r.t_draw / 1000), (int)(r.t_fill / 1000));
    return tiles;
}

static void scale_bar_update(double lat, uint8_t zoom);

/* The loaded GPX route on top of the map: points are zoom-20 pixels, the
 * screen is a window at `zoom` around (cx, cy) (zoom-20 pixels too).
 * `dx`, `dy` shift the route like the position when the map is GCJ-02. */
static void screen_point(double x, double y, double cx20, double cy20, float scale, double dx, double dy,
                         int *sx, int *sy)
{
    float fx = (float)(x - cx20 + dx) * scale + s_w / 2.0f;
    float fy = (float)(y - cy20 + dy) * scale + s_mid_y;
    turn(&fx, &fy);
    *sx = (int)lroundf(fx);
    *sy = (int)lroundf(fy);
}

/* The <wpt> of the loaded GPX: a pin (head + tail, colours swap at night) and its name, drawn over the route. */
static void draw_waypoints(double cx20, double cy20, uint8_t zoom, double dx, double dy)
{
    static ov_climb_wpt_t *wpt;   /* under s_mtx; PSRAM, taken on first use */
    if (!wpt) wpt = heap_caps_malloc(OV_WPT_MAX * sizeof *wpt, MALLOC_CAP_SPIRAM);
    if (!wpt) return;             /* tried again at the next render */
    int n = ov_climb_wpts(wpt);
    float scale = ldexpf(1.0f, (int)zoom - 20);
    uint16_t head = s_dark ? RGB(0xe8, 0xe8, 0xe8) : RGB(0x18, 0x1c, 0x21);
    uint16_t dot = s_dark ? RGB(0x18, 0x1c, 0x21) : RGB(0xff, 0xff, 0xff);
    for (int i = 0; i < n; i++) {
        int sx, sy;
        screen_point(mapfile_lon_to_px(wpt[i].lon * 1e-7, 20), mapfile_lat_to_py(wpt[i].lat * 1e-7, 20), cx20, cy20,
                     scale, dx, dy, &sx, &sy);
        if (sx < -20 || sx > s_w + 20 || sy < -40 || sy > s_h + 20) continue;
        for (int y = sy - 9; y <= sy; y++) {                /* tail: the point is at (sx, sy) */
            int hw = (sy - y) * 6 / 9;
            for (int x = sx - hw; x <= sx + hw; x++) put_px(x, y, head, P_POINT);
        }
        fill_disc(sx, sy - 12, 8, head, P_POINT);
        fill_disc(sx, sy - 12, 3, dot, P_POINT);
        uint16_t fill = s_dark ? RGB(0x14, 0x17, 0x1c) : RGB(0xff, 0xff, 0xff);
        uint16_t edge = s_dark ? RGB(0x2d, 0x34, 0x3e) : RGB(0x14, 0x18, 0x1d);
        uint16_t ink = s_dark ? RGB(0xf2, 0xf5, 0xf8) : RGB(0x14, 0x18, 0x1d);
        mapnames_label(s_back, s_prio, sx + 11, sy - 21, wpt[i].name, fill, edge, ink, P_POINT);
    }
}

#define DONE_OFF_M 50.0f     /* further than this from the route the ridden part stays as it is */

/* Metres of the route already ridden, 0 out of a ride. */
static float route_done_m(void)
{
    static uint32_t gen;
    static float done;
    float left, off;
    if (gen != route_generation() || ride_mode() == RIDE_IDLE) done = 0;
    gen = route_generation();
    if (ride_mode() != RIDE_IDLE && route_remaining(&left, &off) && off <= DONE_OFF_M) done = route_length_m() - left;
    return done;
}

/* Direction arrows already drawn: where the route uses a road again, only those of the next passage are shown. */
#define ARROW_STEP 40        /* pixels along the route */
#define ARROW_MAX  128
typedef struct { int n; struct { int16_t x, y; } at[ARROW_MAX]; } arrows_t;

/* One arrow at (x, y) pointing along the unit vector (ux, uy). */
static void route_arrow(arrows_t *a, int x, int y, float ux, float uy, int rw)
{
    if (x < 0 || y < 0 || x >= s_w || y >= s_h || a->n == ARROW_MAX) return;
    for (int i = 0; i < a->n; i++) {
        float ex = a->at[i].x - x, ey = a->at[i].y - y;
        if (fabsf(ex * ux + ey * uy) <= ARROW_STEP / 2 + 1 && fabsf(ex * uy - ey * ux) <= rw) return;
    }
    a->at[a->n].x = (int16_t)x;
    a->at[a->n++].y = (int16_t)y;
    for (int side = -1; side <= 1; side += 2) {   /* chevron pointing forward */
        draw_line(x, y, x - (int)lroundf(ux * 3 - side * uy * 3), y - (int)lroundf(uy * 3 + side * ux * 3),
                  RGB(0xff, 0xff, 0xff), 1, P_ARROW);
    }
}

/* Is the ridden part drawn at (x, y)? 1 yes, 0 no, -1 not known: off the screen or under an arrow. */
static int ridden_at(float x, float y)
{
    int ix = (int)lroundf(x), iy = (int)lroundf(y);
    if (ix < 0 || iy < 0 || ix >= s_w || iy >= s_h) return -1;
    int i = iy * s_w + ix;
    if (s_prio[i] > P_ROUTE) return -1;
    return s_prio[i] == P_ROUTE && (s_back[i] == (s_dark ? k_trail_dark : k_trail_light)
                                    || s_back[i] == (s_dark ? k_again_dark : k_again_light));
}

#define AHEAD_STEP 6         /* pixels: the colour is chosen again this often */
#define LEAD_OFF   40        /* pixels away from ridden roads after which the next one is a return, not the road under us */
typedef struct {
    bool lead;               /* still on the road we are riding: full blue, ridden before or not */
    bool over;               /* on a road already ridden */
    float off;               /* pixels since the last one */
} ahead_t;

/* A piece of the route still to be ridden, after the ridden part is drawn: full blue, or paler on a road already
 * ridden that comes back later. It goes by what is on the screen: two lines side by side are two roads. */
static void draw_ahead(ahead_t *a, float x0, float y0, float x1, float y1, int rw)
{
    float dx = x1 - x0, dy = y1 - y0, len = hypotf(dx, dy);
    if (fmaxf(x0, x1) < -rw || fmaxf(y0, y1) < -rw || fminf(x0, x1) > s_w + rw || fminf(y0, y1) > s_h + rw) {
        if (a->lead && !a->over && (a->off += len) > LEAD_OFF) a->lead = false;
        return;
    }
    int n = (int)(len / AHEAD_STEP) + 1;
    float fx = len > 0 ? dx / len * rw : 0, fy = len > 0 ? dy / len * rw : 0;
    for (int k = 0; k < n; k++) {
        float t0 = (float)k / n, t1 = (float)(k + 1) / n;
        float mx = x0 + (t0 + t1) / 2 * dx, my = y0 + (t0 + t1) / 2 * dy;
        int here = ridden_at(mx, my);
        if (here == 0) a->over = false;
        else if (here > 0 && ridden_at(mx + fx, my + fy) > 0) a->over = true;   /* further on too: not just a crossing */
        a->off = a->over ? 0 : a->off + len / n;
        if (a->off > LEAD_OFF) a->lead = false;
        uint16_t c = a->over && !a->lead ? (s_dark ? k_again_dark : k_again_light) : (s_dark ? k_route_dark : k_route_light);
        draw_line(x0 + t0 * dx, y0 + t0 * dy, x0 + t1 * dx, y0 + t1 * dy, c, rw, P_ROUTE);
    }
}

/* Is the place LOOK_M further on a road already ridden? Only for a rider who is off the screen (map dragged away), where
 * there are no pixels to look at: it goes over all the ridden points. */
#define LOOK_M 60.0f
static bool ahead_ridden(const int32_t *x, const int32_t *y, const float *cum, size_t n, float done_m, float near)
{
    size_t k = 1;
    while (k + 1 < n && cum[k] < done_m + LOOK_M) k++;
    float seg = cum[k] - cum[k - 1], t = seg > 0 ? LV_CLAMP(0.0f, (done_m + LOOK_M - cum[k - 1]) / seg, 1.0f) : 1;
    float qx = x[k - 1] + t * (x[k] - x[k - 1]), qy = y[k - 1] + t * (y[k] - y[k - 1]);
    for (size_t i = 0; i + 1 < n && cum[i] < done_m; i++) {
        float ax = x[i] - qx, ay = y[i] - qy, dx = x[i + 1] - x[i], dy = y[i + 1] - y[i], l2 = dx * dx + dy * dy;
        float most = cum[i + 1] > done_m ? (done_m - cum[i]) / (cum[i + 1] - cum[i]) : 1;
        float u = l2 > 0 ? LV_CLAMP(0.0f, -(ax * dx + ay * dy) / l2, most) : 0;
        if (hypotf(ax + u * dx, ay + u * dy) <= near) return true;
    }
    return false;
}

/* The route: grey up to `done_m`, blue from there on (draw_ahead). The blue comes later, so it covers the grey. */
static void draw_route(double cx20, double cy20, uint8_t zoom, double dx, double dy, float done_m)
{
    static arrows_t arrows;      /* under s_mtx */
    const int32_t *x, *y, *ele;
    const float *cum;
    route_lock();
    size_t n = route_points(&x, &y);
    route_profile(&cum, &ele);
    float scale = ldexpf(1.0f, (int)zoom - 20);
    uint16_t grey = s_dark ? k_trail_dark : k_trail_light;
    int px = 0, py = 0, rw = route_width(zoom);
    float run = 0;               /* pixels since the last direction arrow */
    arrows.n = 0;
    ahead_t ahead = { .lead = true, .over = true };
    bool rider = false;          /* passed */
    for (size_t i = 0; i < n; i++) {
        int sx, sy;
        screen_point(x[i], y[i], cx20, cy20, scale, dx, dy, &sx, &sy);
        if (i && (sx != px || sy != py || i == n - 1)) {
            float len = hypotf((float)(sx - px), (float)(sy - py));
            float seg = cum[i] - cum[i - 1], t = seg > 0 ? (done_m - cum[i - 1]) / seg : done_m >= cum[i];
            t = LV_CLAMP(0.0f, t, 1.0f);           /* the part of this piece already ridden */
            float mx = px + t * (sx - px), my = py + t * (sy - py);
            draw_line(px, py, sx, sy, RGB(0xff, 0xff, 0xff), rw + 2, P_ROUTE_CASING);
            if (t > 0) draw_line(px, py, mx, my, grey, rw, P_ROUTE);
            if (t < 1 && !rider) {
                rider = true;
                if (done_m > 0 && (mx < 0 || my < 0 || mx >= s_w || my >= s_h))
                    ahead.over = ahead_ridden(x, y, cum, n, done_m, rw / scale);
            }
            if (t < 1) draw_ahead(&ahead, mx, my, sx, sy, rw);
            for (float at = ARROW_STEP - run; len > 0 && at <= len; at += ARROW_STEP) {
                if (t >= 1 || at < t * len) continue;
                float ux = (sx - px) / len, uy = (sy - py) / len;
                route_arrow(&arrows, px + (int)lroundf(ux * at), py + (int)lroundf(uy * at), ux, uy, rw);
            }
            run = fmodf(run + len, ARROW_STEP);
        }
        px = sx;
        py = sy;
    }
    /* start (green) and end (red) squares */
    if (n) {
        for (int k = 0; k < 2; k++) {
            size_t i = k ? n - 1 : 0;
            int sx, sy;
            screen_point(x[i], y[i], cx20, cy20, scale, dx, dy, &sx, &sy);
            uint16_t mc = k ? RGB(0xe0, 0x30, 0x30) : RGB(0x30, 0xb0, 0x40);
            for (int yy = -4; yy <= 4; yy++) for (int xx = -4; xx <= 4; xx++) put_px(sx + xx, sy + yy, mc, P_OVERLAY);
        }
    }
    route_unlock();
}

/* The way back to the track (ov_back), in yellow over the route. */
static void draw_back(double cx20, double cy20, uint8_t zoom, double dx, double dy)
{
    const int32_t *x, *y;
    ov_back_lock();
    size_t n = ov_back_points(&x, &y);
    float scale = ldexpf(1.0f, (int)zoom - 20);
    int rw = route_width(zoom);
    for (int pass = 0; pass < 2; pass++) {   /* a dark edge first: main roads are yellow too */
        int px = 0, py = 0;
        for (size_t i = 0; i < n; i++) {
            int sx, sy;
            screen_point(x[i], y[i], cx20, cy20, scale, dx, dy, &sx, &sy);
            if (i && (sx != px || sy != py))
                draw_line(px, py, sx, sy, pass ? RGB(0xff, 0xb0, 0x00) : RGB(0x14, 0x18, 0x1d), pass ? rw + 1 : rw + 5, P_OVERLAY);
            px = sx;
            py = sy;
        }
    }
    ov_back_unlock();
}

/* The path ridden so far (trail.h), same projection as the route; drawn
 * before the route and under it, which shows by itself what is done. */
static void draw_trail(double cx20, double cy20, uint8_t zoom, double dx, double dy)
{
    const int32_t *x, *y;
    trail_lock();
    size_t n = trail_points(&x, &y);
    float scale = ldexpf(1.0f, (int)zoom - 20);
    uint16_t c = s_dark ? k_trail_dark : k_trail_light;
    int px = 0, py = 0;
    for (size_t i = 0; i < n; i++) {
        int sx, sy;
        screen_point(x[i], y[i], cx20, cy20, scale, dx, dy, &sx, &sy);
        if (i && (sx != px || sy != py || i == n - 1)) draw_line(px, py, sx, sy, c, 3, P_ROUTE_CASING);
        px = sx;
        py = sy;
    }
    trail_unlock();
}

static void fill_triangle(const float *x, const float *y, uint16_t c)
{
    if (!s_edges) return;
    s_n_edges = 0;
    for (int i = 0; i < 3; i++) add_edge(x[i], y[i], x[(i + 1) % 3], y[(i + 1) % 3]);
    fill_edges(c, P_OVERLAY);
}

/* Point `len` pixels from (cx, cy) towards the screen angle `deg` (clockwise from up). */
static void polar(float cx, float cy, float deg, float len, float *x, float *y)
{
    float a = deg * (float)M_PI / 180.0f;
    *x = cx + len * sinf(a);
    *y = cy - len * cosf(a);
}

/* Bilinear coverage (0..255) of an A8 mask at (x, y) in pixel-centre units; outside = 0. */
static int mask_at(const lv_image_dsc_t *m, float x, float y)
{
    int w = (int)m->header.w, h = (int)m->header.h, st = (int)m->header.stride;
    float fx = x - 0.5f, fy = y - 0.5f;
    int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
    float tx = fx - x0, ty = fy - y0, v = 0;
    for (int k = 0; k < 4; k++) {
        int xx = x0 + (k & 1), yy = y0 + (k >> 1);
        if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
        v += m->data[yy * st + xx] * ((k & 1) ? tx : 1 - tx) * ((k >> 1) ? ty : 1 - ty);
    }
    return (int)(v + 0.5f);
}

/* Position arrow, drawn into the frame (the compass is drawn after it).
 * openvelo: position pointer from the two icon masks (ov_icons: white halo, light fill, then the blue outline),
 * drawn turned by `deg` around (cx, cy); the masks point up. */
static void draw_pointer(float cx, float cy, float deg, uint16_t fill, uint16_t line, uint16_t halo)
{
    const lv_image_dsc_t *mf = &ov_icon_arrow_fill_30, *ms = &ov_icon_arrow_stroke_30, *mh = &ov_icon_arrow_halo_30;
    float a = deg * (float)M_PI / 180.0f, co = cosf(a), si = sinf(a), half = mf->header.w / 2.0f;
    int r = (int)(half * 1.5f) + 1;
    for (int y = (int)cy - r; y <= (int)cy + r; y++) {
        for (int x = (int)cx - r; x <= (int)cx + r; x++) {
            if (x < 0 || y < 0 || x >= s_w || y >= s_h) continue;
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            float u = half + dx * co + dy * si, v = half - dx * si + dy * co;   /* back to the unturned mask */
            int ah = mask_at(mh, u, v), af = mask_at(mf, u, v), as = mask_at(ms, u, v);
            if (!ah && !af && !as) continue;
            uint16_t p = s_back[y * s_w + x];
            if (ah) p = mix565(p, halo, ah);   /* white edge: the route is blue too */
            if (af) p = mix565(p, fill, af);
            if (as) p = mix565(p, line, as);
            s_back[y * s_w + x] = p;
            s_prio[y * s_w + x] = P_OVERLAY;
        }
    }
}

static void draw_marker_compass(float heading, bool heading_up, float cx, float cy)
{
    float x[3], y[3];
    float arrow = heading_up ? 0 : heading;
    draw_pointer(cx, cy, arrow, RGB(0xbf, 0xd8, 0xff), RGB(0x0b, 0x5c, 0xe8), RGB(0xff, 0xff, 0xff));

    float north = heading_up ? -heading : 0;
    int cc = s_compass_cy;
    fill_disc(20, cc, 15, s_dark ? RGB(0x33, 0x37, 0x3d) : RGB(0xff, 0xff, 0xff), P_OVERLAY);
    for (int end = 0; end < 2; end++) {
        polar(20, cc, north + 180 * end, 12, &x[0], &y[0]);
        polar(20, cc, north + 90, 4, &x[1], &y[1]);
        polar(20, cc, north - 90, 4, &x[2], &y[2]);
        fill_triangle(x, y, end ? RGB(0x99, 0x99, 0x99) : RGB(0xe0, 0x30, 0x1e));
    }
}

static void pick_maps(double lat, double lon);
static void recenter_place(void);
static void sign_place(void);

/* The rider has dragged the map this far from a picture centred on (lat, lon): draw again now, without waiting for the
 * timer of refresh_cb. */
static bool dragged_from(double lat, double lon)
{
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    bool far = s_visible && s_panned &&
               (fabs(mapfile_lon_to_px(s_lon, s_zoom) - mapfile_lon_to_px(lon, s_zoom)) > MOVE_PX ||
                fabs(mapfile_lat_to_py(s_lat, s_zoom) - mapfile_lat_to_py(lat, s_zoom)) > MOVE_PX);
    xSemaphoreGive(s_mtx);
    return far;
}

/* Draws the job's picture (the map only: no route, no arrow) with the view of the live map swapped for it. */
static void snapshot_run(const snap_job_t *j)
{
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    int32_t sw = s_w, sh = s_h;
    bool sdark = s_dark;
    s_busy = true;
    s_snap = true;
    s_w = j->w;
    s_h = j->h;
    s_dark = theme_current() == THEME_DARK;
    double cx, cy;
    uint8_t zoom = ov_fit_view(j->x0, j->x1, j->y0, j->y1, j->w, j->h, OV_FIT_MARGIN, OV_FIT_ZMIN, OV_FIT_ZMAX, &cx, &cy);
    double lat = mapfile_py_to_lat(cy, 20), lon = mapfile_px_to_lon(cx, 20);
    rotate_view(0, false);
    pick_maps(lat, lon);
    uint32_t layers = (stored_layers() | LAYERS_ALWAYS) & ~LAYERS_NEVER;
    uint16_t bg = s_dark ? k_bg_dark : k_bg_light;
    for (int32_t i = 0; i < j->w * j->h; i++) s_back[i] = bg;
    memset(s_prio, 0, (size_t)j->w * j->h);
    mapnames_reset(j->w, j->h);
    int tiles = 0;
    for (int i = 0; i < s_nmaps; i++) tiles += render_map(&s_maps[i], lat, lon, zoom, layers);
    mapnames_draw(s_back, s_prio, P_ROUTE_CASING, s_dark ? RGB(0xe8, 0xe8, 0xe8) : RGB(0x22, 0x22, 0x22), bg);
    bool ok = tiles > 0;
    if (ok) memcpy(j->out, s_back, (size_t)j->w * j->h * 2);
    s_w = sw;   /* mapview_attach waits for s_mtx to change them, so nobody did meanwhile */
    s_h = sh;
    s_dark = sdark;
    s_snap = false;
    s_shown = false;   /* the buffers hold the snapshot: the live map draws again */
    s_busy = false;
    xSemaphoreGive(s_mtx);
    ui_lock();
    j->done(j->ctx, ok);
    ui_unlock();
}

static void render_task(void *arg)
{
    snap_job_t job;
    bool have_job;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
again:
        have_job = false;
        xSemaphoreTake(s_job_mtx, portMAX_DELAY);
        if (s_job_pending) { job = s_job; s_job_pending = false; have_job = true; }
        xSemaphoreGive(s_job_mtx);
        if (have_job) {
            snapshot_run(&job);
            if (!s_visible) continue;
        }
        xSemaphoreTake(s_mtx, portMAX_DELAY);
        if (!s_have_pos || !s_back || (!s_nmaps && !route_loaded())) { xSemaphoreGive(s_mtx); continue; }
        s_busy = true;
        double lat = s_lat, lon = s_lon;
        uint8_t zoom = s_zoom;
        int32_t w = s_w, h = s_h;
        s_dark = theme_current() == THEME_DARK;
        float heading = s_heading;
        bool heading_up = s_heading_up;
        rotate_view(heading_up ? heading : 0, heading_up);
        pick_maps(lat, lon);
        uint32_t stored = stored_layers(), layers = (stored | LAYERS_ALWAYS) & ~LAYERS_NEVER;
        int64_t t0 = esp_timer_get_time();

        uint16_t bg = s_dark ? k_bg_dark : k_bg_light;
        for (int32_t i = 0; i < w * h; i++) s_back[i] = bg;
        memset(s_prio, 0, (size_t)w * h);
        mapnames_reset(w, h);
        int tiles = 0;
        uint32_t ways = 0;
        double gcj_dx = 0, gcj_dy = 0;   /* route shift on a GCJ-02 map */
        for (int i = 0; i < s_nmaps; i++) {
            tiles += render_map(&s_maps[i], lat, lon, zoom, layers);
            ways += s_maps[i].mf.ways - s_maps[i].mf.filtered;   /* drawn ways */
            if (s_maps[i].gcj02 && mapfile_contains(&s_maps[i].mf, (int32_t)(lat * 1e6), (int32_t)(lon * 1e6))) {
                double glat, glon;
                wgs_to_gcj(lat, lon, &glat, &glon);
                gcj_dx = mapfile_lon_to_px(glon, 20) - mapfile_lon_to_px(lon, 20);
                gcj_dy = mapfile_lat_to_py(glat, 20) - mapfile_lat_to_py(lat, 20);
            }
        }
        uint32_t route_gen = route_generation() + (ov_back_generation() << 16), trail_gen = trail_generation();
        draw_trail(mapfile_lon_to_px(lon, 20), mapfile_lat_to_py(lat, 20), zoom, gcj_dx, gcj_dy);
        if (route_loaded()) draw_route(mapfile_lon_to_px(lon, 20), mapfile_lat_to_py(lat, 20), zoom, gcj_dx, gcj_dy,
                                       route_done_m());
        if (route_loaded()) draw_waypoints(mapfile_lon_to_px(lon, 20), mapfile_lat_to_py(lat, 20), zoom, gcj_dx, gcj_dy);
        draw_back(mapfile_lon_to_px(lon, 20), mapfile_lat_to_py(lat, 20), zoom, gcj_dx, gcj_dy);
        mapnames_draw(s_back, s_prio, P_ROUTE_CASING, s_dark ? RGB(0xe8, 0xe8, 0xe8) : RGB(0x22, 0x22, 0x22), bg);
        float mx = w / 2.0f, my = s_mid_y;
        if (s_panned) {   /* the arrow stays on the real position, which is no longer at its usual place */
            double dx = mapfile_lon_to_px(s_gps_lon, zoom) - mapfile_lon_to_px(lon, zoom);
            double dy = mapfile_lat_to_py(s_gps_lat, zoom) - mapfile_lat_to_py(lat, zoom);
            double th = heading_up ? heading * M_PI / 180.0 : 0;
            mx += (float)(dx * cos(th) + dy * sin(th));
            my -= (float)(dx * sin(th) - dy * cos(th));
        }
        draw_marker_compass(heading, heading_up, mx, my);
        int ms = (int)((esp_timer_get_time() - t0) / 1000);
        xSemaphoreGive(s_mtx);

        ui_lock();
        if (s_front && w == s_w && h == s_h) {   /* the area may have been resized meanwhile */
            memcpy(s_front, s_back, (size_t)w * h * 2);
            s_shown_lat = lat;
            s_shown_lon = lon;
            s_shown_zoom = zoom;
            s_shown_heading = heading;
            s_shown_heading_up = heading_up;
            s_arrow_pct = heading_up ? POS_PCT_AHEAD : 50;
            s_arrow_dx = mx - w / 2.0f;
            s_arrow_dy = my - s_mid_y;
            s_shown_dark = s_dark;
            s_shown_layers = stored;
            s_shown_names = names_off();
            s_shown_route = route_gen;
            s_shown_trail = trail_gen;
            s_shown_at = esp_timer_get_time();
            s_shown = true;
            scale_bar_update(lat, zoom);
            snprintf(s_status, sizeof s_status, "z%u %lu w %d ms%s", zoom, (unsigned long)ways, ms,
                     tiles || !s_nmaps ? "" : " off map");
            if (s_canvas) lv_obj_invalidate(s_canvas);
            recenter_place();   /* the arrow may have moved */
            sign_place();
            s_tiles = tiles > 0;
            if (s_nomap) lv_obj_set_hidden(s_nomap, s_tiles || !s_attached);
        }
        ui_unlock();
        s_busy = false;
        if (s_zoom != zoom || w != s_w || h != s_h) goto again;   /* zoomed / resized meanwhile */
        if (dragged_from(lat, lon)) {
            vTaskDelay(pdMS_TO_TICKS(20));   /* a moment for the interface, which needs s_mtx to follow the finger */
            goto again;
        }
    }
}

/* ---- UI side ------------------------------------------------------------- */
/* The box replaces the waiting label while the position is outside every map. */
static bool s_off_closed;   /* closed by a tap: until the position is on a map again */

static void off_box_tap_cb(lv_event_t *e)
{
    (void)e;
    s_off_closed = true;
    lv_obj_add_flag(s_offbox, LV_OBJ_FLAG_HIDDEN);
}

static bool off_map_calc(TickType_t wait, bool *off);

/* wait: how long to wait for s_mtx; if it does not come the box stays as it is until the next call */
static void off_map_show(TickType_t wait)
{
    if (!s_offbox) return;
    bool off = false;
    if (s_attached && !off_map_calc(wait, &off)) return;
    if (!off) s_off_closed = false;
    lv_obj_set_hidden(s_offbox, !off || s_off_closed);
    if (!off) return;
    lv_obj_set_hidden(s_nomap, true);
    /* here and not only on attach: day and night can change while the page is open */
    lv_obj_set_style_border_color(s_offbox, theme_colors()->fg, 0);
    lv_obj_set_style_image_recolor(lv_obj_get_child(s_offbox, 0), theme_colors()->fg, 0);
}

static void sync_recenter_btn(void);
static void sync_route_btn(void);
static void sync_map_btns(void);

/* The picture on the screen no longer fits the view: the zoom, the theme, the layers... changed, or the centre moved.
 * Under s_mtx and the interface lock. */
static bool view_old(void)
{
    if (!s_have_pos) return false;
    if (!s_shown || s_shown_zoom != s_zoom || s_shown_dark != (theme_current() == THEME_DARK)
        || s_shown_layers != stored_layers() || s_shown_names != names_off() || s_shown_route != route_generation() + (ov_back_generation() << 16)
        || s_shown_heading_up != s_heading_up
        || angle_diff(s_shown_heading, s_heading) > HEADING_REDRAW) return true;
    double dx = mapfile_lon_to_px(s_lon, s_zoom) - mapfile_lon_to_px(s_shown_lon, s_zoom);
    double dy = mapfile_lat_to_py(s_lat, s_zoom) - mapfile_lat_to_py(s_shown_lat, s_zoom);
    int px = ov_power_asleep() ? MOVE_PX : FOLLOW_PX;
    if (fabs(dx) > px || fabs(dy) > px) return true;
    /* the trail grew (or was reset) without the centre moving much: the
     * marker's tail catches up now and then rather than every second */
    return s_shown_trail != trail_generation() && esp_timer_get_time() - s_shown_at > (int64_t)TRAIL_REFRESH_MS * 1000;
}

void mapview_follow(void)
{
    if (!s_visible || !s_task || s_busy) return;
    if (xSemaphoreTake(s_mtx, 0) != pdTRUE) return;   /* a render has just started: refresh_cb looks again */
    bool need = view_old();
    xSemaphoreGive(s_mtx);
    if (need) xTaskNotifyGive(s_task);
}

/* Re-render when the centre drifted or the zoom changed (LVGL task). */
static void refresh_cb(lv_timer_t *t)
{
    /* A render holds s_mtx for its whole length: waiting for it here froze the interface
     * (37-121 ms measured on the device). Nothing here waits; if the mutex is taken it
     * tries again on the next tick (500 ms). */
    off_map_show(0);
    sync_recenter_btn();
    sync_route_btn();
    sync_map_btns();
    mapview_follow();
}

static lv_obj_t *s_scale_line, *s_scale_lbl;
int32_t mapview_top_y(void);
static lv_point_precise_t s_scale_pts[2];
static int32_t s_y;                     /* top of the map area inside the page */
int32_t mapview_top_y(void) { return s_y; }

/* Scale bar: the longest of 20 m .. 50 km that fits in ~80 px (LVGL task). */
static void scale_bar_update(double lat, uint8_t zoom)
{
    if (!s_scale_line) return;
    /* metres per pixel at this latitude */
    double mpp = 40075016.686 * cos(lat * M_PI / 180.0) / (256.0 * ldexp(1.0, zoom));
    static const int k_steps[] = { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000 };
    /* feet up to half a mile, then miles */
    static const float k_imp[] = { 30.48f, 60.96f, 152.4f, 304.8f, 804.672f, 1609.344f, 3218.688f, 8046.72f, 16093.44f, 32186.88f };
    static const char *const k_imp_txt[] = { "100 ft", "200 ft", "500 ft", "1000 ft", "0.5 mi", "1 mi", "2 mi", "5 mi", "10 mi", "20 mi" };
    bool imp = config_get()->imperial;
    float m = imp ? k_imp[0] : k_steps[0];
    int best = 0;
    for (int i = 0; i < (imp ? (int)(sizeof k_imp / sizeof *k_imp) : (int)(sizeof k_steps / sizeof *k_steps)); i++) {
        float step = imp ? k_imp[i] : k_steps[i];
        if (step / mpp <= 80) { m = step; best = i; }
    }
    int px = (int)(m / mpp);
    s_scale_pts[1].x = px;
    lv_line_set_points(s_scale_line, s_scale_pts, 2);
    if (imp) lv_label_set_text(s_scale_lbl, k_imp_txt[best]);
    else if (m >= 1000) lv_label_set_text_fmt(s_scale_lbl, tr("%d km"), (int)m / 1000);
    else lv_label_set_text_fmt(s_scale_lbl, tr("%d m"), (int)m);
}

static void zoom_in_cb(lv_event_t *e) { mapview_zoom_by(1); }
static void zoom_out_cb(lv_event_t *e) { mapview_zoom_by(-1); }

static void compass_cb(lv_event_t *e)
{
    s_heading_up = !s_heading_up;
    if (s_visible && s_task) xTaskNotifyGive(s_task);
}

static lv_obj_t *zoom_button(lv_obj_t *parent, const lv_image_dsc_t *icon, lv_event_cb_t cb, int32_t x, int32_t y)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, 28, 28);
    lv_obj_set_ext_click_area(b, 6);      /* a finger needs more than what is drawn */
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);   /* colours: sync_map_btns (theme) */
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_image_create(b);
    lv_image_set_src(l, icon);
    lv_obj_set_style_image_recolor_opa(l, LV_OPA_COVER, 0);   /* colour: sync_map_btns (theme) */
    lv_obj_center(l);
    return b;
}

static lv_obj_t *s_btn_in, *s_btn_out, *s_btn_recenter, *s_btn_route_off;
static int s_zoom_btn_theme = -1, s_route_btn_theme = -1;   /* the theme their colours were set for */

/* Dragging the map moves the centre (LVGL task). Screen drag -> metres, turned by the heading in heading-up view. */
static void pan_cb(lv_event_t *e)
{
    (void)e;
    lv_point_t v;
    lv_indev_get_vect(lv_indev_active(), &v);
    if (!v.x && !v.y) return;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    if (s_have_pos) {
        double mpp = 40075016.686 * cos(s_lat * M_PI / 180.0) / (256.0 * ldexp(1.0, s_zoom));
        double th = s_heading_up ? s_heading * M_PI / 180.0 : 0;
        double right = -v.x * mpp, fwd = v.y * mpp;      /* the map follows the finger: the centre goes the other way */
        double north = fwd * cos(th) - right * sin(th), east = fwd * sin(th) + right * cos(th);
        s_lat += north / 111320.0;
        s_lon += east / (111320.0 * cos(s_lat * M_PI / 180.0));
        s_panned = true;
        s_pan_us = esp_timer_get_time();
    }
    xSemaphoreGive(s_mtx);
    if (s_task && !s_busy && s_shown && dragged_from(s_shown_lat, s_shown_lon)) xTaskNotifyGive(s_task);
    if (s_panned && s_attached && s_btn_recenter) lv_obj_remove_flag(s_btn_recenter, LV_OBJ_FLAG_HIDDEN);
    recenter_place();
    sign_place();   /* the town sign moves above Recenter */
}

void mapview_recenter(void)
{
    if (!s_mtx) return;   /* the map is not created yet */
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    s_panned = false;
    if (s_have_pos && !s_override) { s_lat = s_gps_lat; s_lon = s_gps_lon; }
    xSemaphoreGive(s_mtx);
    if (s_btn_recenter) lv_obj_add_flag(s_btn_recenter, LV_OBJ_FLAG_HIDDEN);
    sign_place();
    if (s_visible && s_task) xTaskNotifyGive(s_task);
}

static void recenter_cb(lv_event_t *e)
{
    (void)e;
    mapview_recenter();
}

/* "Remove the route": asks first, the page owns the dialog (openvelo canvas TogliPercorso). */
static void route_off_cb(lv_event_t *e)
{
    (void)e;
    ov_pages_ask_remove_route();
}

/* Zoom and route buttons take the theme colours as in the canvas; day and night can change while the page is open. */
static void sync_map_btns(void)
{
    if (s_zoom_btn_theme == (int)theme_current()) return;   /* nothing to do while the theme is the same */
    s_zoom_btn_theme = (int)theme_current();
    lv_obj_t *z[] = { s_btn_in, s_btn_out };
    for (size_t i = 0; i < 2; i++) {
        if (!z[i]) continue;
        lv_obj_set_style_bg_color(z[i], theme_colors()->panel, 0);
        lv_obj_set_style_border_color(z[i], theme_colors()->line, 0);
        lv_obj_set_style_image_recolor(lv_obj_get_child(z[i], 0), theme_colors()->fg, 0);
    }
}

/* Only while a route is loaded. */
static void sync_route_btn(void)
{
    if (!s_btn_route_off) return;
    bool show = s_attached && route_loaded();
    lv_obj_set_hidden(s_btn_route_off, !show);
    if (!show || s_route_btn_theme == (int)theme_current()) return;   /* as in sync_map_btns; set only while shown */
    s_route_btn_theme = (int)theme_current();
    lv_obj_set_style_bg_color(s_btn_route_off, theme_colors()->panel, 0);
    lv_obj_set_style_border_color(s_btn_route_off, theme_colors()->line, 0);
    lv_obj_set_style_image_recolor(lv_obj_get_child(s_btn_route_off, 0), theme_colors()->fg, 0);
}

/* The button follows s_panned: the GPS task may have recentred by itself (LVGL task). */
static void sync_recenter_btn(void)
{
    if (!s_btn_recenter) return;
    if (xSemaphoreTake(s_mtx, 0) != pdTRUE) { sign_place(); return; }   /* a render runs: next tick */
    bool panned = s_panned;
    xSemaphoreGive(s_mtx);
    lv_obj_set_hidden(s_btn_recenter, !(panned && s_attached));
    recenter_place();
    sign_place();
}

static lv_obj_t *s_sign;

void mapview_sign_hide(void)
{
    if (s_sign) lv_obj_delete(s_sign);   /* sign_gone_cb clears the pointer */
}

/* the page that holds the sign may be deleted: forget the pointer then */
static void sign_gone_cb(lv_event_t *e)
{
    if (lv_event_get_target(e) == s_sign) s_sign = NULL;
}

/* a tap on the sign takes it away (not from inside its own event) */
static void sign_tap_cb(lv_event_t *e)
{
    (void)e;
    if (s_sign) lv_obj_delete_async(s_sign);
}

/* An object of w x h in the middle of a map of mw x mh, `up` px above its lower edge: the px that keep it off the position
 * arrow, centred on (ax, ay). It goes just above the arrow when it would cover it, and never over the top of the map. */
static int32_t low_place(int32_t mw, int32_t mh, float ax, float ay, int32_t w, int32_t h, int32_t up)
{
    enum { ARROW_R = 17 };               /* half of the arrow with its white edge */
    int32_t low = mh - up, most = mh - h - 4;
    if (fabsf(ax - mw / 2.0f) < w / 2.0f + ARROW_R && ay + ARROW_R > low - h && ay - ARROW_R < low) {
        int32_t above = mh - (int32_t)ay + ARROW_R + 3;
        if (above > up) up = above;
    }
    if (up > most) up = most;
    return up < 0 ? 0 : up;
}

/* Puts `o` there and returns the px used (LVGL task). The size comes from the canvas: a snapshot changes s_w and s_h. */
static int32_t place_low(lv_obj_t *o, int32_t up)
{
    lv_obj_update_layout(o);
    int32_t mw = lv_obj_get_width(s_canvas), mh = lv_obj_get_height(s_canvas);
    up = low_place(mw, mh, mw / 2.0f + s_arrow_dx, mh * s_arrow_pct / 100.0f + s_arrow_dy,
                   lv_obj_get_width(o), lv_obj_get_height(o), up);
    lv_obj_align_to(o, s_canvas, LV_ALIGN_BOTTOM_MID, 0, -up);
    return up;
}

static int32_t s_recenter_up = 12;       /* px between Recenter and the lower edge of the map */

static void recenter_place(void)
{
    if (!s_canvas || !s_btn_recenter || lv_obj_has_flag(s_btn_recenter, LV_OBJ_FLAG_HIDDEN)) return;
    s_recenter_up = place_low(s_btn_recenter, 12);
}

/* Recenter's place, or just above that button while it is shown */
static void sign_place(void)
{
    if (!s_sign || !s_canvas) return;
    int32_t up = 12;
    if (s_btn_recenter && !lv_obj_has_flag(s_btn_recenter, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_update_layout(s_btn_recenter);
        up = s_recenter_up + lv_obj_get_height(s_btn_recenter) + 4;
    }
    place_low(s_sign, up);
    lv_obj_move_foreground(s_sign);
}

/* An Italian place name sign: white, black border and capitals. */
bool mapview_sign_show(const char *name)
{
    if (!s_canvas || !s_attached || !s_visible) return false;
    mapview_sign_hide();
    char upper[48];
    size_t i = 0;
    for (; name[i] && i < sizeof upper - 1; i++) upper[i] = (char)toupper((unsigned char)name[i]);
    upper[i] = 0;
    s_sign = lv_obj_create(lv_obj_get_parent(s_canvas));
    lv_obj_remove_style_all(s_sign);
    lv_obj_set_size(s_sign, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(s_sign, s_w - 8, 0);
    lv_obj_set_style_bg_color(s_sign, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_sign, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_sign, lv_color_black(), 0);
    lv_obj_set_style_border_width(s_sign, 2, 0);
    lv_obj_set_style_radius(s_sign, 4, 0);
    lv_obj_set_style_pad_hor(s_sign, 9, 0);
    lv_obj_set_style_pad_ver(s_sign, 6, 0);
    lv_obj_add_flag(s_sign, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_sign, sign_tap_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(s_sign);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(l, lv_color_black(), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(l, upper);
    lv_obj_add_event_cb(s_sign, sign_gone_cb, LV_EVENT_DELETE, NULL);
    sign_place();
    return true;
}

/* Places the widgets for a map area of w x h at (0, y) and brings them to
 * the front (the datapage strip may have been rebuilt underneath). */
static void place_widgets(void)
{
    lv_obj_set_pos(s_compass, s_x, s_y + s_compass_cy - COMPASS_Y);
    lv_obj_set_width(s_nomap, s_w - 16);
    lv_obj_set_pos(s_nomap, s_x + 8, s_y + 12);
    if (s_btn_route_off) lv_obj_set_pos(s_btn_route_off, s_x + 8, s_y + s_compass_cy + 21);   /* canvas: 36 px under the compass */
    lv_obj_set_pos(s_btn_in, s_x + s_w - 34, s_y + s_h - 74);
    lv_obj_set_pos(s_btn_out, s_x + s_w - 34, s_y + s_h - 34);
    lv_obj_set_pos(s_scale_line, s_x + 8, s_y + s_h - 10);
    lv_obj_align_to(s_scale_lbl, s_scale_line, LV_ALIGN_OUT_TOP_LEFT, 0, -2);
    lv_obj_align_to(s_btn_recenter, s_canvas, LV_ALIGN_BOTTOM_MID, 0, -12);
    recenter_place();
    lv_obj_set_width(s_offbox, s_w - 32 > 208 ? 208 : s_w - 32);
    lv_obj_set_hidden(lv_obj_get_child(s_offbox, 0), s_h < 180);   /* a small cell drops the icon, a smaller one the text */
    lv_obj_set_hidden(lv_obj_get_child(s_offbox, 2), s_h < 130);
    lv_obj_align_to(s_offbox, s_canvas, LV_ALIGN_CENTER, 0, 0);
    lv_obj_t *objs[] = { s_canvas, s_compass, s_nomap, s_btn_in, s_btn_out, s_btn_recenter, s_btn_route_off, s_scale_line, s_scale_lbl, s_offbox };
    for (size_t i = 0; i < sizeof objs / sizeof objs[0]; i++) lv_obj_move_foreground(objs[i]);
    sign_place();
}

lv_obj_t *mapview_create(lv_obj_t *parent, int32_t y, int32_t w, int32_t h)
{
    s_w = w;
    s_h = h;
    s_y = y;
    if (!s_front) {
        /* sized for the whole area below the header; mapview_set_area() only shrinks */
        s_front = heap_caps_malloc((size_t)w * h * 2, MALLOC_CAP_SPIRAM);
        s_back = heap_caps_malloc((size_t)w * h * 2, MALLOC_CAP_SPIRAM);
        s_prio = heap_caps_malloc((size_t)w * h, MALLOC_CAP_SPIRAM);
        s_edges = heap_caps_malloc(EDGE_MAX * sizeof *s_edges, MALLOC_CAP_SPIRAM);
        s_active = heap_caps_malloc(EDGE_MAX * sizeof *s_active, MALLOC_CAP_SPIRAM);
        s_xs = heap_caps_malloc(EDGE_MAX * sizeof *s_xs, MALLOC_CAP_SPIRAM);
        if (!s_edges || !s_active || !s_xs) {
            ESP_LOGW(TAG, "no PSRAM for area filling, outlines only");
            free(s_edges);
            s_edges = NULL;
        }
    }
    if (!s_front || !s_back || !s_prio) {
        ESP_LOGE(TAG, "no PSRAM for the map buffers");
        return NULL;
    }
    s_max_w = w;
    s_max_h = h;
    s_x = 0;
    uint16_t bg = theme_current() == THEME_DARK ? k_bg_dark : k_bg_light;
    for (int32_t i = 0; i < w * h; i++) s_front[i] = bg;

    s_canvas = lv_canvas_create(parent);
    lv_canvas_set_buffer(s_canvas, s_front, w, h, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(s_canvas, 0, y);

    /* the position arrow and the compass are drawn into the frame */
    s_compass = lv_obj_create(parent);
    lv_obj_remove_style_all(s_compass);
    lv_obj_set_size(s_compass, 48, 48);
    lv_obj_add_event_cb(s_compass, compass_cb, LV_EVENT_CLICKED, NULL);

    s_nomap = lv_label_create(parent);
    lv_obj_set_style_text_font(s_nomap, ui_font(&lv_font_montserrat_14), 0);
    lv_obj_add_style(s_nomap, &theme_st_muted, 0);
    lv_label_set_text(s_nomap, tr(s_nmaps || route_loaded() ? "Waiting for a GPS fix" : "No maps in " OV_MAP_DIR));
    lv_obj_set_style_text_align(s_nomap, LV_TEXT_ALIGN_CENTER, 0);

    s_offbox = lv_obj_create(parent);   /* canvas "MappaMancante" */
    lv_obj_remove_style_all(s_offbox);
    lv_obj_add_style(s_offbox, &theme_st_bg, 0);
    lv_obj_set_style_bg_opa(s_offbox, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_offbox, 14, 0);
    lv_obj_set_style_border_width(s_offbox, 1, 0);
    lv_obj_set_style_border_color(s_offbox, theme_colors()->fg, 0);
    lv_obj_set_style_border_opa(s_offbox, LV_OPA_20, 0);
    lv_obj_set_style_pad_all(s_offbox, 10, 0);
    lv_obj_set_style_pad_row(s_offbox, 6, 0);
    lv_obj_set_height(s_offbox, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_offbox, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(s_offbox, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_offbox, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_offbox, off_box_tap_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_set_flex_align(s_offbox, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *l = lv_label_create(s_offbox);
        lv_obj_set_width(l, LV_PCT(100));
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(l, ui_font(i ? &lv_font_montserrat_12 : &lv_font_montserrat_14), 0);
        lv_obj_add_style(l, i ? &theme_st_muted : &theme_st_text, 0);
        lv_label_set_text(l, tr(i ? "You are outside the map area on the card. Recording continues." : "Map not available"));
    }
    lv_obj_t *icon = lv_image_create(s_offbox);   /* last child: the others keep their index */
    lv_image_set_src(icon, &ov_icon_map_30);
    lv_obj_set_style_image_recolor(icon, theme_colors()->fg, 0);
    lv_obj_set_style_image_recolor_opa(icon, LV_OPA_60, 0);
    lv_obj_move_to_index(icon, 0);

    s_btn_in = zoom_button(parent, &ov_icon_plus_22, zoom_in_cb, 0, 0);
    s_btn_out = zoom_button(parent, &ov_icon_minus_22, zoom_out_cb, 0, 0);
    lv_obj_add_flag(s_canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_canvas, pan_cb, LV_EVENT_PRESSING, NULL);
    s_btn_recenter = lv_button_create(parent);
    lv_obj_set_style_bg_color(s_btn_recenter, theme_colors()->accent, 0);
    lv_obj_set_style_radius(s_btn_recenter, 16, 0);
    lv_obj_set_style_pad_hor(s_btn_recenter, 16, 0);
    lv_obj_set_style_pad_ver(s_btn_recenter, 8, 0);
    lv_obj_set_style_shadow_width(s_btn_recenter, 0, 0);   /* no shadow: flat, like the other buttons */
    lv_obj_set_flex_flow(s_btn_recenter, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_btn_recenter, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_btn_recenter, 6, 0);
    lv_obj_t *ri2 = lv_image_create(s_btn_recenter);
    lv_image_set_src(ri2, &ov_icon_nav_14);
    lv_obj_set_style_image_recolor(ri2, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(ri2, LV_OPA_COVER, 0);
    lv_obj_t *rl = lv_label_create(s_btn_recenter);
    lv_obj_set_style_text_font(rl, ui_font(&lv_font_montserrat_14), 0);
    lv_obj_set_style_text_color(rl, lv_color_white(), 0);
    lv_label_set_text(rl, tr("Recenter"));
    lv_obj_add_event_cb(s_btn_recenter, recenter_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(s_btn_recenter, LV_OBJ_FLAG_HIDDEN);

    s_btn_route_off = lv_button_create(parent);
    lv_obj_set_size(s_btn_route_off, 30, 30);
    lv_obj_set_ext_click_area(s_btn_route_off, 6);
    lv_obj_set_style_pad_all(s_btn_route_off, 0, 0);
    lv_obj_set_style_radius(s_btn_route_off, 8, 0);
    lv_obj_set_style_bg_opa(s_btn_route_off, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_btn_route_off, 1, 0);
    lv_obj_set_style_shadow_width(s_btn_route_off, 0, 0);
    lv_obj_t *ri = lv_image_create(s_btn_route_off);   /* first child: sync_route_btn recolours it */
    lv_image_set_src(ri, &ov_icon_routeoff_17);
    lv_obj_center(ri);
    lv_obj_add_event_cb(s_btn_route_off, route_off_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(s_btn_route_off, LV_OBJ_FLAG_HIDDEN);
    s_zoom_btn_theme = s_route_btn_theme = -1;   /* new objects: colours not set yet */
    sync_map_btns();

    /* scale bar, bottom left */
    s_scale_pts[0].x = 0; s_scale_pts[0].y = 0;
    s_scale_pts[1].x = 60; s_scale_pts[1].y = 0;
    s_scale_line = lv_line_create(parent);
    lv_line_set_points(s_scale_line, s_scale_pts, 2);
    lv_obj_set_style_line_width(s_scale_line, 3, 0);
    lv_obj_set_style_line_color(s_scale_line, lv_color_make(0x30, 0x30, 0x30), 0);
    lv_obj_set_style_line_color(s_scale_line, theme_colors()->fg, 0);
    lv_obj_set_clickable(s_scale_line, false);
    s_scale_lbl = lv_label_create(parent);
    lv_obj_set_style_text_font(s_scale_lbl, ui_font(&lv_font_montserrat_14), 0);
    lv_obj_add_style(s_scale_lbl, &theme_st_text, 0);
    lv_label_set_text(s_scale_lbl, "");
    place_widgets();
    mapview_detach();   /* hidden until a page cell takes it (mapview_attach) */

    if (!s_mtx) s_mtx = xSemaphoreCreateMutex();
    if (!s_job_mtx) s_job_mtx = xSemaphoreCreateMutex();
    if (!s_task) {
        xTaskCreate(render_task, "mapview", 8192, NULL, 2, &s_task);
    }
    if (!s_timer) s_timer = lv_timer_create(refresh_cb, REFRESH_MS, NULL);
    return s_canvas;
}

static lv_obj_t **map_objs(size_t *n)
{
    static lv_obj_t *objs[10];
    lv_obj_t *o[] = { s_canvas, s_compass, s_nomap, s_btn_in, s_btn_out, s_btn_recenter, s_btn_route_off, s_scale_line, s_scale_lbl, s_offbox };
    memcpy(objs, o, sizeof o);
    *n = sizeof o / sizeof o[0];
    return objs;
}

/* Puts the map into the w x h cell at (x, y) of `parent` (a data page): all its widgets move there. */
void mapview_attach(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h)
{
    if (!s_canvas) return;
    if (w > s_max_w) w = s_max_w;
    if (h > s_max_h) h = s_max_h;
    if (w < 80) w = 80;
    if (h < 40) h = 40;
    size_t n;
    lv_obj_t **o = map_objs(&n);
    for (size_t i = 0; i < n; i++) {
        lv_obj_set_parent(o[i], parent);
        lv_obj_remove_flag(o[i], LV_OBJ_FLAG_HIDDEN);
    }
    /* the last picture stays until the new one is drawn (no blank flash after a pause or a menu),
     * as long as it has the same size and palette */
    bool dark = theme_current() == THEME_DARK;
    bool keep = s_shown && w == s_w && h == s_h && s_shown_dark == dark;
    s_x = x;
    s_y = y;
    xSemaphoreTake(s_mtx, portMAX_DELAY);   /* a snapshot in progress has the size for itself */
    s_w = w;
    s_h = h;
    xSemaphoreGive(s_mtx);
    uint16_t bg = dark ? k_bg_dark : k_bg_light;
    if (!keep)
        for (int32_t i = 0; i < w * h; i++) s_front[i] = bg;
    lv_canvas_set_buffer(s_canvas, s_front, w, h, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(s_canvas, x, y);
    lv_obj_set_style_line_color(s_scale_line, theme_colors()->fg, 0);
    place_widgets();
    lv_obj_set_hidden(s_nomap, s_tiles);
    lv_obj_set_hidden(s_btn_recenter, !s_panned);
    recenter_place();
    sign_place();
    s_attached = true;
    sync_route_btn();   /* the loop above un-hid it: hide it again and set its colours before the first frame */
    sync_map_btns();
    s_shown = false;
    s_compass_cy = compass_cy();
    place_widgets();
    off_map_show(portMAX_DELAY);
    mapview_set_visible(true);
}

/* The page with the map is not shown (or has none). */
void mapview_detach(void)
{
    if (!s_canvas) return;
    s_attached = false;
    s_visible = false;
    mapview_sign_hide();
    size_t n;
    lv_obj_t **o = map_objs(&n);
    for (size_t i = 0; i < n; i++) {
        lv_obj_add_flag(o[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_parent(o[i], lv_screen_active());   /* the page it was in may be deleted */
    }
}

bool mapview_owns(const lv_obj_t *obj)
{
    if (!s_attached || !obj) return false;
    size_t n;
    lv_obj_t **o = map_objs(&n);
    for (size_t i = 0; i < n; i++) if (o[i] == obj) return true;
    return false;
}

void mapview_set_visible(bool visible)
{
    s_visible = visible;
    if (visible && s_task) xTaskNotifyGive(s_task);
}

void mapview_zoom_by(int delta)
{
    ui_lock();
    int z = (int)s_zoom + delta;
    if (z < ZOOM_MIN) z = ZOOM_MIN;
    if (z > ZOOM_MAX) z = ZOOM_MAX;
    s_turn_zoomed = false;
    map_zoom_manual(&s_auto_zoom, z, esp_timer_get_time() / 1000);
    s_zoom = s_auto_zoom.zoom;
    if (s_visible && s_task) xTaskNotifyGive(s_task);
    ui_unlock();
}

void mapview_update_speed(float speed_kmh, bool valid)
{
    ui_lock();
    uint8_t zoom = map_zoom_update(&s_auto_zoom, speed_kmh, valid,
                                  config_get()->map_auto_zoom, esp_timer_get_time() / 1000);
    if (!s_turn_zoomed && zoom != s_zoom) {
        s_zoom = zoom;
        if (s_visible && s_task) xTaskNotifyGive(s_task);
    }
    ui_unlock();
}

uint8_t mapview_zoom(void) { return s_zoom; }
bool mapview_visible(void) { return s_visible; }

void mapview_compass_low(bool low)
{
    s_compass_is_low = low;
    int cy = compass_cy();
    if (cy == s_compass_cy) return;
    s_compass_cy = cy;
    if (s_compass) lv_obj_set_pos(s_compass, s_x, s_y + cy - COMPASS_Y);
    if (s_btn_route_off) lv_obj_set_pos(s_btn_route_off, s_x + 8, s_y + cy + 21);
    s_shown = false;   /* draw it again */
    if (s_visible && s_task) xTaskNotifyGive(s_task);
}

void mapview_turn_zoom(bool near)
{
    ui_lock();
    if (near != s_turn_near) {
        s_turn_near = near;
        if (near && s_zoom < TURN_ZOOM) {
            s_before_turn = s_zoom;
            s_zoom = TURN_ZOOM;
            s_turn_zoomed = true;
        } else if (!near && s_turn_zoomed) {
            s_zoom = s_before_turn;
            s_turn_zoomed = false;
        }
        if (s_visible && s_task) xTaskNotifyGive(s_task);
    }
    ui_unlock();
}

typedef struct {
    const mapfile_t *mf;
    double lat, lon;
    float m_lon;
    ov_arms_t *arms;   /* NULL: not asked for */
    ov_ways_t *ways;   /* NULL: no memory for it */
    ov_roads_t *roads; /* NULL: not asked for */
    bool failed;       /* some roads could not be read */
} around_ctx_t;

static void around_cb(const mapfile_way_t *w, void *ctx)
{
    static float *east, *north;   /* under s_mtx; one PSRAM block taken on first use (16 KB less internal .bss) */
    around_ctx_t *c = ctx;
    if (!east) {
        east = malloc(2 * MAPFILE_MAX_POINTS * sizeof *east);
        if (!east) {
            static bool warned;
            if (!warned) { warned = true; ESP_LOGW(TAG, "no PSRAM for the junction scratch: turns and junctions not detected"); }
            c->failed = true;
            return;
        }
        north = east + MAPFILE_MAX_POINTS;
    }
    const char *road = NULL;
    bool bikes = false;
    for (int i = 0; i < w->tag_count; i++) {
        if (w->tags[i] >= c->mf->n_way_tags) continue;
        const char *tag = c->mf->way_tags[w->tags[i]];
        if (!road && strncmp(tag, "highway=", 8) == 0) road = tag;
        bikes |= ov_way_bikes(tag);
    }
    if (!road || w->n_points > MAPFILE_MAX_POINTS) return;
    for (int i = 0; i < w->n_points; i++) {
        east[i] = (float)(w->lon[i] - c->lon * 1e6) * c->m_lon;
        north[i] = (float)(w->lat[i] - c->lat * 1e6) * 0.11132f;
    }
    ov_way_t kind = ov_way_kind(road, bikes);
    if (c->arms) ov_arms_way(c->arms, east, north, w->n_points, w->name, kind);
    if (c->ways) ov_ways_add(c->ways, east, north, w->n_points, w->name, kind);
    if (c->roads) ov_roads_add(c->roads, east, north, w->n_points, kind);
}

/* Reads the ways of the tiles touched by a box around the point (half sides in degrees). Under s_mtx.
 * False when no map covers it. */
static bool read_around(double lat, double lon, double d_lat, double d_lon, around_ctx_t *c)
{
    for (int i = 0; i < s_nmaps; i++) {
        mapfile_t *mf = &s_maps[i].mf;
        double la = lat, lo = lon;
        if (s_maps[i].gcj02) wgs_to_gcj(la, lo, &la, &lo);
        const mapfile_zoom_interval_t *z = mapfile_interval(mf, 15);
        if (!z || !mapfile_contains(mf, (int32_t)(la * 1e6), (int32_t)(lo * 1e6))) continue;
        c->mf = mf;
        c->lat = la;
        c->lon = lo;
        c->m_lon = 0.11132f * (float)cos(la * M_PI / 180.0);
        mf->filter = NULL;
        mf->poi = NULL;
        uint32_t x0 = (uint32_t)(mapfile_lon_to_px(lo - d_lon, z->base_zoom) / 256), x1 = (uint32_t)(mapfile_lon_to_px(lo + d_lon, z->base_zoom) / 256);
        uint32_t y0 = (uint32_t)(mapfile_lat_to_py(la + d_lat, z->base_zoom) / 256), y1 = (uint32_t)(mapfile_lat_to_py(la - d_lat, z->base_zoom) / 256);
        for (uint32_t ty = y0; ty <= y1; ty++) {
            for (uint32_t tx = x0; tx <= x1; tx++) {
                if (tx < z->tx0 || tx >= z->tx0 + z->tw || ty < z->ty0 || ty >= z->ty0 + z->th) continue;
                if (mapfile_read_base_tile(mf, z, tx, ty, 15, NULL, around_cb, c) != ESP_OK) c->failed = true;
            }
        }
        return true;
    }
    return false;
}

bool mapview_arms(double lat, double lon, ov_arms_t *arms)
{
    if (!s_mtx) return false;
    static ov_ways_t *ways;   /* under s_mtx; one PSRAM block taken on first use (10 KB) */
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    if (!ways) {
        ways = malloc(sizeof *ways);
        static bool warned;
        if (!ways && !warned) { warned = true; ESP_LOGW(TAG, "no PSRAM for the road pieces: some junctions not detected"); }
    }
    if (ways) ways->n = ways->n_pts = 0;
    around_ctx_t c = { .arms = arms, .ways = ways };
    bool found = read_around(lat, lon, 0.0004, 0.0004, &c);   /* about 40 m */
    if (found && ways) ov_arms_join(arms, ways);
    xSemaphoreGive(s_mtx);
    return found;
}

bool mapview_roads(double lat, double lon, ov_roads_t *roads)
{
    roads->n = roads->n_pts = 0;
    if (!s_mtx) return false;
    const double d = OV_RING_REACH_M / 111320.0;
    around_ctx_t c = { .roads = roads };
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    bool found = read_around(lat, lon, d, d / cos(lat * M_PI / 180.0), &c) && !c.failed;
    xSemaphoreGive(s_mtx);
    return found;
}

void mapview_set_position(double lat, double lon, bool valid)
{
    if (!valid || !s_mtx) return;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    if (!s_have_anchor) {
        s_anchor_lat = lat;
        s_anchor_lon = lon;
        s_have_anchor = true;
    } else {
        double north = (lat - s_anchor_lat) * 111320.0;
        double east = (lon - s_anchor_lon) * 111320.0 * cos(lat * M_PI / 180.0);
        if (hypot(north, east) >= HEADING_STEP_M) {
            s_heading = (float)(atan2(east, north) * 180.0 / M_PI);
            s_anchor_lat = lat;
            s_anchor_lon = lon;
        }
    }
    /* after a drag: back to the position once the GPS moves and the idle time passed */
    if (s_panned && !s_override && s_have_pos
        && esp_timer_get_time() - s_pan_us >= (int64_t)RECENTER_IDLE_MS * 1000
        && hypot((lat - s_gps_lat) * 111320.0, (lon - s_gps_lon) * 111320.0 * cos(lat * M_PI / 180.0)) >= RECENTER_MOVE_M) {
        s_panned = false;
    }
    if (!s_override && !s_panned) {
        s_lat = lat;
        s_lon = lon;
        s_have_pos = true;
    }
    s_gps_lat = lat;
    s_gps_lon = lon;
    xSemaphoreGive(s_mtx);
}

/* false if s_mtx did not come within wait (*off untouched) */
static bool off_map_calc(TickType_t wait, bool *off)
{
    if (!s_mtx) { *off = false; return true; }
    if (xSemaphoreTake(s_mtx, wait) != pdTRUE) return false;
    bool o = s_have_pos && s_nmaps > 0;
    for (int i = 0; o && i < s_nmaps; i++)
        if (mapfile_contains(&s_maps[i].mf, (int32_t)(s_gps_lat * 1e6), (int32_t)(s_gps_lon * 1e6))) o = false;
    xSemaphoreGive(s_mtx);
    *off = o;
    return true;
}

bool mapview_off_map(void)
{
    bool off = false;
    off_map_calc(portMAX_DELAY, &off);
    return off;
}

void mapview_set_override(double lat, double lon, bool on)
{
    if (!s_mtx) return;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    s_override = on;
    if (on) {
        s_lat = lat;
        s_lon = lon;
        s_have_pos = true;
    } else if (s_have_pos) {
        s_lat = s_gps_lat;
        s_lon = s_gps_lon;
    }
    s_shown = false;   /* force a render */
    xSemaphoreGive(s_mtx);
    if (s_visible && s_task) xTaskNotifyGive(s_task);
}

/* The track box x0..x1, y0..y1 (zoom 20 pixels) as a w x h picture of the map in out (RGB565, PSRAM or any buffer
 * that stays until done is called). done runs in the render task with the interface lock held. False: not possible. */
bool mapview_snapshot(int32_t x0, int32_t x1, int32_t y0, int32_t y1, int w, int h, uint16_t *out,
                      mapview_snap_cb_t done, void *ctx)
{
    if (!s_mtx || !s_job_mtx || !s_task || !s_back || !s_prio || !s_nmaps || !out || !done) return false;
    if (w < 1 || h < 1 || w > s_max_w || h > s_max_h) return false;
    xSemaphoreTake(s_job_mtx, portMAX_DELAY);
    s_job = (snap_job_t){ x0, x1, y0, y1, w, h, out, done, ctx };
    s_job_pending = true;
    xSemaphoreGive(s_job_mtx);
    xTaskNotifyGive(s_task);
    return true;
}

const char *mapview_status(void) { return s_status; }

/* ---- maps ------------------------------------------------------------------ */

static bool s_ours;                       /* the open maps come from OV_MAP_DIR */
static int32_t s_pick_lat, s_pick_lon;    /* where the open set was last checked */

static bool open_one(map_t *m, const char *path)
{
    memset(m, 0, sizeof *m);
    if (mapfile_open(&m->mf, path) != ESP_OK) return false;
    snprintf(m->path, sizeof m->path, "%s", path);
    const char *file = strrchr(path, '/') + 1;
    strncpy(m->name, file, sizeof m->name - 1);
    struct stat st;
    m->size_kb = stat(path, &st) == 0 ? (uint32_t)(st.st_size / 1024) : 0;
    m->gcj02 = strcasestr(file, "china") != NULL;
    ESP_LOGI(TAG, "map %s%s", m->name, m->gcj02 ? " (GCJ-02)" : "");
    return true;
}

/* Opens every .map in dir and in its folders, up to MAX_MAPS. Caller holds s_mtx. */
static void open_maps(const char *dir)
{
    char (*paths)[OV_MAPFILE_PATH] = malloc(OV_MAPFILE_MAX * OV_MAPFILE_PATH);
    if (!paths) return;
    int found = ov_mapfiles_list(dir, ".map", paths, OV_MAPFILE_MAX);
    if (!found) ESP_LOGW(TAG, "no maps in %s", dir);
    for (int i = 0; i < found && s_nmaps < MAX_MAPS; i++)
        if (open_one(&s_maps[s_nmaps], paths[i])) s_nmaps++;
    free(paths);
}

/* With more than MAX_MAPS files on the card, a map that holds the centre of the view takes the place of one that
 * holds neither that nor the rider (turns and "off map" need the rider's map while the view is dragged away). Checked every 0.02 degrees (about 2 km). Caller holds s_mtx. */
static void pick_maps(double lat, double lon)
{
    int32_t la = (int32_t)(lat * 1e6), lo = (int32_t)(lon * 1e6);
    int32_t gla = (int32_t)(s_gps_lat * 1e6), glo = (int32_t)(s_gps_lon * 1e6);
    if (!s_ours || s_nmaps < MAX_MAPS || (abs(la - s_pick_lat) < 20000 && abs(lo - s_pick_lon) < 20000)) return;
    char (*paths)[OV_MAPFILE_PATH] = malloc(OV_MAPFILE_MAX * OV_MAPFILE_PATH);
    if (!paths) return;
    s_pick_lat = la;
    s_pick_lon = lo;
    int found = ov_mapfiles_list(OV_MAP_DIR, ".map", paths, OV_MAPFILE_MAX);
    for (int i = 0; found > MAX_MAPS && i < found; i++) {
        const char *file = strrchr(paths[i], '/') + 1;
        int k = 0;
        while (k < s_nmaps && strncmp(s_maps[k].name, file, sizeof s_maps[k].name - 1)) k++;
        if (k < s_nmaps || !ov_mapfile_covers(paths[i], la, lo)) continue;
        for (k = s_nmaps - 1; k >= 0 && (mapfile_contains(&s_maps[k].mf, la, lo) || mapfile_contains(&s_maps[k].mf, gla, glo)); k--) {}
        if (k < 0) break;                 /* every open map is needed */
        char old[OV_MAPFILE_PATH];
        strcpy(old, s_maps[k].path);
        mapfile_close(&s_maps[k].mf);     /* first: the card allows few open files */
        free(s_maps[k].tag_style);
        if (!open_one(&s_maps[k], paths[i]) && !open_one(&s_maps[k], old)) s_maps[k] = s_maps[--s_nmaps];
    }
    free(paths);
}

esp_err_t mapview_init(void)
{
    if (!s_mtx) s_mtx = xSemaphoreCreateMutex();
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    open_maps(OV_MAP_DIR);
    s_ours = s_nmaps > 0;
    s_pick_lat = s_pick_lon = 0;
    /* never both: the two sets would be drawn on top of each other */
    if (!s_nmaps) open_maps(MAP_DIR);
    xSemaphoreGive(s_mtx);
    if (s_nomap && s_nmaps) {
        ui_lock();
        lv_label_set_text(s_nomap, tr("Waiting for a GPS fix"));
        ui_unlock();
    }
    return s_nmaps ? ESP_OK : ESP_ERR_NOT_FOUND;
}

void mapview_close(void)
{
    s_visible = false;
    if (!s_mtx) return;
    xSemaphoreTake(s_mtx, portMAX_DELAY);   /* waits for a running render */
    for (int i = 0; i < s_nmaps; i++) {
        mapfile_close(&s_maps[i].mf);
        free(s_maps[i].tag_style);
        s_maps[i].tag_style = NULL;
    }
    s_nmaps = 0;
    xSemaphoreGive(s_mtx);
}

bool mapview_available(void) { return s_nmaps > 0 || route_loaded(); }
int mapview_map_count(void) { return s_nmaps; }

bool mapview_map_info(int i, char *name, size_t n, uint32_t *size_kb, bool *here)
{
    if (!s_mtx) return false;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    bool ok = i >= 0 && i < s_nmaps;
    if (ok) {
        snprintf(name, n, "%s", s_maps[i].name);
        *size_kb = s_maps[i].size_kb;
        *here = s_have_pos && mapfile_contains(&s_maps[i].mf, (int32_t)(s_gps_lat * 1e6), (int32_t)(s_gps_lon * 1e6));
    }
    xSemaphoreGive(s_mtx);
    return ok;
}
