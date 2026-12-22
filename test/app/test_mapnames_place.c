/* Host test: where mapnames_draw writes a place name (app/main/mapnames.c). SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "mapnames.h"

#define W 240
#define H 320

static uint16_t buf[W * H];
static uint8_t prio[W * H];
static int left, right, top, bottom;   /* pixels touched by the names, right < left = none drawn */

static void draw_on(int w, float x, float y, float y2)   /* y2 >= 0: a second town at (x, y2) */
{
    for (int i = 0; i < W * H; i++) buf[i] = 0xffff;
    mapnames_reset(w, H);
    mapnames_place(x, y, "Castelnuovo", MAPNAMES_SMALL);   /* 11 letters: 66 px wide */
    if (y2 >= 0) mapnames_place(x, y2, "Castelfranco", MAPNAMES_SMALL);
    mapnames_draw(buf, prio, 255, 0, 0x1234);
    left = W;
    right = -1;
    top = H;
    bottom = -1;
    for (int i = 0; i < W * H; i++)
        if (buf[i] != 0xffff) {
            if (i % W < left) left = i % W;
            if (i % W > right) right = i % W;
            if (i / W < top) top = i / W;
            if (i / W > bottom) bottom = i / W;
        }
}

static void draw(float x, float y)
{
    draw_on(W, x, y, -1);
}

int main(void)
{
    draw(120, 200);                         /* in the middle: centred on the point */
    assert(left >= 85 && left <= 87 && right >= 151 && right <= 154);
    draw(3, 200);                           /* near the left edge: moved inside */
    assert(left >= 0 && left <= 2 && right >= 66 && right <= 69);
    draw(236, 200);                         /* near the right edge: moved inside */
    assert(right >= W - 3 && right <= W - 1 && left >= W - 70 && left <= W - 67);
    draw(-5, 200);                          /* point off the screen: not written */
    assert(right < left);
    draw(3, 40);                            /* moved inside it would cover the compass: not written */
    assert(right < left);
    draw_on(60, 30, 200, -1);               /* wider than the screen: not written */
    assert(right < left);
    draw(3, 200);
    int one = bottom - top;                 /* height of one name */
    draw_on(W, 3, 200, 204);                /* two towns at the same edge: the second goes below the first */
    assert(left <= 2 && bottom - top >= one + 20);
    puts("test_mapnames_place: ok");
    return 0;
}
