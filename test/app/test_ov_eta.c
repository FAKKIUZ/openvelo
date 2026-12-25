/* Host test of app/main/ov_eta.c: time left on the route. SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "config.h"
#include "ride.h"
#include "route.h"
#include "stats.h"
#include "trip.h"
#include "utc.h"
#include "ov_eta.h"

/* the ride, the route and the clock are made up; units.c is the real one */
static app_cfg_t s_cfg;
static ride_mode_t s_mode = RIDE_RIDING;
static bool s_route = true, s_clock = true;
static uint32_t s_age_ms, s_now;
static int32_t s_tz;
app_cfg_t *config_get(void) { return &s_cfg; }
int32_t config_tz_s(uint32_t utc) { (void)utc; return s_tz; }
ride_mode_t ride_mode(void) { return s_mode; }
bool route_remaining(float *left, float *off) { *left = 20000; *off = 0; return s_route; }
bool route_tracked_within(uint32_t ms) { return s_age_ms <= ms; }
float trip_distance_m(void) { return 10000; }
uint32_t stats_session_ms(void) { return 1800000; }   /* 20 km at 20 km/h: one hour left */
bool utc_now(uint32_t *t) { *t = s_now; return s_clock; }
const char *tr(const char *s) { return s; }

static bool shows(bool arrival, const char *want)
{
    char b[16];
    ov_eta_text(arrival, b, sizeof b);
    if (strcmp(b, want)) printf("%s, not %s\n", b, want);
    return !strcmp(b, want);
}
static bool both(const char *left, const char *arrival) { return shows(false, left) && shows(true, arrival); }

static void text(void)
{
    const uint32_t day = 20000u * 86400;
    s_now = day + 9 * 3600 + 39 * 60 + 59;              /* the clock shows 09:39: the sum on the screen is right */
    assert(both("1:00", "10:39"));
    s_tz = 3600;
    assert(both("1:00", "11:39"));
    s_now = day + 22 * 3600 + 30 * 60;                  /* 23:30 here: after midnight */
    assert(both("1:00", "00:30"));
    s_cfg.clock12 = 1;
    assert(both("1:00", "12:30"));
    s_now = day + 13 * 3600 + 5 * 60;
    assert(both("1:00", "3:05"));
    s_cfg.clock12 = 0;
    s_tz = -5 * 3600;                                   /* west of Greenwich, the day before there */
    s_now = day + 2 * 3600;
    assert(both("1:00", "22:00"));
    s_mode = RIDE_PAUSED;
    assert(both("1:00", "22:00"));
    s_mode = RIDE_IDLE;
    assert(both("--", "--"));
    s_mode = RIDE_RIDING;
    s_clock = false;
    assert(both("1:00", "--"));
    s_clock = true;
    s_route = false;
    assert(both("--", "--"));
    s_route = true;
    s_age_ms = OV_ETA_LOST_MS;                          /* a short tunnel, then a longer one */
    assert(both("1:00", "22:00"));
    s_age_ms++;
    assert(both("--", "--"));
}

int main(void)
{
    uint32_t s = 7;
    assert(ov_eta_left_s(20000, 0, 10000, 1800000, &s) && s == 3600);   /* 20 km at 20 km/h */
    assert(ov_eta_left_s(0, 0, 10000, 1800000, &s) && s == 0);          /* at the end */
    /* the start of a ride: both the distance and the time are needed */
    assert(ov_eta_left_s(1000, 0, 500, 120000, &s) && s == 240);
    s = 7;
    assert(!ov_eta_left_s(1000, 0, 499, 120000, &s));
    assert(!ov_eta_left_s(1000, 0, 500, 119999, &s));
    assert(!ov_eta_left_s(1000, 0, 0, 0, &s));
    /* off the route */
    assert(!ov_eta_left_s(1000, 50.5f, 5000, 900000, &s));
    /* too long, or no number at all */
    assert(!ov_eta_left_s(360000, 0, 1000, 1000000, &s));
    assert(!ov_eta_left_s(NAN, 0, 5000, 900000, &s));
    assert(!ov_eta_left_s(1000, NAN, 5000, 900000, &s));
    assert(!ov_eta_left_s(1000, 0, NAN, 900000, &s));
    assert(s == 7);   /* untouched when there is no estimate */
    assert(ov_eta_left_s(1000, 50, 5000, 900000, &s) && s == 180);
    assert(ov_eta_left_s(359900, 0, 1000, 1000000, &s) && (s + 30) / 60 < 6000);
    text();
    puts("test_ov_eta: ok");
    return 0;
}
