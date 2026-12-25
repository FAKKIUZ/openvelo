/* Host test of app/main/ov_hist.c, with the real stats.c: power over 3, 10 and 30 seconds.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include "ov_hist.h"
#include "stats.h"
#include "units.h"

static int64_t s_us = 5000000;
int64_t esp_timer_get_time(void) { return s_us; }
double units_conv(const char *unit, double v) { (void)unit; return v; }

static void ride(int seconds, int watts)   /* the sensor sends four times a second */
{
    for (int s = 0; s < seconds; s++) {
        for (int i = 0; i < 4; i++) { s_us += 250000; stats_update(STAT_POWER, watts); }
        ov_hist_tick();
    }
}
static void silent(int seconds) { while (seconds--) { s_us += 1000000; ov_hist_tick(); } }

static int avg(int seconds)
{
    int w = -1;
    return ov_hist_power(seconds, &w) ? w : -1;
}
static void check(int a3, int a10, int a30)
{
    if (avg(3) != a3 || avg(10) != a10 || avg(30) != a30) fprintf(stderr, "%d %d %d, not %d %d %d\n", avg(3), avg(10), avg(30), a3, a10, a30);
    assert(avg(3) == a3 && avg(10) == a10 && avg(30) == a30);
}

int main(void)
{
    stats_init();
    ov_hist_tick(); check(-1, -1, -1);            /* no sensor */
    ride(1, 200); check(200, 200, 200);           /* the average of what there is */
    ride(1, 101); check(151, 151, 151);           /* 150.5, rounded up */
    ride(28, 200); ride(3, 300); check(300, 230, 210);
    ride(3, 0); check(0, 170, 190);               /* not pedalling counts */
    ride(100, 250); check(250, 250, 250);         /* round the ring */

    stats_set_paused(true);                       /* a pause does not stop them, as the live value */
    ride(3, 100); check(100, 205, 235);
    stats_set_paused(false);

    ride(30, 100); silent(5); check(100, 100, 100);   /* a short silence keeps the last value */
    silent(1); check(-1, -1, -1);                 /* as the live value: "--" after 6 seconds */
    ride(1, 80); check(80, 80, 80);               /* nothing from before */

    ride(30, 100);                                /* the main loop is late: 5 seconds in one go */
    s_us += 5000000; stats_update(STAT_POWER, 200); ov_hist_tick(); check(200, 150, 117);
    ov_hist_tick(); check(200, 150, 117);         /* twice in a second: once */
    s_us += 400000000LL; stats_update(STAT_POWER, 50); ov_hist_tick(); check(50, 50, 50);
    for (int i = 0; i < 1000; i++) {              /* a loop of 1.05 s: still 30 seconds, not 31.5 */
        s_us += 1050000; stats_update(STAT_POWER, i < 971 ? 100 : 400); ov_hist_tick();
    }
    assert(avg(30) == 400);
    ov_hist_reset(); check(-1, -1, -1);
    ride(1, 65535); check(65535, 65535, 65535);
    puts("PASS: average power");
    return 0;
}
