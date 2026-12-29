/* Host test: app/main/ov_elev.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include "ov_elev.h"

#undef NDEBUG
#include <assert.h>

#define NONE INT32_MIN
#define PLAIN OV_ELEV_PLAIN

static int of(double g) { return g < 0.03 ? 0 : g < 0.06 ? 1 : g < 0.09 ? 2 : 3; }

/* 40 columns, each with its own gradient in % */
static void bands(const int *pct, float col_m, bool back, uint8_t *band)
{
    int32_t e[41] = { 0 };
    for (int i = 0; i < 40; i++) e[i + 1] = e[i] + (int32_t)((float)pct[i] * col_m);
    if (back) for (int i = 0, j = 40; i < j; i++, j--) { int32_t v = e[i]; e[i] = e[j]; e[j] = v; }
    ov_elev_bands(e, 40, col_m, band, of);
}

static void test_bands(void)
{
    uint8_t b[40];
    int g[40] = { 0 };
    for (int i = 10; i < 20; i++) g[i] = 7;
    for (int i = 20; i < 30; i++) g[i] = -7;
    bands(g, 400, false, b);                      /* level, up, down, level */
    assert(b[0] == PLAIN && b[13] == 2 && b[17] == 2 && b[22] == PLAIN && b[39] == PLAIN);
    bands(g, 400, true, b);                       /* the other way round it climbs where it went down */
    assert(b[0] == PLAIN && b[13] == 2 && b[17] == 2 && b[22] == PLAIN && b[39] == PLAIN);
    for (int i = 0; i < 40; i++) g[i] = i % 2 ? 9 : -9;
    bands(g, 10, false, b);                       /* 10 m bumps are not climbs */
    for (int i = 0; i < 40; i++) assert(b[i] == PLAIN);
    for (int i = 0; i < 40; i++) g[i] = i * 7 % 13 - 2;
    bands(g, 400, false, b);                      /* no colour is too narrow to read */
    for (int i = 0, n; i < 40; i += n) {
        for (n = 1; i + n < 40 && b[i + n] == b[i]; n++) { }
        assert(n >= OV_ELEV_RUN);
    }
    for (int i = 0; i < 40; i++) g[i] = 4;
    bands(g, 1, false, b);                        /* a track shorter than the 200 m */
    for (int i = 0; i < 40; i++) assert(b[i] == 1);
    int32_t e[] = { 0, 4000, 0 };
    ov_elev_bands(e, 2, 1000, b, of);             /* fewer columns than the narrowest colour */
    ov_elev_bands(e, 1, 1000, b, of);
    assert(b[0] == 1);
}

int main(void)
{
    test_bands();
    int32_t out[11];
    /* points far apart and close together: the chart follows the distance, not the count */
    const float d[] = { 0, 800, 900, 1000 };
    const int32_t e[] = { 0, 8000, 4000, 0 };
    assert(ov_elev_columns(d, e, 4, out, 10));
    const int32_t want[] = { 0, 1000, 2000, 3000, 4000, 5000, 6000, 7000, 8000, 4000, 0 };
    for (int i = 0; i <= 10; i++) assert(out[i] >= want[i] - 1 && out[i] <= want[i] + 1);
    /* gaps: straight in the middle, level at the ends */
    const float g[] = { 0, 100, 200, 300, 400, 500 };
    const int32_t h[] = { NONE, 1000, NONE, 3000, 3500, NONE };
    assert(ov_elev_columns(g, h, 6, out, 5));
    assert(out[0] == 1000 && out[1] == 1000 && out[2] == 2000 && out[3] == 3000 && out[4] == 3500 && out[5] == 3500);
    /* a stop: two points at the same distance */
    const float s[] = { 0, 50, 50, 100 };
    const int32_t t[] = { 0, 100, 200, 300 };
    assert(ov_elev_columns(s, t, 4, out, 2) && out[0] == 0 && out[1] == 200 && out[2] == 300);
    /* sharp summits between two edges keep their height, the higher of two at the same edge wins */
    const float u[] = { 0, 140, 150, 155, 160, 300 };
    const int32_t v[] = { 0, 0, 9000, 100, 5000, 0 };
    assert(ov_elev_columns(u, v, 6, out, 3) && out[0] == 0 && out[1] < 5000 && out[2] == 9000 && out[3] == 0);
    /* below the sea */
    const int32_t low[] = { -500, -300 };
    assert(ov_elev_columns(g, low, 2, out, 2) && out[0] == -500 && out[1] == -400 && out[2] == -300);
    /* nothing to draw */
    const int32_t one[] = { NONE, 1000, NONE };
    const float still[] = { 7, 7, 7 };
    assert(!ov_elev_columns(g, one, 3, out, 5));
    assert(!ov_elev_columns(still, e, 3, out, 5));
    assert(!ov_elev_columns(g, e, 0, out, 5));
    return 0;
}
