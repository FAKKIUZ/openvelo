/* openvelo: climbs, next point and profiles of the followed route (ui_engine). SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include "units.h"
#include "board.h"
#include "esp_log.h"
#include "config.h"
#include "fields.h"
#include "ov_cell.h"
#include "ov_climb.h"
#include "ov_climbauto.h"
#include "ovclimb.h"
#include "ov_ride.h"
#include "ov_ui_priv.h"
#include "route.h"
#include "ov_vroute.h"
#include "ui_fonts.h"
#include "theme.h"
#include "ov_tr.h"

_Static_assert(LCD_H_RES == 240 && LCD_V_RES == 320, "ui_engine screens are laid out for 240x320");
_Static_assert(OV_CLIMBPROF_HEAD == CELL_NAME_H, "the climb profile header is as high as the caption line of the other cells");

/* wanted by ov_screen.c: the theme is the application's (no "A" marker of its own), no map on this page */
ov_theme_mode_t ov_ui_theme_mode_now(void) { return config_get()->theme_auto ? OV_THEME_AUTO : OV_THEME_DAY; }
void ov_ui_zoom(int delta) { (void)delta; }
const lv_font_t *ov_ui_font(const lv_font_t *font) { return ui_font(font); }
const char *ov_ui_tr(const char *italian) { return ov_tr(italian); }
bool ov_ui_imperial(void) { return config_get()->imperial; }
int ov_ui_hour(int hour) { return units_hour(hour); }

static const char *TAG = "ov_ride";

/* ---- climbs of the followed route ------------------------------------- */

#define OFF_ROUTE_M OV_CLIMB_OFF_M
static uint32_t s_climb_gen;               /* bumps when the route changes: the profiles are drawn again */

/* takes the loaded route (already reversed if asked) and finds its climbs */
static void climb_sync(void)
{
    static uint32_t seen, seen_min;
    uint32_t gen = route_generation();
    const app_cfg_t *cfg = config_get();
    uint32_t min = (uint32_t)cfg->climb_len_100m << 16 | cfg->climb_grad10 << 8 | cfg->climb_off
                   | (uint32_t)cfg->imperial << 1 | (uint32_t)cfg->climb_gain_10m << 24;   /* thresholds, switch or units changed: search and build again */
    if (gen == seen && min == seen_min) return;
    seen = gen;
    seen_min = min;
    ovclimb_set_min((uint32_t)cfg->climb_len_100m * 10000u, (uint32_t)cfg->climb_grad10 * 10u);
    const int32_t *x, *y, *ele;
    const float *cum;
    route_lock();
    size_t n = route_points(&x, &y);
    route_profile(&cum, &ele);
    ov_climb_load(x, y, cum, ele, n);
    route_unlock();
    ov_climb_keep_gain((uint32_t)cfg->climb_gain_10m * 1000u);   /* "Dislivello minimo" in Settings, 10 m steps */
    if (cfg->climb_off) ov_climb_drop_climbs();   /* switched off in Settings: no climbs, no climb page; waypoints stay */
    const ov_track_t *t = ov_climb_track();
    int points = 0;
    if (t && !route_is_fit(route_name()) && !ov_vroute_is(route_name())) {   /* waypoints are a GPX thing */
        char path[ROUTE_PATH_MAX];
        route_path(route_name(), path, sizeof path);
        points = ov_climb_waypoints(path);
        if (points < 0) ESP_LOGW(TAG, "%s: waypoints not read", path);
    }
    if (t) ESP_LOGI(TAG, "route: %lu climbs, %d waypoints", (unsigned long)t->climb_count, points < 0 ? 0 : points);
    s_climb_gen++;
}

static void styles_ready(void)
{
    static bool styled;
    if (!styled) ov_style_init();
    styled = true;
}

/* On a stretch done long ago without going home along it (crossed): what is ahead there is not ahead of the rider. */
static bool on_done_stretch(void) { return route_behind() && !route_backwards(); }

bool ov_ride_climb_info(ov_climb_info_t *out)
{
    climb_sync();
    if (route_backwards()) return false;
    float left = 0, off = 0;
    if (!ov_climb_track() || !route_remaining(&left, &off) || off > OFF_ROUTE_M || on_done_stretch()) return false;
    return ov_climb_info(route_length_m() - left, out);
}

bool ov_ride_has_climbs(void)
{
    climb_sync();
    const ov_track_t *t = ov_climb_track();
    return t && t->climb_count > 0;
}

int ov_ride_climb_near(float within_m)
{
    climb_sync();
    float left = 0, off = 0;
    if (route_backwards()) return OV_CLIMBAUTO_NONE;   /* the climbs ahead on the route are behind the rider */
    if (!ov_climb_track() || !route_remaining(&left, &off)) return OV_CLIMBAUTO_NONE;
    if (off > OFF_ROUTE_M || on_done_stretch()) return OV_CLIMBAUTO_OFF;
    return ov_climb_near(route_length_m() - left, within_m);
}

bool ov_ride_next_point(const char **name, float *metres)
{
    climb_sync();
    const ov_track_t *t = ov_climb_track();
    float left = 0, off = 0;
    uint32_t at_cm = 0;
    if (!t || !t->next_point || !route_remaining(&left, &off) || off > OFF_ROUTE_M || on_done_stretch()) return false;
    float along = route_length_m() - left;
    if (!t->next_point(t->ctx, (uint32_t)(along > 0 ? along * 100 : 0), name, &at_cm)) return false;
    *metres = at_cm / 100.0f - along;
    return true;
}

/* the climb profile cell of a data page (FIELD_CLIMB_PROFILE) */
lv_obj_t *ov_ride_climbprof_create(lv_obj_t *parent, int x, int y, int w, int h)
{
    styles_ready();
    ov_style_set_night(theme_current() == THEME_DARK);
    return ov_climbprof_create(parent, x, y, w, h);
}

/* The route for a profile cell and the metres ridden along it; NULL when there is nothing to draw, `*why` says it (Italian) */
static const ov_track_t *profile_track(float *along_m, const char **why)
{
    climb_sync();
    float left = 0, off = 0;
    bool known = route_remaining(&left, &off);
    *along_m = route_length_m() - left;
    return ov_climb_track_near(known, on_done_stretch() ? INFINITY : off, why);
}

/* ---- an invented route for the editor: 38.4 km, two climbs, the rider in the first; the texts of field_example() go with it ---- */
static const struct { uint32_t m; int16_t ele_m; } k_example[] = {
    { 0, 210 }, { 3000, 225 }, { 6000, 218 }, { 7000, 268 }, { 8000, 343 }, { 9000, 388 }, { 10200, 474 }, { 13000, 300 }, { 16000, 240 },
    { 20000, 262 }, { 24000, 270 }, { 25000, 305 }, { 26000, 360 }, { 27000, 405 }, { 30000, 260 }, { 38400, 214 },
};
#define EXAMPLE_N (sizeof k_example / sizeof k_example[0])
#define EXAMPLE_AT_CM 780000u
#define EXAMPLE_GEN UINT32_MAX   /* never the number of a real route */

static bool example_at(void *ctx, uint32_t cm, ov_point_t *out)
{
    (void)ctx;
    size_t i = 1;
    while (i < EXAMPLE_N - 1 && k_example[i].m * 100 < cm) i++;
    uint32_t from = k_example[i - 1].m * 100, to = k_example[i].m * 100;
    float t = LV_MIN(1.0f, (float)(cm - from) / (float)(to - from));
    *out = (ov_point_t){ .distance_cm = cm, .elevation_cm = (int32_t)(100 * (k_example[i - 1].ele_m + t * (k_example[i].ele_m - k_example[i - 1].ele_m))) };
    return true;
}

static bool example_climb(void *ctx, uint32_t i, ovr_climb_t *out)
{
    (void)ctx;
    static const ovr_climb_t k[] = {
        { .start_distance_cm = 600000, .end_distance_cm = 1020000, .average_gradient = 610, .category = 2 },
        { .start_distance_cm = 2400000, .end_distance_cm = 2700000, .average_gradient = 450, .category = 1 },
    };
    if (i >= sizeof k / sizeof k[0]) return false;
    *out = k[i];
    return true;
}

static const ov_track_t k_example_track = { .total_cm = 3840000, .climb_count = 2, .at = example_at, .climb = example_climb, .max_elevation_cm = 47400 };

void ov_ride_climbprof_update(lv_obj_t *obj, bool edit)
{
    ov_style_set_night(theme_current() == THEME_DARK);
    float along;
    const char *why;
    const ov_track_t *t = profile_track(&along, &why);
    if (t && route_backwards()) {
        t = NULL;
        why = "Senso contrario";
    }
    if (edit && (!t || !t->climb_count)) {
        ov_climbprof_update(obj, &k_example_track, EXAMPLE_GEN, EXAMPLE_AT_CM, "");
        return;
    }
    ov_climbprof_update(obj, t, s_climb_gen, ov_climb_at(along, t != NULL), why);
}

/* the route profile cell of a data page (FIELD_ROUTE_PROFILE) */
lv_obj_t *ov_ride_routeprof_create(lv_obj_t *parent, int x, int y, int w, int h)
{
    styles_ready();
    ov_style_set_night(theme_current() == THEME_DARK);
    return ov_routeprof_create(parent, x, y, w, h, field_name(FIELD_ROUTE_PROFILE));
}

void ov_ride_routeprof_update(lv_obj_t *obj, bool edit)
{
    ov_style_set_night(theme_current() == THEME_DARK);
    float along;
    const char *why;
    const ov_track_t *t = profile_track(&along, &why);
    if (edit && (!t || t->max_elevation_cm == OV_ELE_UNKNOWN)) {
        ov_routeprof_update(obj, &k_example_track, EXAMPLE_GEN, EXAMPLE_AT_CM, "");
        return;
    }
    ov_routeprof_update(obj, t, s_climb_gen, along > 0 ? (uint32_t)(along * 100.0f) : 0, why);
}
