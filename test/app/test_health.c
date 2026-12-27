/* Host test of app/main/health.c: calories and time in zones follow the real time, not the number of ticks;
 * the calories come from the best live source.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ant.h"
#include "config.h"
#include "gps.h"
#include "health.h"
#include "stats.h"
#include "units.h"
#include "utc.h"

static int64_t s_us = 1000000;
int64_t esp_timer_get_time(void) { return s_us; }

static app_cfg_t s_cfg = { .weight_kg = 75, .birth_year = 1990, .max_hr = 200, .ftp_w = 200 };
app_cfg_t *config_get(void) { return &s_cfg; }
static uint32_t s_unix;   /* 0 = the clock is not set */
bool utc_now(uint32_t *t) { *t = s_unix; return s_unix != 0; }
static bool s_power = true, s_strap, s_wheel, s_gps;
static int s_bpm = 150;
static uint32_t s_gps_age_ms;
void ant_get(ant_sensors_t *a) { *a = (ant_sensors_t){ .power_w = 198, .hr_bpm = s_bpm, .speed_kmh = 20 }; }
bool ant_live(uint8_t a, uint8_t b)
{
    (void)b;
    return a == ANT_DEV_POWER ? s_power : a == ANT_DEV_HR ? s_strap : a == ANT_DEV_SPEED && s_wheel;
}
void gps_get(gps_fix_t *g) { *g = (gps_fix_t){ .valid = s_gps, .speed_kmh = 30, .last_rx_ms = (uint32_t)(s_us / 1000) - s_gps_age_ms }; }
double units_conv(const char *unit, double v) { (void)unit; return v; }

/* 198 W = 0.2 kcal/s, power zone 4 (180..209 W); 150 bpm = zone 3 of 200 */
static void ticks(int n, int ms)
{
    while (n--) {
        s_us += ms * 1000LL;
        stats_update(STAT_HR, 150);
        stats_update(STAT_POWER, 198);
        health_tick();
    }
}

static void check(uint32_t ms)
{
    assert(fabsf(health_kcal() - ms * 0.0002f) < 0.01f);
    assert(health_hr_zone_ms(3) == ms && health_pwr_zone_ms(4) == ms);
}

static void start(void)
{
    stats_reset();
    health_reset();
    stats_set_paused(false);
}

/* 100 s with the sensors as they are now: where the calories come from and how many */
static void source(const char *name, float kcal)
{
    start();
    ticks(100, 1000);
    assert(!strcmp(health_kcal_source(), name) && fabsf(health_kcal() - kcal) < 0.05f);
}

static void sources(void)
{
    s_power = s_strap = s_wheel = s_gps = true;
    source("power", 20.0f);
    s_power = false;
    source("HR", 24.50f);                          /* Keytel 2005, 150 bpm, 75 kg, 35 years (no clock), man */
    s_cfg.sex = 1;
    source("HR", 15.85f);                          /* woman */
    s_cfg.sex = 0;
    s_cfg.rest_hr = 60;                            /* VO2max 51 */
    source("HR", 23.52f);
    s_cfg.sex = 1;
    source("HR", 17.83f);
    s_cfg.sex = 0;
    s_cfg.rest_hr = 0;
    s_bpm = 40;
    source("HR", 2.08f);                           /* at rest: 1 kcal/kg/h without a height */
    s_bpm = 0;
    source("speed", 17.5f);                        /* strap without contact: the wheel, 20 km/h */
    s_strap = s_wheel = false;
    source("speed", 26.25f);                       /* the satellites, 30 km/h */
    s_gps_age_ms = 3000;
    source("--", 0);                               /* an old position is no speed */
}

static float rate(int bpm)
{
    s_bpm = bpm;
    start();
    ticks(1, 1000);
    return health_kcal() * 3600;                   /* kcal/h */
}

/* any profile: never below the consumption at rest, no step, never down when the heart goes up */
static void profiles(void)
{
    static const int k_max[] = { 0, 120, 184, 230 }, k_rest[] = { 0, 30, 60, 100 }, k_kg[] = { 30, 75, 200 };
    app_cfg_t was = s_cfg;
    s_power = false;
    s_strap = true;
    for (int i = 0; i < 4 * 4 * 3 * 2; i++) {
        s_cfg.max_hr = k_max[i % 4];
        s_cfg.rest_hr = k_rest[i / 4 % 4];
        s_cfg.weight_kg = k_kg[i / 16 % 3];
        s_cfg.sex = i / 48;
        float last = rate(25);
        float low = health_max_hr() * 0.57f, rest = s_cfg.rest_hr ? s_cfg.rest_hr : 60;
        if (rest > low - 10) rest = low - 10;
        /* one beat more: at most the slope of the line below 57 % of the maximum, or that of the study (9.1) */
        float step = fmaxf(9.2f, (rate((int)ceilf(low)) - last) / (low - rest)) + 0.5f;
        assert(fabsf(last - s_cfg.weight_kg) < 0.5f);
        for (int bpm = 26; bpm <= 230; bpm++) {
            float r = rate(bpm);
            assert(r >= last - 0.1f && r - last < step);
            last = r;
        }
    }
    s_cfg = was;
    /* a whole profile with the clock set: 36 years, 1688 kcal a day at rest */
    s_unix = 1798329600;                           /* 2026-12-27 */
    s_cfg.height_cm = 178;
    s_cfg.max_hr = 184;
    s_cfg.rest_hr = 60;
    assert(health_age() == 36 && health_bmr_kcal() == 1688);
    assert(fabsf(rate(60) - 70.3f) < 0.5f);
    assert(fabsf(rate(80) - 224.7f) < 0.5f);
    assert(fabsf(rate(150) - 827.3f) < 0.5f);
    s_unix = 0;
    s_cfg = was;
    /* a fitter heart burns more at the same beat */
    s_cfg.rest_hr = 50;
    float fit = rate(140);
    s_cfg.rest_hr = 70;
    assert(rate(140) < fit - 50);
    s_cfg = was;
}

int main(void)
{
    stats_init();
    health_init();
    start();
    ticks(100, 1000); check(100000);
    start();
    ticks(100, 1150); check(115000);               /* a slow loop loses nothing */
    stats_set_paused(true);
    ticks(50, 1000); check(115000);                /* a pause counts nothing... */
    stats_set_paused(false);
    ticks(1, 1000); check(116000);                 /* ...nor does the first tick after it */
    ticks(1, 60000); check(121000);                /* a long stall counts 5 s */
    ticks(1, 1000); check(122000);
    stats_reset();                                 /* a tick between the two resets */
    ticks(1, 1000); check(123000);
    health_reset(); check(0);
    sources();
    profiles();
    puts("PASS: calories and zones over the real time, calorie sources");
    return 0;
}
