/* Host test of app/main/ride.c and stats.c: moving time and total time of a ride.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include "config.h"
#include "health.h"
#include "ov_hist.h"
#include "ride.h"
#include "stats.h"
#include "tracklog.h"
#include "trail.h"
#include "trip.h"
#include "units.h"

static int64_t s_us = 1000000;
int64_t esp_timer_get_time(void) { return s_us; }
static void wait_s(int s) { s_us += s * 1000000LL; }

static app_cfg_t s_cfg;
app_cfg_t *config_get(void) { return &s_cfg; }
esp_err_t tracklog_start(void) { return ESP_OK; }
void tracklog_pause(void) { }
void tracklog_resume(void) { }
void tracklog_stop(void) { }
void trip_reset(void) { }
void trail_reset(void) { }
static int s_route_starts;
void route_ride_start(void) { s_route_starts++; }
void health_reset(void) { }
double units_conv(const char *unit, double v) { (void)unit; return v; }   /* only stats_format() asks */

static void check(uint32_t total_s, uint32_t moving_s)
{
    assert(stats_elapsed_ms() == total_s * 1000 && stats_session_ms() == moving_s * 1000);
}

int main(void)
{
    stats_init();
    ride_init(NULL);
    wait_s(60); check(0, 0);                       /* waiting for the start */
    ride_start(); wait_s(10); check(10, 10);
    ride_pause(); wait_s(5); check(15, 10);        /* a pause counts in the total only */
    ride_resume(); wait_s(2); check(17, 12);
    ride_end(); wait_s(100); check(17, 12);        /* both stand still after the end */
    assert(s_route_starts == 1);                   /* once for a ride, not after a pause */
    ride_start(); check(0, 0);                     /* a new ride starts from zero */
    wait_s(3); ride_pause(); wait_s(4);
    ride_end(); wait_s(9); check(7, 3);            /* ended from the pause */
    stats_reset(); wait_s(9); check(0, 0);
    int w;
    stats_update(STAT_POWER, 200); ov_hist_tick(); assert(ov_hist_power(30, &w) && w == 200);
    ride_start(); assert(!ov_hist_power(30, &w));  /* the average power starts again too */
    puts("PASS: moving time and total time");
    return 0;
}
