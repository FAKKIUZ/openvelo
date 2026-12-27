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
bool utc_now(uint32_t *t) { (void)t; return false; }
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
    s_bpm = 40;
    source("HR", 0);                               /* never below zero */
    s_bpm = 0;
    source("speed", 17.5f);                        /* strap without contact: the wheel, 20 km/h */
    s_strap = s_wheel = false;
    source("speed", 26.25f);                       /* the satellites, 30 km/h */
    s_gps_age_ms = 3000;
    source("--", 0);                               /* an old position is no speed */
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
    puts("PASS: calories and zones over the real time, calorie sources");
    return 0;
}
