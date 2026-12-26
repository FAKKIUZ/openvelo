/* Host test: app/main/ov_elev.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include "ov_elev.h"

#undef NDEBUG
#include <assert.h>

#define NONE INT32_MIN

int main(void)
{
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
