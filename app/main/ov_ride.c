/* openvelo: our ride pages (ui_engine) fed by the application's values. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "units.h"
#include "cJSON.h"
#include "esp_timer.h"
#include "board.h"
#include "esp_log.h"
#include "config.h"
#include "datasource.h"
#include "fields.h"
#include "gps.h"
#include "ov_cell.h"
#include "ov_climb.h"
#include "ov_climbauto.h"
#include "ovclimb.h"
#include "ov_profile.h"
#include "ov_ride.h"
#include "ov_slot.h"
#include "ov_store.h"
#include "ov_ui_priv.h"
#include "ride.h"
#include "shifting.h"
#include "route.h"
#include "ov_vroute.h"
#include "ui.h"
#include "ui_fonts.h"
#include "stats.h"
#include "theme.h"
#include "trip.h"
#include "utc.h"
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

static void put(ds_id_t id, bool valid, double v)
{
    if (valid) ds_publish_number(id, v);
    else ds_invalidate(id);
}

/* current value of a statistic times `k`, when it is live */
static void put_cur(ds_id_t id, stat_id_t stat, double k, double offset)
{
    stat_values_t s;
    stats_get(stat, &s);
    put(id, s.valid && s.live, s.cur * k + offset);
}

static void publish(void)
{
    gps_fix_t fix;
    gps_get(&fix);
    bool has_fix = fix.valid && (uint32_t)(esp_timer_get_time() / 1000) - fix.last_rx_ms < 3000;
    ds_publish_enum(DS_GNSS_FIX, has_fix ? 2 : 0);
    put(DS_POSITION_LATITUDE, has_fix, fix.lat * 3.14159265358979323846 / 180);
    put(DS_POSITION_LONGITUDE, has_fix, fix.lon * 3.14159265358979323846 / 180);

    /* wheel sensor when live, else GPS: the same choice as the auto pause */
    stat_values_t wheel, ground;
    stats_get(STAT_ANT_SPEED, &wheel);
    stats_get(STAT_SPEED, &ground);
    const stat_values_t *speed = wheel.valid && wheel.live ? &wheel : &ground;
    put(DS_SPEED_CURRENT, speed->valid && speed->live, speed->cur / 3.6);
    put(DS_SPEED_AVERAGE, speed->valid, speed->avg / 3.6);
    put(DS_SPEED_MAX, speed->valid, speed->max / 3.6);

    ds_publish_number(DS_DISTANCE_TOTAL, trip_distance_m());
    ds_publish_number(DS_TIME_MOVING, stats_session_ms() / 1000);
    put_cur(DS_ALTITUDE_CURRENT, STAT_ALTITUDE, 1, 0);
    put_cur(DS_HEART_RATE_CURRENT, STAT_HR, 1.0 / 60, 0);
    put_cur(DS_TEMPERATURE, STAT_TEMP, 1, 273.15);

    put_cur(DS_CADENCE_CURRENT, STAT_CADENCE, 1.0 / 60, 0);
    put_cur(DS_POWER_CURRENT, STAT_POWER, 1, 0);
    float left, off;
    bool on_route = route_remaining(&left, &off);
    put(DS_NAV_DEST_DISTANCE, on_route, on_route ? left : 0);

    shifting_t sh;
    shifting_get(&sh);
    bool live = sh.valid && shifting_live();
    put(DS_GEAR_REAR, live && sh.rear_valid, sh.rear);
    put(DS_GEAR_FRONT, live && sh.front_valid, sh.front);
    put(DS_SHIFT_BATTERY, live && sh.batt_valid && sh.batt_pct, sh.batt_pct / 100.0);

    char pct[8];
    field_value(FIELD_BATTERY_PCT, pct, sizeof pct);
    put(DS_BATTERY_LEVEL, pct[0] != '-', atoi(pct) / 100.0);
}

static const char *TAG = "ov_ride";

/* ---- climbs of the followed route ------------------------------------- */

#define OFF_ROUTE_M OV_CLIMB_OFF_M
static uint32_t s_climb_gen;               /* bumps when the route changes: pages are rebuilt */
static uint32_t s_built_gen[OV_MAX_PAGES];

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

/* ---- pages ------------------------------------------------------------ */

#define MAX_JSON 8192
#define SCREENS_DIR OV_CONFIG_DIR "/screens"

static char *s_json[OV_MAX_PAGES];        /* the text each page was built from, for editing */
static lv_obj_t *s_obj[OV_MAX_PAGES];
static lv_event_cb_t s_menu_cb;
static int s_count;

static bool set_page(int index, const char *json, size_t len)
{
    if (!ov_ui_set_screen(index, json, len)) return false;
    char *copy = strndup(json, len);
    if (!copy) return false;
    free(s_json[index]);
    s_json[index] = copy;
    return true;
}

/* directory of the active profile's pages; `shared` = the common one, used
 * until a profile has pages of its own */
static void screens_dir(char *out, size_t size, bool shared)
{
    if (shared) snprintf(out, size, "%s", SCREENS_DIR);
    else snprintf(out, size, OV_CONFIG_DIR "/profiles/%s/screens", ov_profile(ov_profile_current())->id);
}

/* page<n>.json, or its previous version if a replacement was interrupted */
static bool load_page(const char *dir, int index, char *buf)
{
    static const char *const suffix[] = { "", ".old" };
    for (int k = 0; k < 2; k++) {
        char path[160];
        snprintf(path, sizeof path, "%s/page%d.json%s", dir, index + 1, suffix[k]);
        size_t n = ov_file_read(path, buf, MAX_JSON);
        if (!n) continue;
        if (set_page(index, buf, n)) return true;
        ESP_LOGW(TAG, "%s refused", path);
    }
    return false;
}

static void styles_ready(void)
{
    static bool styled;
    if (!styled) ov_style_init();
    styled = true;
}

int ov_ride_count(void)
{
    static bool loaded;
    static char loaded_profile[12];
    const char *profile = ov_profile(ov_profile_current())->id;
    if (loaded && !strcmp(profile, loaded_profile)) return s_count;
    styles_ready();
    loaded = true;
    snprintf(loaded_profile, sizeof loaded_profile, "%s", profile);
    s_count = 0;
    char *buf = malloc(MAX_JSON);
    for (int shared = 0; buf && ov_store_ready() && !s_count && shared < 2; shared++) {
        char dir[128];
        screens_dir(dir, sizeof dir, shared);
        while (s_count < OV_MAX_PAGES && load_page(dir, s_count, buf)) s_count++;
    }
    free(buf);
    return s_count;
}

static void build(int index)
{
    lv_obj_clean(s_obj[index]);
    ov_screen_build(index, s_obj[index], s_menu_cb, ov_climb_track());
    s_built_gen[index] = s_climb_gen;
}

void ov_ride_build(int index, lv_obj_t *obj, lv_event_cb_t menu_cb)
{
    if (index >= ov_ride_count()) return;
    s_obj[index] = obj;
    s_menu_cb = menu_cb;
    ov_style_set_night(theme_current() == THEME_DARK);
    ov_screen_set_gps_band(false);   /* ui.c has its own "GPS perso" strip */
    lv_obj_remove_style_all(obj);
    lv_obj_set_size(obj, LCD_H_RES, LCD_V_RES);
    lv_obj_add_style(obj, &ov_st.screen, 0);
    build(index);
}

bool ov_ride_climb_info(ov_climb_info_t *out)
{
    climb_sync();
    if (route_backwards()) return false;
    float left = 0, off = 0;
    if (!ov_climb_track() || !route_remaining(&left, &off) || off > OFF_ROUTE_M) return false;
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
    if (off > OFF_ROUTE_M) return OV_CLIMBAUTO_OFF;
    return ov_climb_near(route_length_m() - left, within_m);
}

bool ov_ride_next_point(const char **name, float *metres)
{
    climb_sync();
    const ov_track_t *t = ov_climb_track();
    float left = 0, off = 0;
    uint32_t at_cm = 0;
    if (!t || !t->next_point || !route_remaining(&left, &off) || off > OFF_ROUTE_M) return false;
    float along = route_length_m() - left;
    if (!t->next_point(t->ctx, (uint32_t)(along > 0 ? along * 100 : 0), name, &at_cm)) return false;
    *metres = at_cm / 100.0f - along;
    return true;
}

void ov_ride_refresh(int index)
{
    ov_style_set_night(theme_current() == THEME_DARK);
    publish();
    climb_sync();
    if (s_built_gen[index] != s_climb_gen) build(index);
    float left = 0, off = 0;
    bool on = ov_climb_track() && route_remaining(&left, &off) && off <= OFF_ROUTE_M;
    uint32_t progress = ov_climb_at(route_length_m() - left, on);
    uint32_t utc = 0;
    bool known = utc_now(&utc);
    int64_t local = (int64_t)utc + config_tz_s(utc);
    ov_screen_update(index, on ? ov_climb_track() : NULL, progress, ride_mode() == RIDE_PAUSED, known, (int)((local % 86400 + 86400) % 86400 / 60));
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
    return ov_climb_track_near(known, off, why);
}

void ov_ride_climbprof_update(lv_obj_t *obj)
{
    ov_style_set_night(theme_current() == THEME_DARK);
    float along;
    const char *why;
    const ov_track_t *t = profile_track(&along, &why);
    if (t && route_backwards()) {
        t = NULL;
        why = "Senso contrario";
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

void ov_ride_routeprof_update(lv_obj_t *obj)
{
    ov_style_set_night(theme_current() == THEME_DARK);
    float along;
    const char *why;
    const ov_track_t *t = profile_track(&along, &why);
    ov_routeprof_update(obj, t, s_climb_gen, along > 0 ? (uint32_t)(along * 100.0f) : 0, why);
}
