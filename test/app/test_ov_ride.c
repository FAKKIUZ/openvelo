/* app/main/ov_ride.c: what the climb page, the climb values and the next point are told, from the place on the route.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../../app/main/ov_ride.c"

static app_cfg_t cfg;
static bool behind, backwards;
static float off_m;

static bool next_point(void *ctx, uint32_t from_cm, const char **name, uint32_t *at_cm) { *name = "Fontana"; *at_cm = from_cm + 50000; return true; }
static ov_track_t track = { .climb_count = 1, .next_point = next_point };

app_cfg_t *config_get(void) { return &cfg; }
uint32_t route_generation(void) { return 0; }      /* nothing to load */
float route_length_m(void) { return 5000; }
bool route_remaining(float *left, float *off) { *left = 4000; *off = off_m; return true; }
bool route_backwards(void) { return backwards; }
bool route_behind(void) { return behind; }
const ov_track_t *ov_climb_track(void) { return &track; }
bool ov_climb_info(float along_m, ov_climb_info_t *out) { return along_m == 1000; }
int ov_climb_near(float along_m, float within_m) { return along_m == 1000 ? 0 : OV_CLIMBAUTO_NONE; }
const ov_track_t *ov_climb_track_near(bool known, float off, const char **why) { *why = ""; return off <= OV_CLIMB_OFF_M ? &track : NULL; }

/* loading the route is not tested here: with generation 0 and no settings climb_sync() has nothing to do */
void route_lock(void) { assert(0); }
void route_unlock(void) {}
const char *route_name(void) { return ""; }
bool route_is_fit(const char *name) { return false; }
void route_path(const char *name, char *out, size_t n) {}
bool ov_vroute_is(const char *name) { return false; }
size_t route_points(const int32_t **x20, const int32_t **y20) { return 0; }
size_t route_profile(const float **cum_m, const int32_t **ele_cm) { return 0; }
void ovclimb_set_min(uint32_t len_cm, uint32_t grade) {}
bool ov_climb_load(const int32_t *x20, const int32_t *y20, const float *cum_m, const int32_t *ele_cm, size_t n) { return false; }
void ov_climb_keep_gain(uint32_t min_ascent_cm) {}
void ov_climb_drop_climbs(void) {}
int ov_climb_waypoints(const char *path) { return 0; }

/* the texts of field_example() (fields.c) are those of the invented route drawn beside them in the editor */
static void says(field_id_t f, const char *unit_fmt, double v)
{
    char want[24], got[24];
    snprintf(want, sizeof want, unit_fmt, v);
    field_example(f, got, sizeof got);
    if (strcmp(want, got)) { printf("field %d: \"%s\", the route has \"%s\"\n", f, got, want); assert(0); }
}

static void example(void)
{
    const ov_track_t *t = &k_example_track;
    ovr_climb_t c;
    ov_point_t foot, here, ahead, top, p;
    uint32_t at = EXAMPLE_AT_CM;
    assert(t->climb(NULL, 0, &c) && c.start_distance_cm < at && at < c.end_distance_cm);
    assert(t->at(NULL, c.start_distance_cm, &foot) && t->at(NULL, at, &here) && t->at(NULL, at + 10000, &ahead) && t->at(NULL, c.end_distance_cm, &top));
    says(FIELD_ROUTE_LEFT, "%.1f", (t->total_cm - at) / 1e5);
    says(FIELD_CLIMB_LEFT, "%.2f", (c.end_distance_cm - at) / 1e5);
    says(FIELD_CLIMB_UP, "%.0f", (top.elevation_cm - here.elevation_cm) / 100.0);
    says(FIELD_CLIMB_GRADE, "%.1f", (ahead.elevation_cm - here.elevation_cm) / 100.0);
    double avg = 100.0 * (top.elevation_cm - foot.elevation_cm) / (c.end_distance_cm - c.start_distance_cm);
    says(FIELD_CLIMB_AVG, "%.1f", avg);
    assert(fabs(avg * 100 - c.average_gradient) < 5 && c.category == 2);
    says(FIELD_CLIMB_CAT, "Cat. %.0f", 5 - c.category);
    says(FIELD_CLIMB_NUM, "1/%.0f", t->climb_count);
    int32_t low = INT32_MAX, high = 0, peak = 0;
    double up = 0;
    for (uint32_t cm = 0, last = 0; cm <= t->total_cm; cm += 10000) {
        assert(t->at(NULL, cm, &p));
        if (p.elevation_cm > peak) peak = p.elevation_cm;
        if (cm > at) continue;
        if (cm && (uint32_t)p.elevation_cm > last) up += (p.elevation_cm - (double)last) / 100;
        last = p.elevation_cm;
        low = LV_MIN(low, p.elevation_cm);
        high = LV_MAX(high, p.elevation_cm);
    }
    assert(peak == t->max_elevation_cm);
    says(FIELD_ASCENT, "%.0f", up);
    says(FIELD_STAT(STAT_ALTITUDE, AGG_CUR), "%.0f", here.elevation_cm / 100.0);
    says(FIELD_STAT(STAT_ALTITUDE, AGG_MIN), "%.0f", low / 100.0);
    says(FIELD_STAT(STAT_ALTITUDE, AGG_MAX), "%.0f", high / 100.0);
}

int main(void)
{
    example();
    /* metres off the route, on a stretch done long ago, the other way -> climb values, climb for the page, next point, profile */
    static const struct { float off; bool behind, backwards, info; int near; bool point, profile; } k[] = {
        { 0, false, false, true, 0, true, true },
        { 60, false, false, false, OV_CLIMBAUTO_OFF, false, false },
        { 0, true, false, false, OV_CLIMBAUTO_OFF, false, false },            /* crossed: as off the route */
        { 0, false, true, false, OV_CLIMBAUTO_NONE, true, true },             /* the profile says "Senso contrario" by itself */
        { 0, true, true, false, OV_CLIMBAUTO_NONE, true, true },              /* going home along it */
    };
    for (unsigned i = 0; i < sizeof k / sizeof *k; i++) {
        ov_climb_info_t info;
        const char *name, *why;
        float m, along;
        off_m = k[i].off; behind = k[i].behind; backwards = k[i].backwards;
        assert(ov_ride_climb_info(&info) == k[i].info);
        assert(ov_ride_climb_near(300) == k[i].near);
        assert(ov_ride_next_point(&name, &m) == k[i].point && (!k[i].point || m == 500));
        assert((profile_track(&along, &why) != NULL) == k[i].profile && along == 1000);
    }
    puts("ov_ride: ok");
    return 0;
}
