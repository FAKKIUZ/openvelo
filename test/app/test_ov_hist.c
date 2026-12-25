/* Host test of app/main/ov_hist.c, with the real stats.c: power over 3, 10 and 30 seconds, columns of the graphs.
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

/* a ride with all three values; below zero: that sensor is silent */
static void go(int seconds, int bpm, int watts, float kmh)
{
    while (seconds--) {
        s_us += 1000000;
        if (bpm >= 0) stats_update(STAT_HR, bpm);
        if (watts >= 0) stats_update(STAT_POWER, watts);
        if (kmh >= 0) stats_update(STAT_SPEED, kmh);
        ov_hist_tick();
    }
}
static uint16_t s_g[OV_GRAPH_COUNT][OV_GRAPH_COLS];
static uint32_t graphs(void)
{
    uint32_t version = 0;
    for (int g = 0; g < OV_GRAPH_COUNT; g++) version = ov_hist_graph((ov_graph_t)g, s_g[g]);
    return version;
}
static void last(int back, int bpm, int watts, int kmh10)   /* the column `back` places before the last one */
{
    int i = OV_GRAPH_COLS - 1 - back, h = s_g[OV_GRAPH_HR][i], p = s_g[OV_GRAPH_POWER][i], v = s_g[OV_GRAPH_SPEED][i];
    if (h != bpm || p != watts || v != kmh10) fprintf(stderr, "column -%d: %d %d %d, not %d %d %d\n", back, h, p, v, bpm, watts, kmh10);
    assert(h == bpm && p == watts && v == kmh10);
}
#define NONE OV_GRAPH_NONE

static void test_graphs(void)
{
    stats_reset(); ov_hist_reset(); stats_set_paused(true);
    go(50, 100, 100, 10);                         /* before the ride: nothing */
    uint32_t v = graphs();
    for (int i = 0; i < OV_GRAPH_COLS; i++) last(i, NONE, NONE, NONE);

    stats_reset(); ov_hist_reset(); stats_set_paused(false);
    assert(graphs() != v);                        /* a reset is seen */
    v = graphs();
    go(9, 120, 200, 25.5f); assert(graphs() == v); last(0, NONE, NONE, NONE);
    go(1, 130, 0, 25.5f); assert(graphs() == v + 1); last(0, 121, 180, 255); last(1, NONE, NONE, NONE);

    go(5, 100, 100, 20); go(5, 0, 0, 0); graphs(); last(0, 100, 50, 100);   /* a strap without contact is not a zero */
    last(1, 121, 180, 255);

    go(4, 140, 300, 30); stats_set_paused(true);  /* a pause: nothing moves, the column goes on after it */
    v = graphs(); go(300, 90, 0, 0); assert(graphs() == v);
    stats_set_paused(false); go(5, 140, 300, 30); assert(graphs() == v);
    go(1, 140, 300, 30); assert(graphs() == v + 1); last(0, 140, 300, 300); last(1, 100, 50, 100);

    go(30, -1, 150, 30); graphs();                /* the strap is lost: a gap, not a zero; the others go on */
    last(0, NONE, 150, 300); last(1, NONE, 150, 300);
    last(2, 140, 150, 300);                       /* the 5 seconds a silent value still counts as live */
    go(10, 150, 150, 30); graphs(); last(0, 150, 150, 300); last(1, NONE, 150, 300);

    v = graphs();                                 /* the main loop is late: the columns keep their 10 seconds */
    s_us += 20000000;
    stats_update(STAT_HR, 160); stats_update(STAT_POWER, 160); stats_update(STAT_SPEED, 16); ov_hist_tick();
    assert(graphs() == v + 2); last(0, 160, 160, 160); last(1, 160, 160, 160); last(2, 150, 150, 300);

    v = graphs();                                 /* later than 30 seconds: only 30 of them count */
    s_us += 400000000LL; stats_update(STAT_HR, 90); stats_update(STAT_POWER, 90); stats_update(STAT_SPEED, 9); ov_hist_tick();
    assert(graphs() == v + 3); last(0, 90, 90, 90); last(2, 90, 90, 90); last(3, 160, 160, 160);

    for (int i = 0; i < 250; i++) go(10, 60 + i % 100, i, i / 10.0f);       /* round the ring */
    graphs();
    for (int i = 0; i < OV_GRAPH_COLS; i++) last(i, 60 + (249 - i) % 100, 249 - i, 249 - i);

    go(10, 200, 65535, 9000); graphs(); last(0, 200, NONE - 1, NONE - 1);   /* never taken for a gap */
    ov_hist_reset(); graphs(); last(0, NONE, NONE, NONE);
    go(5, 100, 100, 10); ov_hist_reset(); go(9, 150, 150, 15); graphs(); last(0, NONE, NONE, NONE);
    go(1, 150, 150, 15); graphs(); last(0, 150, 150, 150);                  /* nothing left of the column begun before */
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
    test_graphs();
    puts("PASS: average power, columns of the graphs");
    return 0;
}
