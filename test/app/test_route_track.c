/* Host test of route_track() in app/main/route.c: which stretch of the route the rider is on, where the route uses a
 * road twice. Made-up routes and rides, one fix a second. SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/semphr.h"
#include "../../app/main/route.c"   /* its search is compared below */
#include "esp_timer.h"

static const char *s_dir;
extern FILE *__real_fopen(const char *, const char *);
FILE *__wrap_fopen(const char *p, const char *m)
{
    char b[512];
    const char *s = strrchr(p, '/');
    snprintf(b, sizeof b, "%s/%s", s_dir, s ? s + 1 : p);
    return __real_fopen(b, m);
}
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (SemaphoreHandle_t)1; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t t) { return 1; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t s) { return 1; }

typedef struct { double e, n; } pt_t;   /* metres east and north of a corner */
#define LAT0 45.70
#define LON0 9.66
static double lat_of(pt_t p) { return LAT0 + p.n / 111195; }
static double lon_of(pt_t p) { return LON0 + p.e / (111195 * cos(LAT0 * M_PI / 180)); }

/* the route: the corners joined by straight lines, a point every `step` metres */
static void load(const pt_t *c, int n, double step)
{
    char b[512];
    snprintf(b, sizeof b, "%s/t.gpx", s_dir);
    FILE *f = __real_fopen(b, "w");
    assert(f);
    fputs("<gpx version=\"1.1\"><trk><trkseg>\n", f);
    for (int i = 0; i + 1 < n; i++) {
        double len = hypot(c[i + 1].e - c[i].e, c[i + 1].n - c[i].n);
        int k = (int)ceil(len / step);
        for (int j = i ? 1 : 0; j <= k; j++) {
            pt_t p = { c[i].e + (c[i + 1].e - c[i].e) * j / k, c[i].n + (c[i + 1].n - c[i].n) * j / k };
            fprintf(f, "<trkpt lat=\"%.7f\" lon=\"%.7f\"/>\n", lat_of(p), lon_of(p));
        }
    }
    fputs("</trkseg></trk></gpx>\n", f);
    fclose(f);
    assert(route_load("t.gpx", false) == 0);
}

static double noise(double m) { return m * (2.0 * rand() / RAND_MAX - 1); }
static float s_off;
static float fix(pt_t p, double course, double kmh, double jitter)
{
    pt_t q = { p.e + noise(jitter), p.n + noise(jitter) };
    sim_clock_advance_ms(1000);
    route_track(lat_of(q), lon_of(q), (float)fmod(course + 360, 360), (float)kmh);
    float left;
    assert(route_remaining(&left, &s_off));
    return route_length_m() - left;
}

/* Rides the corners at 6 m/s. want(ridden metres) is the place on the route, below zero: not checked there. */
static int s_bad;
static float ride(const char *what, const pt_t *c, int n, double jitter, double (*want)(double), double tol)
{
    const double v = 6;
    double done = 0, worst = 0, at = 0;
    float along = 0;
    int bad = 0;
    for (int i = 0; i + 1 < n; i++) {
        double de = c[i + 1].e - c[i].e, dn = c[i + 1].n - c[i].n, len = hypot(de, dn);
        double course = atan2(de, dn) * 180 / M_PI;
        for (double d = 0; d < len; d += v) {
            along = fix((pt_t){ c[i].e + de * d / len, c[i].n + dn * d / len }, course + noise(10), v * 3.6, jitter);
            double w = want(done + d), err = fabs(along - w);
            if (w < 0) continue;
            if (err > tol) bad++;
            if (err > worst) { worst = err; at = done + d; }
        }
        done += len;
    }
    printf("%-34s %s  worst %4.0f m at %5.0f m\n", what, bad ? "WRONG" : "ok   ", worst, at);
    s_bad += bad != 0;
    return along;
}
static void expect(const char *what, bool ok)
{
    printf("%-34s %s\n", what, ok ? "ok" : "WRONG");
    s_bad += !ok;
}

static double same(double d) { return d; }
static double skipped(double d) { return d < 850 ? d : d < 1400 ? -1 : 3304 + (d - 1300); }     /* 100 m to notice the return leg */
static double backwards(double d) { return d < 100 ? -1 : 3000 - d; }
static double early_turn(double d) { return d < 1000 ? d : d < 1060 ? -1 : 3000 + (d - 1000); }

/* The search passes over the points that are too far to win: the same cost as every segment by itself. */
static void search_like_the_plain_one(void)
{
    static pt_t c[400];
    double h = 0;
    for (int i = 1; i < 400; i++) {                      /* 100 km that wind and cross themselves */
        h += noise(1.2);
        c[i] = (pt_t){ c[i - 1].e + 250 * sin(h), c[i - 1].n + 250 * cos(h) };
    }
    int bad = 0;
    for (int step = 12; step <= 48; step *= 4) {
        load(c, 400, step);
        float m_per_px = (float)(156543.03392 * cos(LAT0 * M_PI / 180) / (1 << 20));
        for (int k = 0; k < 1500; k++) {
            static const int off_m[] = { 15, 400, 5000 };
            size_t at = rand() % (s_n - 1), last = k % 2 ? at : rand() % (s_n - 1);   /* near the last place, anywhere */
            int32_t qx = s_x[at] + (int32_t)(noise(off_m[k % 3]) / m_per_px), qy = s_y[at] + (int32_t)(noise(off_m[k % 3]) / m_per_px);
            float course = k % 5 ? rand() % 360 : -1, least = INFINITY;
            s_prog.along_m = s_cum[last];
            for (size_t i = 0; i + 1 < s_n; i++) {
                s_prog.seg = i;
                least = fminf(least, best_match(qx, qy, m_per_px, i, i + 1, course, JUMP_FREE_M, JUMP_LOST_M).cost);
            }
            s_prog.seg = last;
            bad += fabsf(best_match(qx, qy, m_per_px, 0, s_n - 1, course, JUMP_FREE_M, JUMP_LOST_M).cost - least) > 0.01f;
        }
    }
    expect("search with steps, as the plain one", !bad);
}

/* route_backwards(): fixes from `from` to `to` east on the road at `north`, 6 m each; how many say backwards. */
static int told(double from, double to, double north, double jitter)
{
    int n = 0;
    double way = to > from ? 6 : -6;
    for (double e = from; way > 0 ? e < to : e > to; e += way) {
        fix((pt_t){ e, north }, (way > 0 ? 90 : 270) + noise(10), 21.6, jitter);
        n += route_backwards();
    }
    return n;
}

/* A loop with its first 200 m on the road of its last 200 m. Almost all of it is ridden; then a road closed at 4600 m, and home
 * along the way out, ridden the other way: what is done is not forgotten, and the end is the end. */
static void home_on_the_way_out(void)
{
    static const pt_t loop[] = { { 0, 0 }, { 200, 0 }, { 1000, 0 }, { 1000, 1000 }, { 200, 1000 }, { 200, 500 }, { -300, 500 }, { -300, 100 },
                                 { 200, 100 }, { 200, 0 }, { 0, 0 } };
    static const pt_t first[] = { { 0, 0 }, { 200, 0 }, { 1000, 0 }, { 1000, 1000 }, { 200, 1000 }, { 200, 700 } };
    load(loop, 11, 20);
    route_ride_start();
    float a = ride("home on the way out: the loop", first, 6, 3, same, 60);
    expect("  3100 m done", fabsf(a - 3100) < 20 && !route_behind());
    /* across the fields to the road of the way out: off the route the place is never one ridden long ago */
    bool ahead = true;
    float left, far = 0;                                     /* the furthest the rider is told to be */
    for (double e = 200; e < 700; e += 6) { ahead &= fix((pt_t){ e, 700 }, 90, 21.6, 3) > 2700; route_left(&left, NULL); far = fmaxf(far, route_length_m() - left); }
    for (double n = 700; n > 30; n -= 6) { ahead &= fix((pt_t){ 700, n }, 180, 21.6, 3) > 2700; route_left(&left, NULL); far = fmaxf(far, route_length_m() - left); }
    expect("  off the route: what is left does not jump to the end", far > 3000 && far < 4500);
    expect("  off the route: not back at the start", ahead && !route_behind());
    int behind = 0, back = 0, fixes = 0;
    for (double e = 700; e > 230; e -= 6, fixes++) { a = fix((pt_t){ e, 0 }, 270 + noise(10), 21.6, 3); behind += route_behind(); back += route_backwards(); }
    expect("  what is left: from the last place followed", route_left(&left, NULL) && fabsf(route_length_m() - left - 3100) < 20);
    expect("  on the way out: behind, and backwards", behind >= fixes - 2 && back >= fixes - 4);
    for (double e = 230; e > 0; e -= 6) a = fix((pt_t){ e, 0 }, 270, 21.6, 3);
    expect("  the end is the end", a > route_length_m() - 30 && !route_behind());

    /* a stretch of the way out only crossed changes nothing; ridden the right way it counts again */
    load(loop, 11, 20);
    route_ride_start();
    ride("the loop again", first, 6, 3, same, 60);
    for (double e = 200; e < 700; e += 6) fix((pt_t){ e, 700 }, 90, 21.6, 3);
    for (double n = 700; n > -300; n -= 6) fix((pt_t){ 700, n }, 180, 21.6, 3);
    a = fix((pt_t){ 700, -300 }, 180, 21.6, 0);
    expect("  the way out crossed: still ahead", a > 2700 && !route_behind());
    for (double e = 400; e < 700; e += 6) a = fix((pt_t){ e, 0 }, 90, 21.6, 3);
    expect("  ridden again the right way", fabsf(a - 694) < 20 && !route_behind() && !route_backwards());
}

/* The way out crossed at a slant, off the route: for a few fixes it goes almost the way of the rider. Not ridden again, so what is
 * done stays done. Followed for longer, it is. */
static void crossed_at_a_slant(void)
{
    static const pt_t loop[] = { { 0, 0 }, { 200, 0 }, { 1000, 0 }, { 1000, 1000 }, { 200, 1000 }, { 200, 500 }, { -300, 500 }, { -300, 100 },
                                 { 200, 100 }, { 200, 0 }, { 0, 0 } };
    static const pt_t first[] = { { 0, 0 }, { 200, 0 }, { 1000, 0 }, { 1000, 1000 }, { 200, 1000 }, { 200, 700 } };
    for (int deg = 20; deg <= 90; deg += 10) {
        load(loop, 11, 20);
        route_ride_start();
        ride("the loop, then across", first, 6, 3, same, 60);
        for (double e = 200; e < 600; e += 6) fix((pt_t){ e, 700 }, 90, 21.6, 3);
        const double de = cos(deg * M_PI / 180), dn = -sin(deg * M_PI / 180);
        bool told_ahead = true;
        float a = 0;
        for (double s = -300; s < 300; s += 6) {
            a = fix((pt_t){ 600 + s * de, s * dn }, 90 + deg, 21.6, 1);
            told_ahead &= a > 2700 || route_behind();
            float left;
            told_ahead &= route_left(&left, NULL) && route_length_m() - left > 2700;   /* what the rider reads never goes back */
        }
        printf("  at %d degrees\n", deg);
        expect("  still ahead", a > 2700 && told_ahead && !route_behind());
    }

    /* a stretch still to ride, crossed at a slant at the beginning: what is between is not done */
    static const pt_t begin[] = { { 0, 0 }, { 200, 0 }, { 700, 0 } };
    load(loop, 11, 20);
    route_ride_start();
    float b = ride("the beginning, then across the far side", begin, 3, 3, same, 60);
    for (double n = 0; n < 900; n += 6) fix((pt_t){ 700, n }, 0, 21.6, 3);
    for (double s = 0; s < 280; s += 6) fix((pt_t){ 700 - s * 0.82, 900 + s * 0.57 }, 305, 21.6, 1);
    for (double e = 470; e < 940; e += 6) fix((pt_t){ e, 1060 + (e - 470) * 0.2 }, 90, 21.6, 1);
    for (double n = 1160; n > 600; n -= 6) fix((pt_t){ 940 + (1160 - n) * 0.107, n }, 174, 21.6, 1);
    for (double e = 1000; e < 1060; e += 6) fix((pt_t){ e, 600 }, 90, 21.6, 1);
    bool shown = true;
    for (double n = 600; n < 900; n += 6) { b = fix((pt_t){ 1000, n }, 0, 21.6, 3); shown &= !route_behind(); }
    expect("  what is before it is still to ride", shown && fabsf(b - 1894) < 20);

    /* two laps in one route: after a way round during the second the place is on the second, not on the first */
    static const pt_t laps[] = { { 0, 0 }, { 1500, 0 }, { 1500, 1500 }, { 0, 1500 }, { 0, 0 }, { 1500, 0 }, { 1500, 1500 }, { 0, 1500 }, { 0, 0 } };
    static const pt_t some[] = { { 0, 0 }, { 1500, 0 }, { 1500, 1500 }, { 0, 1500 }, { 0, 0 }, { 700, 0 } };
    load(laps, 9, 20);
    route_ride_start();
    float a = ride("two laps, a way round in the second", some, 6, 3, same, 60);
    expect("  6700 m done", fabsf(a - 6700) < 20);
    for (double n = 0; n < 700; n += 6) fix((pt_t){ 700, n }, 0, 21.6, 3);
    for (double e = 700; e < 1500; e += 6) fix((pt_t){ e, 700 }, 90, 21.6, 3);
    for (double n = 700; n < 1000; n += 6) a = fix((pt_t){ 1500, n }, 0, 21.6, 3);
    expect("  on the second lap", fabsf(a - 8500) < 20 && !route_behind());
}

/* Streets with a corner every `block` metres, the course two fixes late as from a real receiver. Ridden, left, and ridden again from
 * the start: the corners do not keep it from counting as ridden again. */
static void ridden_again_round_corners(void)
{
    for (int block = 50; block <= 100; block += 25) {
        pt_t c[42] = { { 0, 0 } };
        int n = 1;
        for (int i = 0; i < 40; i++, n++) c[n] = (pt_t){ c[n - 1].e + (i % 2 ? 0 : block), c[n - 1].n + (i % 2 ? block : 0) };
        const pt_t top = c[n - 1];
        load(c, n, 10);
        route_ride_start();
        ride("corners", c, n, 3, same, 60);
        for (double s = 0; s < 600; s += 6) fix((pt_t){ top.e, top.n + s }, 0, 21.6, 3);
        for (double s = -600; s < 0; s += 6) fix((pt_t){ s, 0 }, 90, 21.6, 3);
        double behind_m = 0;
        float now = 90, before = 90;                          /* the last two directions */
        for (double s = 0; s < 600; s += 4.2) {               /* 15 km/h */
            const int k = (int)(s / block);
            fix((pt_t){ c[k].e + (k % 2 ? 0 : s - k * block), c[k].n + (k % 2 ? s - k * block : 0) }, before, 15, 3);
            before = now;
            now = k % 2 ? 0 : 90;
            if (route_behind()) behind_m = s;
        }
        printf("  a corner every %d m: behind for %.0f m\n", block, behind_m);
        expect("  ridden again", behind_m > 110 && behind_m < 180);
    }
}

/* A path beside the route, 80 m from it: off the route, but what is left goes on. */
static void beside_the_route(void)
{
    static const pt_t line[] = { { 0, 0 }, { 5000, 0 } }, first[] = { { 0, 0 }, { 1000, 0 } };
    load(line, 2, 20);
    route_ride_start();
    ride("a path beside the route", first, 2, 3, same, 60);
    bool goes_on = true;
    for (double e = 1000; e < 4000; e += 6) {
        float left;
        fix((pt_t){ e, 80 }, 90, 21.6, 3);
        goes_on &= route_left(&left, NULL) && fabsf(5000 - (float)e - left) < 30;
    }
    expect("  what is left goes on", goes_on);
}

static void the_other_way(void)
{
    static const pt_t line[] = { { 0, 0 }, { 3000, 0 } }, oab[] = { { 0, 0 }, { 2000, 0 }, { 2000, 4 }, { 0, 4 } };
    int n;
    load(line, 2, 20);
    expect("backwards: not on the way out", !told(0, 1500, 0, 5));
    n = told(1500, 900, 0, 5);                           /* 100 fixes, the first 9 or a few more do not tell */
    expect("  turned round: told after 10 fixes", n >= 85 && n <= 91);
    int standing = 0;
    for (int i = 0; i < 60; i++) { fix((pt_t){ 900, 0 }, rand() % 360, 1, 5); standing += route_backwards(); }
    expect("  a stop: still told", standing == 60);
    n = told(900, 1500, 0, 5);
    expect("  the right way: over after 3 fixes", n >= 2 && n <= 6);
    /* 35 m beside the route, a cycle path: still told the wrong way, over the right way */
    told(1500, 1300, 0, 5);
    n = told(1300, 1000, 35, 5);
    expect("  beside the route: still told", n == 50);
    n = told(1000, 1300, 35, 5);
    expect("  beside it, the right way: over", n >= 2 && n <= 6);
    told(1500, 1300, 0, 5);
    bool before = route_backwards();
    fix((pt_t){ 1300, 200 }, 0, 21.6, 0);
    expect("  off the route: over", before && !route_backwards());
    told(1300, 1100, 0, 5);
    before = route_backwards();
    route_ride_start();
    expect("  a new ride: over", before && !route_backwards());
    told(1100, 900, 0, 5);
    before = route_backwards();
    load(line, 2, 20);
    bool loaded = route_backwards();
    fix((pt_t){ 900, 0 }, 270, 21.6, 0);
    expect("  a new route: over", before && !loaded && !route_backwards());

    /* a road used twice has a stretch that goes the right way */
    load(oab, 4, 20);
    n = told(0, 2000, 0, 5) + told(2000, 0, 4, 5);
    expect("  out and back: never told", !n);
    load(oab, 4, 20);
    n = told(0, 1000, 0, 5) + told(1000, 0, 0, 5);
    expect("  turned round early: never told", !n);
    /* bad GPS, the right way */
    load(line, 2, 20);
    expect("  bad GPS: never told", !told(0, 3000, 0, 25));
    /* hairpins 80 m long, 15 m apart */
    pt_t zig[17];
    for (int i = 0; i < 17; i++) zig[i] = (pt_t){ (i + 1) / 2 % 2 ? 80 : 0, i / 2 * 15 };
    load(zig, 17, 10);
    n = 0;
    for (int i = 0; i + 1 < 17; i++) {
        double de = zig[i + 1].e - zig[i].e, dn = zig[i + 1].n - zig[i].n, len = hypot(de, dn);
        for (double d = 0; d < len; d += 3) {
            fix((pt_t){ zig[i].e + de * d / len, zig[i].n + dn * d / len }, atan2(de, dn) * 180 / M_PI, 10.8, 8);
            n += route_backwards();
        }
    }
    expect("  hairpins, slow, bad GPS: never told", !n);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    s_dir = argv[1];
    srand(1);
    float a;

    /* out and back on one road, the return 4 m to the side, as tracks are */
    static const pt_t oab[] = { { 0, 0 }, { 2000, 0 }, { 2000, 4 }, { 0, 4 } };
    for (int dense = 0; dense < 2; dense++) {
        load(oab, 4, dense ? 3 : 20);
        a = ride(dense ? "out and back, dense points" : "out and back", oab, 4, 5, same, 60);
        expect("  the end is the end", a > route_length_m() - 40);
    }
    load(oab, 4, 20);
    ride("out and back, bad GPS", oab, 4, 25, same, 90);
    /* turning round before the far end: the rest of the way out is skipped */
    static const pt_t early[] = { { 0, 0 }, { 1000, 0 }, { 0, 0 } };
    load(oab, 4, 20);
    ride("turned round early", early, 3, 5, early_turn, 60);
    /* leaves at 800 m, comes back on the road at 700 m riding home */
    static const pt_t skip[] = { { 0, 0 }, { 800, 0 }, { 800, 200 }, { 700, 200 }, { 700, 0 }, { 0, 0 } };
    load(oab, 4, 20);
    a = ride("skip, home on the return leg", skip, 6, 5, skipped, 60);
    expect("  the end is the end", a > route_length_m() - 40);

    /* leaving the road, the way back is as near as the way out: the place stays; many times, the noise decides */
    int moved = 0;
    for (int k = 0; k < 50; k++) {
        load(oab, 4, 20);
        for (double e = 0; e < 800; e += 20) fix((pt_t){ e, 0 }, 90 + noise(10), 72, 5);
        for (double n = 0; n < 300; n += 6) moved += fabs(fix((pt_t){ 800, n }, noise(20), 21.6, 5) - 800) > 60;
    }
    expect("leaving the road, the place stays", !moved);

    /* the route crosses itself */
    static const pt_t eight[] = { { 0, 0 }, { 1000, 0 }, { 1000, 500 }, { 500, 500 }, { 500, -500 }, { 0, -500 } };
    load(eight, 6, 20);
    ride("route crossing itself", eight, 6, 10, same, 60);

    /* a loop that ends where it starts, both on the same road: the last point is nearer to the first fix */
    static const pt_t loop[] = { { 0, 3 }, { 600, 3 }, { 600, 600 }, { -300, 600 }, { -300, 0 }, { 0, 0 } };
    load(loop, 6, 20);
    a = 0;
    for (int i = 0; i < 20; i++) { a = fix((pt_t){ 0, 0 }, 0, 0, 3); if (a > 60) break; }
    expect("loop, standing at the start", a <= 60);
    a = ride("loop", loop, 6, 5, same, 60);
    expect("  the end is the end", a > route_length_m() - 40);

    /* the same loop again with a new ride: at its start from the first moment */
    route_ride_start();
    float left;
    expect("loop, a second ride", route_remaining(&left, &s_off) && left == route_length_m());
    ride("  the first 300 m", (pt_t[]){ { 0, 3 }, { 300, 3 } }, 2, 5, same, 30);

    /* a ride that starts on the last stretch, 25 m before the end; also with no fix before it */
    static const pt_t square[] = { { 0, 0 }, { 0, 1000 }, { 1000, 1000 }, { 1000, 0 }, { 0, 0 } };
    for (int first = 0; first < 2; first++) {
        load(square, 5, 20);
        if (!first) fix((pt_t){ 25, 0 }, 0, 0, 0);
        route_ride_start();
        a = 0;
        for (int i = 0; i < 5; i++) a = fmaxf(a, fix((pt_t){ 25, 0 }, 0, 0, 3));
        for (double e = 25; e > 0; e -= 6) a = fmaxf(a, fix((pt_t){ e, 0 }, 270, 21, 3));
        for (double n = 0; n < 200; n += 6) { float at = fix((pt_t){ 0, n }, 0, 21, 3); if (fabs(at - n) > 15) a = 1e9f; }
        expect(first ? "start near the end, no fix before" : "start near the end of the loop", a < 15);
    }
    /* a ride that starts far from the start keeps the place: home on the return leg after a stop */
    load(oab, 4, 20);
    ride("way out and turn", oab, 3, 0, same, 60);
    for (double e = 1998; e > 1000; e -= 6) a = fix((pt_t){ e, 4 }, 270, 21, 0);
    route_ride_start();
    expect("  a new ride there", fabsf(fix((pt_t){ 1000, 4 }, 0, 0, 0) - a) < 15);
    /* a new ride without a position, the first one far from the start */
    load(oab, 4, 20);
    route_ride_start();
    expect("  the first fix far away", fabsf(fix((pt_t){ 1000, 0 }, 90, 21, 0) - 1000) < 15);
    /* a route loaded in a ride, on the last stretch of the loop */
    route_ride_start();
    load(square, 5, 20);
    a = 0;
    for (double e = 25; e > 0; e -= 6) a = fmaxf(a, fix((pt_t){ e, 0 }, 270, 21, 3));
    for (double n = 0; n < 100; n += 6) a = fmaxf(a, fabsf(fix((pt_t){ 0, n }, 0, 21, 3) - n));
    expect("loop, loaded during the ride", a < 15);
    /* out and back finished, then out again: another lap */
    static const pt_t back[] = { { 0, 0 }, { 1000, 0 }, { 0, 0 } };
    load(back, 3, 20);
    a = ride("there and back", back, 3, 2, same, 60);
    expect("  the end is the end", a > 1960);
    for (double e = 0; e < 60; e += 6) a = fix((pt_t){ e, 0 }, 90, 21, 2);
    expect("  out again: another lap", fabsf(a - 54) < 15);
    /* a loop ridden twice in one ride: the end first, then the start again soon after it */
    load(square, 5, 20);
    ride("one lap", square, 5, 5, same, 60);
    a = fix((pt_t){ 0, 0 }, 270, 21, 0);
    expect("  the end is the end", a > 3990);
    for (int i = 0; i < 20; i++) a = fix((pt_t){ 0, 0 }, rand() % 360, 1, 4);
    expect("  also standing there", a > 3990);
    int late = 0;
    for (double n = 0; n < 300; n += 6) if (fabs(fix((pt_t){ 0, n }, 0, 21, 2) - n) > 15) late++;
    expect("  the second lap within 30 m", late <= 5);
    /* a small loop: a ride that starts on a stretch in the middle, 40 m from the start */
    static const pt_t small[] = { { 0, 0 }, { 0, 200 }, { 40, 200 }, { 40, -200 }, { 0, -200 }, { 0, 0 } };
    load(small, 6, 20);
    route_ride_start();
    a = 0;
    for (double n = 30; n > -30; n -= 6) a = fix((pt_t){ 40, n }, 180, 21, 2);
    expect("small loop, from the middle", fabsf(a - 464) < 15);

    /* starts at the start, then goes off another way */
    load(square, 5, 20);
    route_ride_start();
    for (double e = 0; e < 300; e += 6) a = fix((pt_t){ e, 0 }, 90, 21, 0);
    expect("loop, ridden backwards", fabsf(a - (4000 - 294)) < 15);

    /* two laps: the first is the first */
    static const pt_t laps[] = { { 0, 0 }, { 500, 0 }, { 500, 500 }, { 0, 500 }, { 0, 0 }, { 500, 0 }, { 500, 500 }, { 0, 500 }, { 0, 0 } };
    load(laps, 9, 20);
    ride("two laps", laps, 9, 5, same, 60);

    /* one road, ridden the wrong way: the place is still right */
    static const pt_t line[] = { { 0, 0 }, { 3000, 0 } }, home[] = { { 3000, 0 }, { 0, 0 } };
    load(line, 2, 20);
    ride("route ridden backwards", home, 2, 5, backwards, 60);

    /* standing on the shared road: a course without speed means nothing */
    load(oab, 4, 20);
    ride("way out", early, 2, 5, same, 60);
    float lo = 1e9f, hi = -1;
    for (int i = 0; i < 300; i++) {
        a = fix((pt_t){ 1000, 0 }, rand() % 360, 1, 8);
        lo = fminf(lo, a);
        hi = fmaxf(hi, a);
    }
    expect("  a stop there", lo > 940 && hi < 1060);

    /* far from the route and back: how far off is the real distance */
    fix((pt_t){ 1000, 400 }, 0, 20, 0);
    expect("  400 m off", fabsf(s_off - 396) < 5);

    /* the same points out and back, standing 20 m after the turn: both stretches are equal, the place stays */
    static const pt_t spur[] = { { 0, 0 }, { 500, 0 }, { 0, 0 } }, stand = { 480, 0 };
    load(spur, 3, 20);
    ride("spur, out", spur, 2, 0, same, 60);
    for (double e = 498; e > 480; e -= 6) fix((pt_t){ e, 0 }, 270, 20, 0);
    bool stays = true;
    for (int i = 0; i < 10; i++) stays &= fabsf(fix(stand, 0, 0, 0) - 520) < 2;
    expect("  a stop after the turn", stays);

    search_like_the_plain_one();
    the_other_way();
    home_on_the_way_out();
    crossed_at_a_slant();
    ridden_again_round_corners();
    beside_the_route();

    if (s_bad) { printf("FAIL: %d\n", s_bad); return 1; }
    puts("PASS: the stretch of the route the rider is on");
    return 0;
}
