/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/fields.c
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (data fields, groups of the chooser); see UPSTREAM.md. */
/*
 * Data field catalogue: names, units and current text of everything a page
 * cell can display. See fields.h.
 */
#include <stdio.h>
#include <string.h>
#include "ov_eta.h"
#include "ov_goal.h"
#include "ov_hist.h"
#include "ov_ride.h"
#include "units.h"
#include "esp_timer.h"

#include "fields.h"
#include "gps.h"
#include "config.h"
#include "trip.h"
#include "utc.h"
#include "sun.h"
#include "route.h"
#include "health.h"
#include "tracklog.h"
#include "shifting.h"
#include "l10n.h"

static char s_name[FIELD_COUNT][64];
static uint8_t s_batt_pct;
static bool s_batt_valid;

static const char *k_agg_prefix[AGG_COUNT] = { "", "Min ", "Max ", "Avg " };

static const struct { field_id_t id; const char *name, *unit; } k_other[] = {
    { FIELD_NONE,         "(empty)",      "" },
    { FIELD_TIME_OF_DAY,  "Time of Day",  "" },
    { FIELD_SESSION_TIME, "Session Time", "" },
    { FIELD_TOTAL_TIME,   "Total Time",   "" },
    { FIELD_BATTERY_PCT,  "Battery",      "%" },
    { FIELD_SATS,         "Satellites",   "" },
    { FIELD_HEADING,      "Heading",      "" },
    { FIELD_SUNRISE,      "Sunrise",      "" },
    { FIELD_SUNSET,       "Sunset",       "" },
    { FIELD_SUNSET_IN,    "Sunset in",    "" },
    { FIELD_MAP,          "Map",          "" },
    { FIELD_GOAL,         "To goal",      "" },
    { FIELD_DISTANCE,     "Distance",     "km" },
    { FIELD_LAPS,         "Laps",         "" },
    { FIELD_LAP_DIST,     "Lap Dist",     "km" },
    { FIELD_LAP_TIME,     "Lap Time",     "" },
    { FIELD_LAP_SPEED,    "Lap Speed",    "km/h" },
    { FIELD_PRELAP_TIME,  "PreLap Time",  "" },
    { FIELD_PRELAP_DIST,  "PreLap Dist",  "km" },
    { FIELD_ROUTE_LEFT,   "Route Left",   "km" },
    { FIELD_TIME_LEFT,    "Time Left",    "" },
    { FIELD_ARRIVAL,      "Arrival",      "" },
    { FIELD_CALORIES,     "Calories",     "kcal" },
    { FIELD_KCAL_H,       "Cal Rate",     "kcal/h" },
    { FIELD_HR_ZONE,      "HR Zone",      "" },
    { FIELD_HR_PCT_MAX,   "%Max HR",      "%" },
    { FIELD_HR_PCT_LTHR,  "%LTHR",        "%" },
    { FIELD_ZONE_TIME,    "Zone Time",    "" },
    { FIELD_PWR_ZONE,     "Power Zone",   "" },
    { FIELD_PWR_PCT_FTP,  "%FTP",         "%" },
    { FIELD_PWR_KG,       "Power/kg",     "W/kg" },
    { FIELD_GEAR,         "Gear",         "" },
    { FIELD_GEAR_FRONT,   "Front Gear",   "" },
    { FIELD_GEAR_COMBO,   "Gear Combo",   "" },
    { FIELD_SHIFT_BATT,   "Shift Batt",   "" },
    { FIELD_NEXT_POINT,   "Next point",   "km" },
    { FIELD_ASCENT,       "Ascent",       "m" },
    { FIELD_CLIMB_IN,     "Climb in",     "km" },
    { FIELD_CLIMB_LEFT,   "Climb left",   "km" },
    { FIELD_CLIMB_UP,     "Climb up",     "m" },
    { FIELD_CLIMB_GRADE,  "Grade 100 m",  "%" },
    { FIELD_CLIMB_AVG,    "Climb avg",    "%" },
    { FIELD_CLIMB_NUM,    "Climb no.",    "" },
    { FIELD_CLIMB_CAT,    "Climb cat.",   "" },
    { FIELD_CLIMB_PROFILE, "Climb profile", "" },
    { FIELD_ROUTE_PROFILE, "Route profile", "" },
    { FIELD_HR_ZONE_BAR,  "HR zone bar",  "bpm" },
    { FIELD_PWR_ZONE_BAR, "Power zone bar", "W" },
    { FIELD_NEXT_TURN,    "Next turn",    "" },
    { FIELD_PWR_3S,       "Power 3 s",    "W" },
    { FIELD_PWR_10S,      "Power 10 s",   "W" },
    { FIELD_PWR_30S,      "Power 30 s",   "W" },
    { FIELD_HR_GRAPH,     "HR graph",     "bpm" },
    { FIELD_PWR_GRAPH,    "Power graph",  "W" },
    { FIELD_SPEED_GRAPH,  "Speed graph",  "km/h" },
};
#define N_OTHER (sizeof k_other / sizeof k_other[0])

/* chooser groups: by what the rider asks. Of a statistic: current, average, maximum, minimum */
#define ALL4(st) FIELD_STAT(st, AGG_CUR), FIELD_STAT(st, AGG_AVG), FIELD_STAT(st, AGG_MAX), FIELD_STAT(st, AGG_MIN)
static const field_id_t k_g_ride[]   = { ALL4(STAT_SPEED), FIELD_SPEED_GRAPH, FIELD_SESSION_TIME, FIELD_TOTAL_TIME, FIELD_DISTANCE, FIELD_GOAL, FIELD_CALORIES, FIELD_KCAL_H };
static const field_id_t k_g_train[]  = { ALL4(STAT_HR), FIELD_HR_GRAPH, FIELD_HR_ZONE, FIELD_HR_ZONE_BAR, FIELD_ZONE_TIME, FIELD_HR_PCT_MAX, FIELD_HR_PCT_LTHR,
                                         ALL4(STAT_POWER), FIELD_PWR_3S, FIELD_PWR_10S, FIELD_PWR_30S, FIELD_PWR_GRAPH, FIELD_PWR_ZONE, FIELD_PWR_ZONE_BAR, FIELD_PWR_PCT_FTP, FIELD_PWR_KG, ALL4(STAT_CADENCE) };
static const field_id_t k_g_laps[]   = { FIELD_LAPS, FIELD_LAP_TIME, FIELD_LAP_DIST, FIELD_LAP_SPEED, FIELD_PRELAP_TIME, FIELD_PRELAP_DIST };
static const field_id_t k_g_climb[]  = { FIELD_CLIMB_PROFILE, FIELD_CLIMB_IN, FIELD_CLIMB_LEFT, FIELD_CLIMB_UP, FIELD_CLIMB_GRADE, FIELD_CLIMB_AVG,
                                         FIELD_CLIMB_NUM, FIELD_CLIMB_CAT, FIELD_ASCENT, ALL4(STAT_ALTITUDE) };
static const field_id_t k_g_route[]  = { FIELD_MAP, FIELD_ROUTE_PROFILE, FIELD_NEXT_TURN, FIELD_ROUTE_LEFT, FIELD_TIME_LEFT, FIELD_ARRIVAL, FIELD_NEXT_POINT, FIELD_HEADING };
static const field_id_t k_g_time[]   = { FIELD_TIME_OF_DAY, FIELD_SUNSET_IN, FIELD_SUNSET, FIELD_SUNRISE, ALL4(STAT_TEMP), ALL4(STAT_PRESSURE) };
static const field_id_t k_g_bike[]   = { FIELD_GEAR, FIELD_GEAR_FRONT, FIELD_GEAR_COMBO, FIELD_SHIFT_BATT, ALL4(STAT_ANT_SPEED) };
static const field_id_t k_g_device[] = { FIELD_BATTERY_PCT, FIELD_SATS, ALL4(STAT_BATTERY), FIELD_NONE };
#define GROUP(name, list) { name, list, sizeof list / sizeof list[0] }
static const struct { const char *name; const field_id_t *items; int n; } k_group[] = {
    GROUP("Ride", k_g_ride), GROUP("Training", k_g_train), GROUP("Laps", k_g_laps), GROUP("Climb", k_g_climb),
    GROUP("Route", k_g_route), GROUP("Time, weather", k_g_time), GROUP("Bike", k_g_bike), GROUP("Device", k_g_device),
};

static int other_idx(field_id_t id)
{
    for (size_t i = 0; i < N_OTHER; i++) {
        if (k_other[i].id == id) return (int)i;
    }
    return -1;
}

/* openvelo: where min/max/average go: 1 = after the name */
static const bool k_agg_after[] = { [LANG_EN] = 0, [LANG_RU] = 0, [LANG_IT] = 1, [LANG_ES] = 1, [LANG_FR] = 1, [LANG_DE] = 0, [LANG_CS] = 0 };
_Static_assert(sizeof k_agg_after / sizeof k_agg_after[0] == LANG_COUNT, "word order of every language");

void fields_init(void)
{
    for (int s = 0; s < STAT_COUNT; s++) {
        for (int a = 0; a < AGG_COUNT; a++) {
            /* openvelo: Italian puts min/max/media after the name */
            bool after = a && k_agg_after[l10n_current()];
            const char *p = tr(k_agg_prefix[a]), *n = tr(stats_info(s)->name);
            l10n_format(s_name[FIELD_STAT(s, a)], sizeof s_name[0], after ? "%s %s" : "%s%s", after ? n : p, after ? p : n);
        }
    }
    for (size_t i = 0; i < N_OTHER; i++) {
        l10n_format(s_name[k_other[i].id], sizeof s_name[0], "%s", tr(k_other[i].name));
    }
}

const char *field_name(field_id_t id)
{
    if (id == FIELD_CLIMB_GRADE && !strcmp(units_label("m"), "ft")) return tr("Grade 330 ft");   /* openvelo: 100 m = 328 ft */
    return id < FIELD_COUNT ? s_name[id] : "?";
}

const char *field_unit(field_id_t id)
{
    if (id >= FIELD_STAT_BASE && id < FIELD_STAT_END) {
        return tr(units_label(stats_info((id - FIELD_STAT_BASE) / AGG_COUNT)->unit));
    }
    int i = other_idx(id);
    return i >= 0 ? tr(units_label(k_other[i].unit)) : "";
}

void fields_set_battery_pct(uint8_t pct)
{
    s_batt_pct = pct;
    s_batt_valid = true;
}

static void fmt_hms(char *buf, size_t n, uint32_t secs)
{
    snprintf(buf, n, "%lu:%02lu:%02lu", (unsigned long)(secs / 3600), (unsigned long)(secs / 60 % 60),
             (unsigned long)(secs % 60));
}

static void fmt_time_of_day(char *buf, size_t n)
{
    uint32_t unix_s;
    if (!utc_now(&unix_s)) {
        snprintf(buf, n, "--:--:--");
        return;
    }
    int32_t local = (int32_t)(unix_s % 86400) + config_tz_s(unix_s);
    local %= 86400;
    if (local < 0) local += 86400;
    units_clock(buf, n, (int)(local / 3600), (int)(local / 60 % 60));
    snprintf(buf + strlen(buf), n - strlen(buf), ":%02ld", (long)(local % 60));
}

/* Sunrise (rise = true) or sunset as local HH:MM; "--:--" while the
 * position or the clock is unknown, "24h" / "none" on polar days. */
void field_fmt_sun(bool rise, char *buf, size_t n)
{
    sun_times_t s;
    if (!sun_today(&s)) {
        snprintf(buf, n, "--:--");
        return;
    }
    if (s.polar_day)   { l10n_format(buf, n, "24h");  return; }
    if (s.polar_night) { l10n_format(buf, n, "none"); return; }
    int32_t local = (int32_t)((rise ? s.rise_unix : s.set_unix) % 86400) + config_tz_s(s.rise_unix);
    local %= 86400;
    if (local < 0) local += 86400;
    units_clock(buf, n, (int)(local / 3600), (int)(local / 60 % 60));
}

/* h:mm until today's sunset; "--" once the sun is down. */
static void fmt_sunset_in(char *buf, size_t n)
{
    sun_times_t s;
    uint32_t now;
    if (!sun_today(&s) || !utc_now(&now)) { snprintf(buf, n, "--:--"); return; }
    if (s.polar_day)   { l10n_format(buf, n, "24h");  return; }
    if (s.polar_night) { l10n_format(buf, n, "none"); return; }
    if (now >= s.set_unix) { snprintf(buf, n, "--"); return; }
    uint32_t left = (s.set_unix - now + 30) / 60;   /* minutes, rounded */
    snprintf(buf, n, "%lu:%02lu", (unsigned long)(left / 60), (unsigned long)(left % 60));
}

static const char *const k_dir[][8] = {
    [LANG_EN] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" },
    [LANG_RU] = { "С", "СВ", "В", "ЮВ", "Ю", "ЮЗ", "З", "СЗ" },
    [LANG_IT] = { "N", "NE", "E", "SE", "S", "SO", "O", "NO" },
    [LANG_ES] = { "N", "NE", "E", "SE", "S", "SO", "O", "NO" },
    [LANG_FR] = { "N", "NE", "E", "SE", "S", "SO", "O", "NO" },
    [LANG_DE] = { "N", "NO", "O", "SO", "S", "SW", "W", "NW" },
    [LANG_CS] = { "S", "SV", "V", "JV", "J", "JZ", "Z", "SZ" },
};
_Static_assert(sizeof k_dir / sizeof k_dir[0] == LANG_COUNT, "compass points of every language");
static const char *const k_cat[] = { "Cat. 4", "Cat. 3", "Cat. 2", "Cat. 1", "HC" };

void field_value(field_id_t id, char *buf, size_t n)
{
    if (id >= FIELD_STAT_BASE && id < FIELD_STAT_END) {
        stat_id_t st = (id - FIELD_STAT_BASE) / AGG_COUNT;
        field_agg_t agg = (id - FIELD_STAT_BASE) % AGG_COUNT;
        stat_values_t v;
        stats_get(st, &v);
        float x = agg == AGG_MIN ? v.min : agg == AGG_MAX ? v.max : agg == AGG_AVG ? v.avg : v.cur;
        bool ok = v.valid && (agg != AGG_CUR || v.live);
        stats_format(st, x, ok, buf, n);
        return;
    }
    switch (id) {
    case FIELD_TIME_OF_DAY:
        fmt_time_of_day(buf, n);
        break;
    case FIELD_GOAL:
        ov_goal_value(buf, n);
        break;
    case FIELD_SESSION_TIME:
        fmt_hms(buf, n, stats_session_ms() / 1000);
        break;
    case FIELD_TOTAL_TIME:
        fmt_hms(buf, n, stats_elapsed_ms() / 1000);
        break;
    case FIELD_BATTERY_PCT:
        if (s_batt_valid) snprintf(buf, n, "%u", s_batt_pct);
        else snprintf(buf, n, "--");
        break;
    case FIELD_SATS: {
        gps_fix_t g;
        gps_get(&g);
        if (g.baud) snprintf(buf, n, "%u/%u", g.sats_used, g.sats_in_view);
        else snprintf(buf, n, "--");
        break;
    }
    case FIELD_HEADING: {
        gps_fix_t g;
        gps_get(&g);
        if (g.valid && g.speed_kmh > 2.0f) l10n_format(buf, n, "%s", k_dir[l10n_current()][((int)(g.course_deg + 22.5f) / 45) & 7]);
        else snprintf(buf, n, "--");
        break;
    }
    case FIELD_SUNRISE:     field_fmt_sun(true, buf, n); break;
    case FIELD_SUNSET:      field_fmt_sun(false, buf, n); break;
    case FIELD_SUNSET_IN:   fmt_sunset_in(buf, n); break;
    case FIELD_DISTANCE:    snprintf(buf, n, "%.2f", units_conv("km", trip_distance_m() / 1000)); break;
    case FIELD_LAP_DIST:    snprintf(buf, n, "%.2f", units_conv("km", trip_lap_distance_m() / 1000)); break;
    case FIELD_LAPS:        snprintf(buf, n, "%lu", (unsigned long)trip_laps()); break;
    case FIELD_LAP_TIME:    fmt_hms(buf, n, trip_lap_time_ms() / 1000); break;
    case FIELD_LAP_SPEED:   snprintf(buf, n, "%.1f", units_conv("km/h", trip_lap_avg_kmh())); break;
    case FIELD_PRELAP_TIME:
        if (trip_laps()) fmt_hms(buf, n, trip_prev_lap_time_ms() / 1000);
        else snprintf(buf, n, "--");
        break;
    case FIELD_PRELAP_DIST:
        if (trip_laps()) snprintf(buf, n, "%.2f", units_conv("km", trip_prev_lap_distance_m() / 1000));
        else snprintf(buf, n, "--");
        break;
    case FIELD_ROUTE_LEFT: {
        float left;
        if (route_left(&left, NULL)) snprintf(buf, n, left < 100000 ? "%.1f" : "%.0f", units_conv("km", left / 1000));
        else snprintf(buf, n, "--");
        break;
    }
    case FIELD_TIME_LEFT: ov_eta_text(false, buf, n); break;
    case FIELD_ARRIVAL:   ov_eta_text(true, buf, n); break;
    case FIELD_NEXT_POINT: {
        const char *name;
        float m;
        if (ov_ride_next_point(&name, &m)) snprintf(buf, n, m < 10000 ? "%.2f" : "%.1f", units_conv("km", m / 1000));
        else snprintf(buf, n, "--");
        break;
    }
    case FIELD_CLIMB_IN: case FIELD_CLIMB_LEFT: case FIELD_CLIMB_UP: case FIELD_CLIMB_GRADE:
    case FIELD_CLIMB_AVG: case FIELD_CLIMB_NUM: case FIELD_CLIMB_CAT: {
        ov_climb_info_t c;
        buf[0] = 0;
        if (!ov_ride_climb_info(&c)) c.count = 0;
        if (id == FIELD_CLIMB_IN && c.count && c.before) snprintf(buf, n, c.to_start_m < 10000 ? "%.2f" : "%.1f", units_conv("km", c.to_start_m / 1000));
        else if (id == FIELD_CLIMB_LEFT && c.count) snprintf(buf, n, c.left_m < 10000 ? "%.2f" : "%.1f", units_conv("km", c.left_m / 1000));
        else if (id == FIELD_CLIMB_UP && c.count && c.have_up) snprintf(buf, n, "%.0f", units_conv("m", c.up_m));
        else if (id == FIELD_CLIMB_GRADE && c.count && c.have_grade) snprintf(buf, n, "%.1f", c.grade_pct);
        else if (id == FIELD_CLIMB_AVG && c.count) snprintf(buf, n, "%.1f", c.avg_pct);
        else if (id == FIELD_CLIMB_NUM && c.count) snprintf(buf, n, "%d/%d", c.index + 1, c.count);
        else if (id == FIELD_CLIMB_CAT && c.count && c.category >= 1 && c.category <= 5) snprintf(buf, n, "%s", k_cat[c.category - 1]);
        if (!buf[0]) snprintf(buf, n, "--");
        break;
    }
    case FIELD_ASCENT: {
        int up = tracklog_ascent_m();
        if (up >= 0) snprintf(buf, n, "%.0f", units_conv("m", up));
        else snprintf(buf, n, "--");
        break;
    }
    case FIELD_CALORIES:    snprintf(buf, n, "%.0f", health_kcal()); break;
    case FIELD_KCAL_H:
        if (health_kcal_per_h() > 0) snprintf(buf, n, "%.0f", health_kcal_per_h());
        else snprintf(buf, n, "--");
        break;
    case FIELD_HR_ZONE:
    case FIELD_HR_ZONE_BAR: {
        int z = health_hr_zone_current();
        if (z >= 0) snprintf(buf, n, "Z%d", z);
        else snprintf(buf, n, "--");
        break;
    }
    case FIELD_HR_PCT_MAX:
    case FIELD_HR_PCT_LTHR: {
        stat_values_t v;
        stats_get(STAT_HR, &v);
        int ref = id == FIELD_HR_PCT_MAX ? health_max_hr() : health_lthr();
        if (v.valid && v.live && ref) snprintf(buf, n, "%d", (int)(v.cur * 100 / ref + 0.5f));
        else snprintf(buf, n, "--");
        break;
    }
    case FIELD_ZONE_TIME:
        if (health_hr_zone_current() >= 0) fmt_hms(buf, n, health_zone_since_ms() / 1000);
        else snprintf(buf, n, "--");
        break;
    case FIELD_PWR_ZONE:
    case FIELD_PWR_ZONE_BAR: {
        int z = health_pwr_zone_current();
        if (z >= 0) snprintf(buf, n, "Z%d", z);
        else snprintf(buf, n, "--");
        break;
    }
    case FIELD_PWR_PCT_FTP: {
        stat_values_t v;
        stats_get(STAT_POWER, &v);
        if (v.valid && v.live && health_pwr_zones_available()) snprintf(buf, n, "%d", (int)(v.cur * 100 / config_get()->ftp_w + 0.5f));
        else snprintf(buf, n, "--");
        break;
    }
    case FIELD_HR_GRAPH:    field_value(FIELD_STAT(STAT_HR, AGG_CUR), buf, n); break;
    case FIELD_PWR_GRAPH:   field_value(FIELD_STAT(STAT_POWER, AGG_CUR), buf, n); break;
    case FIELD_SPEED_GRAPH: field_value(FIELD_STAT(STAT_SPEED, AGG_CUR), buf, n); break;
    case FIELD_PWR_3S:
    case FIELD_PWR_10S:
    case FIELD_PWR_30S: {
        int w;
        if (ov_hist_power(id == FIELD_PWR_3S ? 3 : id == FIELD_PWR_10S ? 10 : 30, &w)) snprintf(buf, n, "%d", w);
        else snprintf(buf, n, "--");
        break;
    }
    case FIELD_PWR_KG: {
        stat_values_t v;
        stats_get(STAT_POWER, &v);
        if (v.valid && v.live && config_get()->weight_kg) snprintf(buf, n, "%.1f", v.cur / config_get()->weight_kg);
        else snprintf(buf, n, "--");
        break;
    }
    case FIELD_GEAR:
    case FIELD_GEAR_FRONT:
    case FIELD_GEAR_COMBO: {
        shifting_t g;
        shifting_get(&g);
        bool live = shifting_live();
        bool front = live && g.front_valid, rear = live && g.rear_valid;
        /* the total is unknown until a Di2 has answered with its gear counts */
        if (id == FIELD_GEAR) {
            if (rear && g.rear_total) snprintf(buf, n, "%u/%u", g.rear, g.rear_total);
            else if (rear) snprintf(buf, n, "%u/--", g.rear);
            else snprintf(buf, n, "--");
        } else if (id == FIELD_GEAR_FRONT) {
            if (front && g.front_total) snprintf(buf, n, "%u/%u", g.front, g.front_total);
            else if (front) snprintf(buf, n, "%u/--", g.front);
            else snprintf(buf, n, "--");
        } else if (front && rear) {
            snprintf(buf, n, "%ux%u", g.front, g.rear);
        } else if (rear) {
            snprintf(buf, n, "%u", g.rear);   /* 1x drivetrain: no front to show */
        } else {
            snprintf(buf, n, "--");
        }
        break;
    }
    case FIELD_SHIFT_BATT: {
        shifting_t g;
        shifting_get(&g);
        if (g.batt_valid && g.batt_pct) snprintf(buf, n, "%u%%", g.batt_pct);     /* Di2 */
        else if (g.batt_valid && g.batt_v > 0) snprintf(buf, n, "%.1fV", g.batt_v);
        else l10n_format(buf, n, "%s", tr(shifting_batt_text()));
        break;
    }
    default:
        buf[0] = 0;
        break;
    }
}

/* openvelo: all of one ride: 7.8 km ridden, in the first of two climbs, 30.6 km left */
void field_example(field_id_t id, char *buf, size_t n)
{
    static const float k_stat[STAT_COUNT][AGG_COUNT] = {   /* now, lowest, highest, average */
        [STAT_SPEED]     = { 24.6f, 6.2f, 47.3f, 22.8f },
        [STAT_ALTITUDE]  = { 328, 210, 328, 236 },
        [STAT_HR]        = { 145, 92, 171, 138 },
        [STAT_CADENCE]   = { 84, 42, 104, 81 },
        [STAT_ANT_SPEED] = { 24.6f, 6.2f, 47.3f, 22.8f },
        [STAT_POWER]     = { 210, 0, 480, 185 },
        [STAT_TEMP]      = { 21.4f, 17.8f, 24.6f, 20.9f },
        [STAT_PRESSURE]  = { 975, 974, 988, 985 },
        [STAT_BATTERY]   = { 3950, 3900, 4150, 4010 },
    };
    static const struct { field_id_t id; float v; uint8_t decimals; } k_num[] = {   /* in the unit of the field, metric */
        { FIELD_BATTERY_PCT, 80, 0 }, { FIELD_PRELAP_DIST, 5, 2 }, { FIELD_ROUTE_LEFT, 30.6f, 1 }, { FIELD_KCAL_H, 540, 0 },
        { FIELD_HR_PCT_MAX, 78, 0 }, { FIELD_HR_PCT_LTHR, 88, 0 }, { FIELD_PWR_PCT_FTP, 84, 0 }, { FIELD_PWR_KG, 2.8f, 1 },
        { FIELD_NEXT_POINT, 1.25f, 2 }, { FIELD_CLIMB_IN, 1.2f, 2 }, { FIELD_CLIMB_LEFT, 2.4f, 2 }, { FIELD_CLIMB_UP, 146, 0 },
        { FIELD_CLIMB_GRADE, 7.5f, 1 }, { FIELD_CLIMB_AVG, 6.1f, 1 }, { FIELD_ASCENT, 125, 0 },
        { FIELD_PWR_3S, 215, 0 }, { FIELD_PWR_10S, 208, 0 }, { FIELD_PWR_30S, 202, 0 },
    };
    if (id >= FIELD_STAT_BASE && id < FIELD_STAT_END) {
        stat_id_t st = (id - FIELD_STAT_BASE) / AGG_COUNT;
        stats_format(st, k_stat[st][(id - FIELD_STAT_BASE) % AGG_COUNT], true, buf, n);
        return;
    }
    for (size_t i = 0; i < sizeof k_num / sizeof k_num[0]; i++) {
        if (k_num[i].id != id) continue;
        snprintf(buf, n, "%.*f", k_num[i].decimals, units_conv(k_other[other_idx(id)].unit, k_num[i].v));
        return;
    }
    switch (id) {
    case FIELD_TIME_OF_DAY: units_clock(buf, n, 10, 24); snprintf(buf + strlen(buf), n - strlen(buf), ":36"); break;
    case FIELD_ARRIVAL:     units_clock(buf, n, 11, 45); break;
    case FIELD_SUNRISE:     units_clock(buf, n, 6, 12); break;
    case FIELD_SUNSET:      units_clock(buf, n, 20, 38); break;
    case FIELD_SUNSET_IN:   snprintf(buf, n, "10:14"); break;
    case FIELD_TIME_LEFT:   snprintf(buf, n, "1:21"); break;
    case FIELD_PRELAP_TIME: fmt_hms(buf, n, 12 * 60 + 40); break;
    case FIELD_ZONE_TIME:   fmt_hms(buf, n, 6 * 60 + 20); break;
    case FIELD_GOAL:        /* without a value: no goal, or one in a zone */
        if (config_get()->goal_kind == GOAL_ZONE) snprintf(buf, n, "3/%u", config_get()->goal_zone);
        else snprintf(buf, n, "%.1f", units_conv("km", 12.4));
        break;
    case FIELD_SATS:        snprintf(buf, n, "12/18"); break;
    case FIELD_HEADING:     l10n_format(buf, n, "%s", k_dir[l10n_current()][1]); break;
    case FIELD_HR_ZONE: case FIELD_HR_ZONE_BAR: case FIELD_PWR_ZONE: case FIELD_PWR_ZONE_BAR:
        snprintf(buf, n, "Z%d", FIELD_EXAMPLE_ZONE);
        break;
    case FIELD_HR_GRAPH:    field_example(FIELD_STAT(STAT_HR, AGG_CUR), buf, n); break;
    case FIELD_PWR_GRAPH:   field_example(FIELD_STAT(STAT_POWER, AGG_CUR), buf, n); break;
    case FIELD_SPEED_GRAPH: field_example(FIELD_STAT(STAT_SPEED, AGG_CUR), buf, n); break;
    case FIELD_CLIMB_NUM:   snprintf(buf, n, "1/2"); break;
    case FIELD_CLIMB_CAT:   snprintf(buf, n, "%s", k_cat[1]); break;
    case FIELD_GEAR:        snprintf(buf, n, "5/11"); break;
    case FIELD_GEAR_FRONT:  snprintf(buf, n, "1/2"); break;
    case FIELD_GEAR_COMBO:  snprintf(buf, n, "1x5"); break;
    case FIELD_SHIFT_BATT:  snprintf(buf, n, "80%%"); break;
    default:                snprintf(buf, n, "--"); break;   /* times and distances of the ride: they always have a value */
    }
}

/* ---- chooser groups ---------------------------------------------------- */

int field_group_count(void) { return sizeof k_group / sizeof k_group[0]; }
const char *field_group_name(int group) { return tr(k_group[group].name); }

int field_group_items(int group, const field_id_t **items)
{
    *items = k_group[group].items;
    return k_group[group].n;
}

const char *field_group_heading(int group, field_id_t id)
{
    if (k_group[group].items != k_g_train) return NULL;
    return id == FIELD_STAT(STAT_HR, AGG_CUR) ? tr("Heart") : id == FIELD_STAT(STAT_POWER, AGG_CUR) ? tr("Power")
         : id == FIELD_STAT(STAT_CADENCE, AGG_CUR) ? tr("Cadence") : NULL;
}
