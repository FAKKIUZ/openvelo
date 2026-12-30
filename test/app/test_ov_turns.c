/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ov_turns.h"

static ov_ways_t s_ways;
static void piece(ov_arms_t *a, const float *east, const float *north, size_t n, const char *name, ov_way_t kind)
{
    ov_arms_way(a, east, north, n, name, kind);
    ov_ways_add(&s_ways, east, north, n, name, kind);
}
#define PIECE(a, name, kind, e, n) piece(a, (float[])e, (float[])n, sizeof (float[])e / sizeof(float), name, kind)
#define P(...) { __VA_ARGS__ }

/* a road that the map cuts into pieces around a junction is still one arm */
static void joined_roads(void)
{
    /* in from the west, a road from the south; the road north is cut 15 m on */
    ov_arms_t a = { 0 };
    s_ways.n = s_ways.n_pts = 0;
    PIECE(&a, "Via Arrivo", OV_WAY_ROAD, P(-80, 0), P(0, 0));
    PIECE(&a, "Via Sud", OV_WAY_ROAD, P(0, 0), P(-80, 0));
    PIECE(&a, "Via Nord", OV_WAY_ROAD, P(0, 0), P(0, 15));
    PIECE(&a, "Via Dopo", OV_WAY_ROAD, P(0, 0), P(60, 15));      /* drawn the other way round */
    assert(a.n == 2 && !ov_arms_junction(&a));
    ov_arms_join(&a, &s_ways);
    assert(a.n == 3 && ov_arms_junction(&a) && !strcmp(ov_arms_name(&a, 0), "Via Nord"));
    ov_arms_join(&a, &s_ways);                                    /* the same again changes nothing */
    assert(a.n == 3);

    /* three pieces, the middle one inside the circle; the first has no name: the next gives it.
     * A path that goes on as a road is still a path */
    ov_arms_t b = { 0 };
    s_ways.n = s_ways.n_pts = 0;
    PIECE(&b, NULL, OV_WAY_PATH, P(0, 0), P(0, 14));
    PIECE(&b, "Via Terza", OV_WAY_ROAD, P(0, 0), P(20, 60));
    PIECE(&b, "Via Seconda", OV_WAY_ROAD, P(0, 0), P(14, 20));
    ov_arms_join(&b, &s_ways);
    assert(b.n == 1 && fabsf(b.bearing[0]) < 1 && b.kind[0] == OV_WAY_PATH && !strcmp(b.name[0], "Via Seconda"));

    /* a fork 15 m on is another junction: one arm, the straightest. A road that only turns back is not followed */
    ov_arms_t c = { 0 };
    s_ways.n = s_ways.n_pts = 0;
    PIECE(&c, "Via Nord", OV_WAY_ROAD, P(0, 0), P(0, 15));
    PIECE(&c, "Traversa", OV_WAY_ROAD, P(-60, 0, 60), P(15, 15, 15));
    PIECE(&c, "Via Nord", OV_WAY_ROAD, P(0, 5), P(15, 60));
    ov_arms_join(&c, &s_ways);
    assert(c.n == 1 && c.bearing[0] > 0 && c.bearing[0] < 10);

    /* the straightest is a path: the road is followed, whatever the order. When there is only the path, the arm is a path */
    for (int order = 0; order < 2; order++) {
        ov_arms_t f = { 0 };
        s_ways.n = s_ways.n_pts = 0;
        PIECE(&f, "Via Nord", OV_WAY_ROAD, P(0, 0), P(0, 15));
        if (order) PIECE(&f, NULL, OV_WAY_PATH, P(0, 0), P(15, 60));
        PIECE(&f, "Via Nord", OV_WAY_ROAD, P(0, 40), P(15, 40));
        if (!order) PIECE(&f, NULL, OV_WAY_PATH, P(0, 0), P(15, 60));
        ov_arms_join(&f, &s_ways);
        assert(f.n == 1 && f.kind[0] == OV_WAY_ROAD && f.bearing[0] > 20 && f.bearing[0] < 40);
    }
    ov_arms_t g = { 0 };
    s_ways.n = s_ways.n_pts = 0;
    PIECE(&g, "Via Chiusa", OV_WAY_ROAD, P(0, 0), P(0, 15));
    PIECE(&g, NULL, OV_WAY_PATH, P(0, 0), P(15, 60));
    ov_arms_join(&g, &s_ways);
    assert(g.n == 1 && g.kind[0] == OV_WAY_PATH && fabsf(g.bearing[0]) < 1);

    /* a link that comes back past the point does not hide the road; one that goes straight on has its own arm */
    ov_arms_t h = { 0 };
    s_ways.n = s_ways.n_pts = 0;
    PIECE(&h, "Via Nord", OV_WAY_ROAD, P(0, 0), P(0, 15));
    PIECE(&h, "Raccordo", OV_WAY_ROAD, P(3, 0), P(1, 15));
    PIECE(&h, "Via Nord", OV_WAY_ROAD, P(0, 0), P(15, 60));
    ov_arms_join(&h, &s_ways);
    assert(h.n == 1 && fabsf(h.bearing[0]) < 1);
    ov_arms_t k = { 0 };
    s_ways.n = s_ways.n_pts = 0;
    PIECE(&k, "Via Nord", OV_WAY_ROAD, P(0, 0), P(0, 15));
    PIECE(&k, "Via Lunga", OV_WAY_ROAD, P(11, 0, 0), P(0, 15, 60));
    PIECE(&k, "Traversa", OV_WAY_ROAD, P(0, 60), P(15, 15));
    ov_arms_join(&k, &s_ways);
    assert(k.n == 1 && fabsf(k.bearing[0]) < 1);

    ov_arms_t d = { 0 };
    s_ways.n = s_ways.n_pts = 0;
    PIECE(&d, "Via Chiusa", OV_WAY_ROAD, P(0, 0), P(0, 15));      /* a dead end */
    PIECE(&d, "Altra", OV_WAY_ROAD, P(2, 60), P(15, 15));         /* 2 m aside: not joined */
    ov_arms_join(&d, &s_ways);
    assert(d.n == 0);

    /* a small ring around the point is no arm, and must not loop for ever */
    ov_arms_t e = { 0 };
    s_ways.n = s_ways.n_pts = 0;
    PIECE(&e, "Rotonda", OV_WAY_ROAD, P(-10, 0, 10, 0, -10), P(0, 10, 0, -10, 0));
    PIECE(&e, "Anello", OV_WAY_ROAD, P(-14, 0, 14), P(0, 14, 0));
    PIECE(&e, "Anello", OV_WAY_ROAD, P(14, 0, -14), P(0, -14, 0));
    ov_arms_join(&e, &s_ways);
    assert(e.n == 0);

    /* no room left: pieces are dropped, nothing is written outside */
    float le[OV_WAY_PTS + 1], ln[OV_WAY_PTS + 1];
    for (int i = 0; i <= OV_WAY_PTS; i++) le[i] = 0, ln[i] = 15 + (float)i * 0.001f;
    s_ways.n = s_ways.n_pts = 0;
    ov_ways_add(&s_ways, le, ln, OV_WAY_PTS + 1, NULL, OV_WAY_ROAD);
    assert(s_ways.n == 0 && s_ways.n_pts == 0);
    for (int i = 0; i < 2 * OV_WAYS; i++) ov_ways_add(&s_ways, le, ln, 2, NULL, OV_WAY_ROAD);
    assert(s_ways.n == OV_WAYS && s_ways.n_pts == 2 * OV_WAYS);
}

static ov_roads_t s_roads;
/* an arc of a ring around (ce, cn), from bearing a to b */
static void arc(float ce, float cn, float r, float a, float b, int pts)
{
    float e[64], n[64];
    for (int i = 0; i < pts; i++) {
        float t = (a + (b - a) * (float)i / (float)(pts - 1)) * (float)M_PI / 180;
        e[i] = ce + r * sinf(t);
        n[i] = cn + r * cosf(t);
    }
    ov_roads_add(&s_roads, e, n, (size_t)pts, OV_WAY_ROAD);
}
static void clear_roads(void) { s_roads.n = s_roads.n_pts = 0; }
static bool is_ring(float e, float n, float r)
{
    ov_ring_t g;
    return ov_ring_find(&s_roads, &g) && fabsf(g.east - e) < 1 && fabsf(g.north - n) < 1 && fabsf(g.r - r) < 1;
}

/* roundabouts by their shape; the point is where the track enters */
static void rings(void)
{
    ov_ring_t g;
    clear_roads();
    assert(!ov_ring_find(&s_roads, &g));
    for (int r = 6; r <= 55; r += 7) {                   /* whole, small to large */
        clear_roads();
        arc(0, (float)r, (float)r, 0, 360, 24);
        assert(is_ring(0, (float)r, (float)r));
    }
    clear_roads();                                       /* in pieces, some of two points only, with its roads */
    arc(0, 20, 20, 180, 230, 4);
    arc(0, 20, 20, 230, 250, 2);
    arc(0, 20, 20, 360, 250, 6);
    arc(0, 20, 20, 0, 90, 5);
    arc(0, 20, 20, 90, 180, 5);
    ov_roads_add(&s_roads, (float[]){ 0, 0 }, (float[]){ -100, 0 }, 2, OV_WAY_ROAD);
    ov_roads_add(&s_roads, (float[]){ 20, 100 }, (float[]){ 20, 20 }, 2, OV_WAY_ROAD);
    assert(is_ring(0, 20, 20));

    clear_roads();                                       /* a quarter is missing: a bend, not a ring */
    arc(0, 20, 20, 0, 270, 16);
    assert(!ov_ring_find(&s_roads, &g));
    clear_roads();                                       /* only for bikes and walkers */
    ov_roads_add(&s_roads, (float[]){ -10, 0, 10, 0, -10 }, (float[]){ 0, 10, 0, -10, 0 }, 5, OV_WAY_PATH);
    assert(s_roads.n == 0);
    clear_roads();                                       /* a block of 60 x 60 m with cut corners */
    ov_roads_add(&s_roads, (float[]){ -20, 20, 27, 30, 30, 27, 20, -20, -27, -30, -30, -27, -20 },
                 (float[]){ 0, 0, 3, 10, 50, 57, 60, 60, 57, 50, 10, 3, 0 }, 13, OV_WAY_ROAD);
    assert(!ov_ring_find(&s_roads, &g));
    clear_roads();                                       /* a bend, and streets that cross its circle all around */
    arc(0, 40, 40, 150, 210, 6);
    for (int b = 0; b < 360; b += 10) {
        float s = sinf((float)b * (float)M_PI / 180), k = cosf((float)b * (float)M_PI / 180);
        ov_roads_add(&s_roads, (float[]){ 30 * s, 50 * s }, (float[]){ 40 + 30 * k, 40 + 50 * k }, 2, OV_WAY_ROAD);
    }
    assert(!ov_ring_find(&s_roads, &g));
    arc(0, 40, 40, 0, 360, 24);                          /* the same streets into a real ring */
    assert(is_ring(0, 40, 40));
    clear_roads();                                       /* a small ring drawn with six points only */
    arc(0, 9, 9, 0, 360, 7);
    assert(is_ring(0, 9, 9));
    clear_roads();                                       /* too far from the point */
    arc(0, 40, 20, 0, 360, 24);
    assert(!ov_ring_find(&s_roads, &g));

    for (int order = 0; order < 2; order++) {            /* two rings: the one at the point */
        clear_roads();
        if (order) arc(0, 15, 15, 0, 360, 20);
        arc(0, -21, 12, 0, 360, 20);
        if (!order) arc(0, 15, 15, 0, 360, 20);
        assert(is_ring(0, 15, 15));
    }

    for (int order = 0; order < 2; order++) {            /* in the middle of one, another 10 m away */
        clear_roads();
        if (order) arc(0, 0, 20, 0, 360, 24);
        arc(0, 24, 14, 0, 360, 20);
        if (!order) arc(0, 0, 20, 0, 360, 24);
        assert(is_ring(0, 0, 20));
    }

    for (int order = 0; order < 2; order++) {            /* a round block of houses around a ring, on one side or in the middle */
        for (int mid = 0; mid < 2; mid++) {
            float n = mid ? 20 : 45;
            clear_roads();
            if (order) arc(0, 20, 50, 0, 360, 40);
            arc(0, n, 12, 0, 360, 20);
            if (!order) arc(0, 20, 50, 0, 360, 40);
            for (float at_n = n - 22; at_n <= n; at_n += 11) {   /* before it, on its edge, in the middle */
                ov_roads_t *w = &s_roads;
                for (int i = 0; i < w->n_pts; i++) w->north[i] -= at_n;
                assert(is_ring(0, n - at_n, 12));
                for (int i = 0; i < w->n_pts; i++) w->north[i] += at_n;
            }
        }
    }

    clear_roads();                                       /* more roads than fit: the far ones make room */
    for (int i = 0; i < 3 * OV_ROADS; i++) {
        float far = 60 + (float)(i % 70);
        ov_roads_add(&s_roads, (float[]){ far, far }, (float[]){ -5, 5 }, 2, OV_WAY_ROAD);
    }
    arc(0, 15, 15, 0, 360, 20);
    assert(is_ring(0, 15, 15) && s_roads.n <= OV_ROADS);

    float le[OV_ROAD_PTS + 1], ln[OV_ROAD_PTS + 1];      /* no room left: nothing is written outside */
    for (int i = 0; i <= OV_ROAD_PTS; i++) le[i] = 0, ln[i] = (float)i * 0.01f;
    clear_roads();
    ov_roads_add(&s_roads, le, ln, OV_ROAD_PTS + 1, OV_WAY_ROAD);
    assert(s_roads.n == 0 && s_roads.n_pts == 0);
    for (int i = 0; i < 2 * OV_ROADS; i++) ov_roads_add(&s_roads, le, ln, 2, OV_WAY_ROAD);
    assert(s_roads.n == OV_ROADS && s_roads.n_pts == 2 * OV_ROADS);
}

/* a track in metres east / north, 10 pixels a metre */
static int32_t tx[2000], ty[2000];
static float tc[2000];
static size_t tn;
static void to(float e, float n)
{
    tx[tn] = (int32_t)lroundf(e * 10);
    ty[tn] = (int32_t)lroundf(-n * 10);
    tc[tn] = tn ? tc[tn - 1] + hypotf((float)(tx[tn] - tx[tn - 1]), (float)(ty[tn] - ty[tn - 1])) / 10 : 0;
    tn++;
}
/* from the south into a ring of 20 m around (0, 0), out at bearing `out` (counter-clockwise), 100 m on */
static void through(float out)
{
    tn = 0;
    for (int n = -120; n <= -20; n += 10) to(0, (float)n);
    for (float b = 170; b > out; b -= 10) to(20 * sinf(b * (float)M_PI / 180), 20 * cosf(b * (float)M_PI / 180));
    for (int r = 20; r <= 120; r += 10) to((float)r * sinf(out * (float)M_PI / 180), (float)r * cosf(out * (float)M_PI / 180));
}

static void ring_passes(void)
{
    ov_turn_t t;
    float ex;
    clear_roads();
    const ov_ring_t south = { 0, 20, 20 };               /* seen from where the track meets it, 100 m on */
    static const struct { float out, angle; } k[] = { { 90, 90 }, { 45, 45 }, { 0, 0 }, { -90, -90 }, { -150, -150 } };
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) {
        through(k[i].out);
        assert(ov_ring_pass(&s_roads, tx, ty, tc, tn, 100, &south, 10, &t, &ex));
        assert(fabsf(t.at_m - 94) < 2 && fabsf(t.angle - k[i].angle) < 3 && fabsf(remainderf(t.out - k[i].out, 360)) < 3);
        assert(tc[t.index] <= t.at_m && tc[t.index + 1] >= t.at_m);
        assert(fabsf(ex - (106 + (180 - k[i].out) * 20 * (float)M_PI / 180)) < 4);
    }
    /* back the way it came */
    through(-179);
    assert(ov_ring_pass(&s_roads, tx, ty, tc, tn, 100, &south, 10, &t, &ex) && fabsf(t.angle) > 175);
    /* looked for 10 m before the ring, and from inside it: the same */
    through(0);
    assert(ov_ring_pass(&s_roads, tx, ty, tc, tn, 90, &(ov_ring_t){ 0, 30, 20 }, 10, &t, &ex) && fabsf(t.at_m - 94) < 2);
    assert(ov_ring_pass(&s_roads, tx, ty, tc, tn, 100 + 10 * (float)M_PI, &(ov_ring_t){ -20, 0, 20 }, 10, &t, &ex) && fabsf(t.at_m - 94) < 2);

    /* a corner 8 to 22 m after the exit, about where the direction stops being read: the same arrow wherever the search begins */
    for (int c = 340; c <= 480; c++) {
        tn = 0;
        to(0, -120); to(0, (float)c / 10); to(100, (float)c / 10 - 30);
        float lo = 1000, hi = -1000;
        for (int f = 0; f < 20; f++) {
            const float m = 90 + (float)f / 20;
            assert(ov_ring_pass(&s_roads, tx, ty, tc, tn, m, &(ov_ring_t){ 0, 120 - m, 20 }, 10, &t, &ex));
            lo = fminf(lo, t.angle);
            hi = fmaxf(hi, t.angle);
        }
        assert(hi - lo < 5);
    }

    /* a simplified track cuts across the middle */
    tn = 0;
    to(0, -120); to(0, 120); to(0, 200);
    assert(ov_ring_pass(&s_roads, tx, ty, tc, tn, 100, &south, 10, &t, &ex));
    assert(fabsf(t.at_m - 94) < 2 && fabsf(ex - 146) < 2 && fabsf(t.angle) < 1);

    /* the first exit on the right, 4 and 5 m outside the ring all the time */
    for (int wide = 4; wide <= 5; wide++) {
        const float r = 20 + (float)wide;
        tn = 0;
        for (int n = -120; n <= -30; n += 10) to(0, (float)n);
        for (int b = 180; b >= 90; b -= 10) to(r * sinf((float)b * (float)M_PI / 180), r * cosf((float)b * (float)M_PI / 180));
        for (int e = 30; e <= 120; e += 10) to((float)e, 0);
        assert(ov_ring_pass(&s_roads, tx, ty, tc, tn, 90, &(ov_ring_t){ 0, 30, 20 }, 10, &t, &ex) && fabsf(t.angle - 90) < 15);
    }

    /* the same bend, but on a road of its own beside the ring; then with the ring's own roads only */
    for (int own = 0; own < 2; own++) {
        clear_roads();
        arc(0, 30, 20, 0, 360, 24);                      /* seen from 30 m before the centre */
        ov_roads_add(&s_roads, (float[]){ 0, 0 }, (float[]){ -90, 10 }, 2, OV_WAY_ROAD);
        ov_roads_add(&s_roads, (float[]){ 20, 120 }, (float[]){ 30, 30 }, 2, OV_WAY_ROAD);
        if (own) arc(0, 30, 25, 180, 90, 10);
        assert(ov_ring_pass(&s_roads, tx, ty, tc, tn, 90, &(ov_ring_t){ 0, 30, 20 }, 10, &t, &ex) == !own);
    }

    /* a road 5 m outside the ring; a track that starts or ends in it; outside the track */
    tn = 0;
    for (int n = -120; n <= 120; n += 10) to(25, (float)n);
    assert(!ov_ring_pass(&s_roads, tx, ty, tc, tn, 120, &(ov_ring_t){ -25, 0, 20 }, 10, &t, &ex));
    tn = 0;
    for (int n = 0; n <= 120; n += 10) to(0, (float)n);
    assert(!ov_ring_pass(&s_roads, tx, ty, tc, tn, 0, &(ov_ring_t){ 0, 0, 20 }, 10, &t, &ex));
    tn = 0;
    for (int n = -120; n <= 0; n += 10) to(0, (float)n);
    assert(!ov_ring_pass(&s_roads, tx, ty, tc, tn, 100, &south, 10, &t, &ex));
    assert(!ov_ring_pass(&s_roads, tx, ty, tc, tn, 500, &south, 10, &t, &ex));
}

/* one point per 5 m: 100 m north, a corner of 90 degrees right, `gap` m east, 60 degrees left, 100 m on */
static void corners(void)
{
    for (int gap = 15; gap <= 40; gap += 25) {
        int32_t x[60], y[60];
        float cum[60], e = 0, n = 0;
        size_t c = 0;
        for (int m = 0; m <= 200 + gap; m += 5) {
            if (m) {
                const float deg = (m <= 100 ? 0 : m <= 100 + gap ? 90 : 30) * 0.0174533f;
                e += 5 * sinf(deg); n += 5 * cosf(deg);
            }
            x[c] = lrintf(e * 10); y[c] = lrintf(-n * 10); cum[c++] = (float)m;
        }
        float at;
        assert(ov_corner_next(x, y, cum, c, 0, 1000, &at) && at == 100);
        assert(ov_corner_next(x, y, cum, c, 100, 1000, &at) && at == 100 + gap);   /* from_m itself is left out */
        assert(!ov_corner_next(x, y, cum, c, 100 + gap, 1000, &at));                /* nor the end of the corner */
        assert(!ov_corner_next(x, y, cum, c, 0, 95, &at) && !ov_corner_next(x, y, cum, c, 100, 95 + gap, &at));
        assert(!ov_corner_next(x, y, cum, 2, 0, 1000, &at));
    }
}

int main(void)
{
    corners();
    rings();
    ring_passes();
    /* 1 px = 1 m: 200 m north, then east */
    int32_t x[41], y[41];
    float cum[41];
    for (int i = 0; i <= 40; i++) {
        x[i] = i <= 20 ? 0 : (i - 20) * 10;
        y[i] = i <= 20 ? -i * 10 : -200;
        cum[i] = i * 10.0f;
    }
    ov_turn_t t;
    assert(ov_turn_next(x, y, cum, 41, 0, 1000, &t));
    assert(fabsf(t.at_m - 200) < 11 && fabsf(t.angle - 90) < 1 && fabsf(t.out - 90) < 1);
    assert(!ov_turn_next(x, y, cum, 41, 240, 1000, &t));       /* already passed */
    assert(!ov_turn_next(x, y, cum, 41, 0, 150, &t));          /* too far ahead */
    assert(!ov_turn_next(x, y, cum, 2, 0, 1000, &t));

    /* a second turn soon after the first: 100 m north, 40 m east, north again */
    int32_t zx[25], zy[25];
    float zc[25];
    for (int i = 0; i < 25; i++) {
        zx[i] = i <= 10 ? 0 : i <= 14 ? (i - 10) * 10 : 40;
        zy[i] = i <= 10 ? -i * 10 : i <= 14 ? -100 : -100 - (i - 14) * 10;
        zc[i] = i * 10.0f;
    }
    ov_turn_t z1, z2;
    assert(ov_turn_next(zx, zy, zc, 25, 0, 1000, &z1) && fabsf(z1.at_m - 100) < 11 && z1.angle > 45);
    assert(ov_turn_next(zx, zy, zc, 25, z1.at_m + 15, z1.at_m + 100, &z2) && fabsf(z2.at_m - 140) < 11 && z2.angle < -45);
    assert(!ov_turn_same(&z1, &z2));
    /* a wide hairpin: 100 m north, half a circle of 15 m radius to the right, south. What still bends is the same corner */
    int32_t hx[60], hy[60];
    float hc[60];
    for (int k = 0; k < 60; k++) {
        float m = k * 5.0f, a = (m - 100) / 15;
        hx[k] = lrintf(100 * (m <= 100 ? 0 : a < 3.14159f ? 15 - 15 * cosf(a) : 30));   /* 100 px = 1 m */
        hy[k] = lrintf(100 * (m <= 100 ? -m : a < 3.14159f ? -100 - 15 * sinf(a) : -100 + (m - 100 - 47.1f)));
        hc[k] = m;
    }
    assert(ov_turn_next(hx, hy, hc, 60, 0, 1000, &z1) && z1.angle > 90);
    assert(ov_turn_next(hx, hy, hc, 60, z1.at_m + 15, 1000, &z2) && ov_turn_same(&z1, &z2));
    assert(!ov_turn_next(hx, hy, hc, 60, z1.at_m + 30, 1000, &z2));
    /* the rule alone: distance, side, and a "straight on" is never the same corner */
    ov_turn_t f = { .at_m = 100, .angle = 90 }, n = { .at_m = 129, .angle = 50 };
    assert(ov_turn_same(&f, &n));
    n.at_m = 130;
    assert(!ov_turn_same(&f, &n));
    n.at_m = 120, n.angle = -50;
    assert(!ov_turn_same(&f, &n));
    f.angle = 0, n.angle = 50;
    assert(!ov_turn_same(&f, &n));
    f.angle = 90, f.out = 170, n.out = -150;                      /* 40 degrees further, across south */
    assert(ov_turn_same(&f, &n));
    n.out = -140;
    assert(!ov_turn_same(&f, &n));
    /* two right turns 27 m apart: north, east, south */
    int32_t dx[60], dy[60];
    float dc[60];
    for (int k = 0; k < 60; k++) {
        float m = k * 3.0f;
        dx[k] = lrintf(100 * (m <= 90 ? 0 : m <= 117 ? m - 90 : 27));
        dy[k] = lrintf(100 * (m <= 90 ? -m : m <= 117 ? -90 : -90 + m - 117));
        dc[k] = m;
    }
    assert(ov_turn_next(dx, dy, dc, 60, 0, 1000, &z1) && fabsf(z1.at_m - 90) < 4);
    assert(ov_turn_next(dx, dy, dc, 60, z1.at_m + 15, 1000, &z2) && fabsf(z2.at_m - 117) < 4 && !ov_turn_same(&z1, &z2));

    /* a bend: one road coming from the south and leaving east */
    float be[] = { 0, 0, 100 }, bn[] = { -100, 0, 0 };
    ov_arms_t a = { 0 };
    ov_arms_way(&a, be, bn, 3, "Via Curva", OV_WAY_ROAD);
    assert(a.n == 2 && !ov_arms_junction(&a));

    /* a crossing road makes it a junction; its name is given with an English variant */
    float ce[] = { -100, 100 }, cn[] = { 0, 0 };
    memset(&a, 0, sizeof a);
    ov_arms_way(&a, be, bn, 2, "Via Sud", OV_WAY_ROAD);
    ov_arms_way(&a, ce, cn, 2, "Via Roma\ren", OV_WAY_ROAD);
    assert(a.n == 3 && ov_arms_junction(&a));
    assert(!strcmp(ov_arms_name(&a, 90), "Via Roma"));
    assert(!strcmp(ov_arms_name(&a, 0), ""));

    /* a road 50 m away is ignored */
    float fn[] = { 50, 50 };
    ov_arms_way(&a, ce, fn, 2, "Lontana", OV_WAY_ROAD);
    assert(a.n == 3);
    /* straight on, going north: nothing ahead, or a name missing with three roads: silent */
    assert(!ov_arms_straight(&a, 0, 0));
    float ne[] = { 0, 0 }, nn[] = { 0, 100 };
    ov_arms_way(&a, ne, nn, 2, "Via Nord", OV_WAY_ROAD);
    assert(a.n == 4 && ov_arms_straight(&a, 0, 0));     /* the road changes its name */
    /* same name before and after: silent, even with four roads */
    ov_arms_t b = { 0 };
    float se[] = { 0, 0 }, sn[] = { -100, 0 };
    ov_arms_way(&b, se, sn, 2, "Via Dritta", OV_WAY_ROAD);
    ov_arms_way(&b, ne, nn, 2, "Via Dritta", OV_WAY_ROAD);
    ov_arms_way(&b, ce, cn, 2, "Via Laterale", OV_WAY_ROAD);
    assert(b.n == 4 && !ov_arms_straight(&b, 0, 0));
    /* a name missing: three roads silent, four announce */
    ov_arms_t c = { 0 };
    ov_arms_way(&c, se, sn, 2, "Via Dritta", OV_WAY_ROAD);
    ov_arms_way(&c, ne, nn, 2, NULL, OV_WAY_ROAD);
    ov_arms_way(&c, ce, cn, 2, "Via Laterale", OV_WAY_ROAD);
    assert(c.n == 4 && ov_arms_straight(&c, 0, 0));
    ov_arms_t d = { 0 };
    ov_arms_way(&d, se, sn, 2, "Via Dritta", OV_WAY_ROAD);
    ov_arms_way(&d, ne, nn, 2, NULL, OV_WAY_ROAD);
    assert(d.n == 2 && !ov_arms_straight(&d, 0, 0));
    /* a road that changes its name where a cycle path or a track crosses it: no junction; riding on the track, it is one */
    assert(ov_way_kind("highway=track", false) == OV_WAY_PATH && ov_way_kind("highway=cycleway", false) == OV_WAY_PATH);
    assert(ov_way_kind("highway=steps", false) == OV_WAY_FOOT && ov_way_kind("highway=footway", false) == OV_WAY_FOOT);
    assert(ov_way_kind("highway=residential", false) == OV_WAY_ROAD && ov_way_kind("surface=path", false) == OV_WAY_ROAD);
    /* a footway open to bikes is a path */
    assert(ov_way_kind("highway=footway", true) == OV_WAY_PATH && ov_way_kind("highway=residential", true) == OV_WAY_ROAD);
    assert(ov_way_bikes("bicycle=designated") && ov_way_bikes("bicycle=yes") && !ov_way_bikes("bicycle=no") && !ov_way_bikes("oneway:bicycle=yes"));
    ov_arms_t e = { 0 };
    ov_arms_way(&e, se, sn, 2, "Via Prima", OV_WAY_ROAD);
    ov_arms_way(&e, ne, nn, 2, "Via Dopo", OV_WAY_ROAD);
    ov_arms_way(&e, ce, cn, 2, NULL, OV_WAY_PATH);
    assert(e.n == 4 && ov_arms_junction(&e) && !ov_arms_straight(&e, 0, 0));
    assert(ov_arms_straight(&e, 90, 90));
    ov_arms_way(&e, ce, cn, 2, "Via Laterale", OV_WAY_ROAD);           /* a road there too */
    assert(e.n == 4 && ov_arms_straight(&e, 0, 0));
    /* the road of arrival is not seen, only the pavement beside it: silent, whatever the side roads */
    ov_arms_t g = { 0 };
    ov_arms_way(&g, ne, nn, 2, "Via Dopo", OV_WAY_ROAD);
    ov_arms_way(&g, ce, cn, 2, NULL, OV_WAY_ROAD);
    assert(g.n == 3 && !ov_arms_straight(&g, 0, 0));
    ov_arms_way(&g, se, sn, 2, NULL, OV_WAY_FOOT);
    assert(g.n == 4 && !ov_arms_straight(&g, 0, 0));
    ov_arms_way(&g, se, sn, 2, "Via Prima", OV_WAY_ROAD);        /* the road, seen after its pavement */
    assert(g.n == 4 && g.kind[3] == OV_WAY_ROAD && ov_arms_straight(&g, 0, 0));
    /* eight directions taken by footways: a road takes the place of one, one more footway does not */
    ov_arms_t h = { 0 };
    for (int i = 0; i < OV_ARMS + 1; i++) {
        float b = (float)i * 40, he[] = { 0, 100 * sinf(b / 57.29578f) }, hn[] = { 0, 100 * cosf(b / 57.29578f) };
        ov_arms_way(&h, he, hn, 2, i == OV_ARMS ? "Via Nuova" : NULL, OV_WAY_FOOT);
        if (i == OV_ARMS) {
            assert(h.n == OV_ARMS && !strcmp(ov_arms_name(&h, b), ""));
            ov_arms_way(&h, he, hn, 2, "Via Nuova", OV_WAY_ROAD);
            assert(h.n == OV_ARMS && !strcmp(ov_arms_name(&h, b), "Via Nuova"));
        }
    }
    joined_roads();
    ov_turn_t st;
    float qx, qy;
    assert(ov_turn_at(x, y, cum, 41, 105, &st, &qx, &qy) && st.index == 10 && fabsf(st.angle) < 1 && fabsf(st.out) < 1);
    assert(fabsf(qx) < 0.5f && fabsf(qy + 105) < 0.5f);          /* between two points */
    assert(ov_turn_at(x, y, cum, 41, 200, &st, &qx, &qy) && fabsf(st.angle - 90) < 1);
    assert(!ov_turn_at(x, y, cum, 41, -1, &st, &qx, &qy) && !ov_turn_at(x, y, cum, 41, 401, &st, &qx, &qy));
    assert(!ov_turn_at(x, y, cum, 2, 5, &st, &qx, &qy));
    /* words of the rejoin card: 45 keep, 90 turn, 135 hairpin, 180 turn around; sign = side */
    assert(!strcmp(ov_turn_text(45), "Tieni la destra") && !strcmp(ov_turn_text(-45), "Tieni la sinistra"));
    assert(!strcmp(ov_turn_text(90), "Svolta a destra") && !strcmp(ov_turn_text(-90), "Svolta a sinistra"));
    assert(!strcmp(ov_turn_text(135), "Tornante a destra") && !strcmp(ov_turn_text(-135), "Tornante a sinistra"));
    assert(!strcmp(ov_turn_text(180), "Torna indietro") && !strcmp(ov_turn_text(-180), "Torna indietro"));
    assert(!strcmp(ov_turn_text(67), "Tieni la destra") && !strcmp(ov_turn_text(68), "Svolta a destra"));
    assert(!strcmp(ov_turn_text(-112), "Svolta a sinistra") && !strcmp(ov_turn_text(-113), "Tornante a sinistra"));
    assert(!strcmp(ov_turn_text(157), "Tornante a destra") && !strcmp(ov_turn_text(158), "Torna indietro"));
    assert(!strcmp(ov_turn_text(0), "Tieni la destra"));
    /* announced in sight and at 50 m; a turn that becomes the next one within 200 m is announced too, within 100 m once */
    ov_announce_t an = { 0 };
    assert(!ov_announce_step(&an, false, 1000, 250, 100, 50));
    assert(ov_announce_step(&an, true, 1000, 198, 100, 50) && !an.near);
    assert(!ov_announce_step(&an, true, 1000, 90, 100, 50) && !an.near);      /* the same turn, closer: nothing at 100 m */
    assert(ov_announce_step(&an, true, 1000, 50, 100, 50) && an.near);
    assert(!ov_announce_step(&an, true, 1000, 0, 100, 50) && an.near);
    assert(ov_announce_step(&an, true, 1150, 139, 100, 50) && !an.near);      /* the next one, 150 m further on */
    assert(!ov_announce_step(&an, true, 1150, 60, 100, 50));
    assert(ov_announce_step(&an, true, 1150, 49, 100, 50) && an.near);
    assert(ov_announce_step(&an, true, 1210, 49, 100, 50) && an.near);        /* 60 m further on: at once, though both are near */
    assert(ov_announce_step(&an, true, 1300, 80, 100, 50) && an.near);        /* one tone, and the card stays */
    assert(!ov_announce_step(&an, true, 1300, 49, 100, 50) && an.near);
    assert(!ov_announce_step(&an, true, 1308, 57, 100, 50) && an.near);       /* the same one, found again a little off */
    assert(!ov_announce_step(&an, false, 0, 0, 100, 50));
    assert(ov_announce_step(&an, true, 1300, 180, 100, 50) && !an.near);      /* lost and found again */
    /* card closed by a tap: hidden for that turn, back at 50 m if closed further away */
    ov_dismiss_t dm = { false, 0, 0 };
    assert(!ov_dismiss_step(&dm, true, 1000, 190, 230, 50));
    ov_dismiss_tap(&dm);
    assert(ov_dismiss_step(&dm, true, 1000, 150, 230, 50));
    assert(ov_dismiss_step(&dm, true, 1000, 52, 230, 50));
    assert(!ov_dismiss_step(&dm, true, 1000, 48, 230, 50));            /* near the turn: shown again */
    ov_dismiss_tap(&dm);
    assert(ov_dismiss_step(&dm, true, 1000, 30, 230, 50));             /* closed at 50 m or less: stays hidden */
    assert(ov_dismiss_step(&dm, true, 1000, 10, 230, 50));
    assert(!ov_dismiss_step(&dm, true, 1000, 180, 230, 50));           /* jump up: another turn */
    ov_dismiss_tap(&dm);
    assert(ov_dismiss_step(&dm, true, 1000, 185, 230, 50));            /* GPS noise: still hidden */
    assert(!ov_dismiss_step(&dm, false, 0, 0, 230, 50));            /* no turn: forgotten */
    assert(!ov_dismiss_step(&dm, true, 1000, 150, 230, 50));
    assert(!ov_dismiss_step(&dm, true, 1000, 40, 230, 50));
    ov_dismiss_tap(&dm);
    assert(ov_dismiss_step(&dm, true, 1000, 5, 230, 50));
    assert(!ov_dismiss_step(&dm, true, 1028, 18, 230, 50));      /* 28 m further on: another turn, though the distance rose by 13 m only */
    ov_dismiss_tap(&dm);
    assert(ov_dismiss_step(&dm, true, 1030, 20, 230, 50));       /* the same one, found again a little off */
    ov_dismiss_tap(&dm);
    assert(!ov_dismiss_step(&dm, true, 1110, 80, 230, 200));     /* the next one, 80 m away: announced once */
    ov_dismiss_tap(&dm);
    assert(ov_dismiss_step(&dm, true, 1110, 52, 230, 200));
    assert(ov_dismiss_step(&dm, true, 1110, 48, 230, 200));      /* it stays closed at 50 m */
    puts("turns: ok");
    return 0;
}
