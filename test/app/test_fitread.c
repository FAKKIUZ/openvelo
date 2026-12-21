/* Host test: fitread.c reads the ride details the history shows (temperature, grade, altitude, moving time, laps),
 * from the session and from the records. The FIT files are made here. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fitread.h"

static uint8_t s_buf[4096];
static size_t s_n;

static void put(const void *p, size_t n) { memcpy(s_buf + s_n, p, n); s_n += n; }
static void u8(uint8_t v) { put(&v, 1); }
static void u16(uint16_t v) { put(&v, 2); }
static void u32(uint32_t v) { put(&v, 4); }

/* definition: local message `loc`, global `gl`, fields (num, size, base type) */
static void def(int loc, int gl, const uint8_t (*f)[3], int n)
{
    u8(0x40 | loc); u8(0); u8(0); u16((uint16_t)gl); u8((uint8_t)n);
    for (int i = 0; i < n; i++) put(f[i], 3);
}

static void start(void) { s_n = 14; memset(s_buf, 0, sizeof s_buf); s_buf[0] = 14; s_buf[1] = 0x10; memcpy(s_buf + 8, ".FIT", 4); }
static void finish(const char *path)
{
    uint32_t data = (uint32_t)(s_n - 14);
    memcpy(s_buf + 4, &data, 4);
    FILE *f = fopen(path, "wb");
    assert(f);
    fwrite(s_buf, 1, s_n, f);
    fclose(f);
}

/* record: time, altitude (u16, x5 + 500), temperature (s8), grade (s16, x100), speed (u16 mm/s) */
static void record_def(void)
{
    static const uint8_t f[][3] = { { 253, 4, 0x86 }, { 2, 2, 0x84 }, { 13, 1, 1 }, { 9, 2, 0x83 }, { 6, 2, 0x84 }, { 5, 4, 0x86 } };
    def(0, 20, f, 6);
}
static void record(uint32_t ts, float alt, int8_t temp, int grade_x100, uint16_t speed_mms, uint32_t dist_cm)
{
    u8(0); u32(ts); u16((uint16_t)((alt + 500) * 5)); u8((uint8_t)temp); u16((uint16_t)(int16_t)grade_x100); u16(speed_mms); u32(dist_cm);
}

/* lap (19) and session (18): time, timer, distance, moving, avg altitude, work, avg grade */
static void summary_def(int loc, int gl, bool session)
{
    uint8_t f[][3] = { { 253, 4, 0x86 }, { 7, 4, 0x86 }, { 9, 4, 0x86 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } };
    f[3][0] = session ? 59 : 52; f[3][1] = 4; f[3][2] = 0x86;   /* total_moving_time */
    f[4][0] = session ? 49 : 42; f[4][1] = 2; f[4][2] = 0x84;   /* avg_altitude */
    f[5][0] = session ? 48 : 41; f[5][1] = 4; f[5][2] = 0x86;   /* total_work */
    f[6][0] = session ? 52 : 45; f[6][1] = 2; f[6][2] = 0x83;   /* avg_grade */
    def(loc, gl, f, 7);
}
static void summary(int loc, uint32_t ts, uint32_t timer_ms, uint32_t dist_cm, uint32_t moving_ms, float avg_alt, uint32_t work, int grade_x100)
{
    u8(loc); u32(ts); u32(timer_ms); u32(dist_cm); u32(moving_ms); u16((uint16_t)((avg_alt + 500) * 5)); u32(work); u16((uint16_t)(int16_t)grade_x100);
}

static char s_dir[256];
static const char *P(char k) { static char b[320]; snprintf(b, sizeof b, "%s/fitread_%c.fit", s_dir, k); return b; }

static int s_laps;
static float s_lap_dist[4];
static void lap_cb(const fit_summary_t *lap, int i, void *ctx)
{
    assert(i == s_laps && i < 4 && ctx == &s_laps);
    s_lap_dist[i] = lap->distance_m;
    s_laps++;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    snprintf(s_dir, sizeof s_dir, "%s", argv[1]);
    /* a ride with a session, two laps and records */
    start();
    record_def();
    record(1000, 100, 14, 150, 5000, 0);
    record(1001, 110, 11, 800, 6000, 5000);    /* coldest */
    record(1002, 105, 19, -450, 7000, 11000);  /* warmest */
    record(1003, 120, 1, 1230, 0, 11000); /* steepest: 12.30% */
    summary_def(1, 19, false);
    summary(1, 1003, 3000, 11000, 2500, 111.0f, 0xFFFFFFFF, 400);
    summary(1, 1003, 3000, 7000, 2500, 112.0f, 0xFFFFFFFF, 410);
    summary_def(2, 18, true);
    summary(2, 1003, 3000, 18000, 2900, 110.0f, 0xFFFFFFFF, 420);
    finish(P('a'));

    fit_summary_t s;
    assert(fitread_file_laps(P('a'), NULL, NULL, &s, lap_cb, &s_laps) == ESP_OK);
    assert(s.has_session && s.laps == 2 && s_laps == 2);
    assert(fabsf(s_lap_dist[0] - 110.0f) < 0.01f && fabsf(s_lap_dist[1] - 70.0f) < 0.01f);
    assert(s.moving_ms == 2900);
    assert(s.has_avg_alt && fabsf(s.avg_alt_m - 110.0f) < 0.3f);
    assert(s.work_j == -1);                      /* no power meter: unknown */
    assert(s.has_avg_grade && fabsf(s.avg_grade_pct - 4.20f) < 0.001f);
    assert(s.has_max_grade && fabsf(s.max_grade_pct - 12.30f) < 0.001f);
    assert(s.min_temp_c == 1 && s.max_temp_c == 19);

    /* without the lap callback and the same file: same summary */
    fit_summary_t t;
    assert(fitread_file(P('a'), NULL, NULL, &t) == ESP_OK && t.laps == 2 && t.moving_ms == 2900);

    /* no session, no laps: from the records; what they do not hold stays unknown */
    start();
    record_def();
    record(2000, 200, 8, -100, 4000, 0);
    record(2010, 210, 9, -300, 4000, 4000);
    finish(P('b'));
    assert(fitread_file(P('b'), NULL, NULL, &s) == ESP_OK);
    assert(!s.has_session && s.laps == 0 && s.moving_ms == 0 && !s.has_avg_grade && s.work_j == -1);
    assert(s.has_avg_alt && fabsf(s.avg_alt_m - 205.0f) < 0.3f);
    assert(s.min_temp_c == 8 && s.max_temp_c == 9);
    assert(s.has_max_grade && fabsf(s.max_grade_pct + 1.0f) < 0.001f);

    /* no temperature and no grade at all */
    start();
    {
        static const uint8_t f[][3] = { { 253, 4, 0x86 }, { 5, 4, 0x86 } };
        def(0, 20, f, 2);
        u8(0); u32(3000); u32(0);
        u8(0); u32(3010); u32(1000);
    }
    finish(P('c'));
    assert(fitread_file(P('c'), NULL, NULL, &s) == ESP_OK);
    assert(s.min_temp_c == INT_MIN && s.max_temp_c == INT_MIN && !s.has_max_grade && !s.has_avg_alt);

    remove(P('a')); remove(P('b')); remove(P('c'));
    puts("fitread: ok");
    return 0;
}
