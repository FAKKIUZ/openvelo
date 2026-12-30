/* The way to a destination. SPDX-License-Identifier: GPL-3.0-or-later
 *   test_ov_routeto NET                         the made-up net of test_ov_router.py
 *   test_ov_routeto FILE.ovroads KM PAIRS [profile] [budget KB] [seed]
 *     random pairs of nodes KM apart: the cost must be the one of a second, plain search over the whole file in memory */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "ov_routeto.h"

#define LAT 45600000
#define LON 9800000

/* ---- the second search: nothing shared with ov_routeto.c but the cost table ---- */
static uint8_t *file;
static uint32_t *off, *first_node, ntiles, nnodes;
static uint16_t nx, ny;
static int32_t lat0, lon0, dlat, dlon;
static uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static void load(const char *path)
{
    FILE *f = fopen(path, "rb");
    assert(f && !fseek(f, 0, SEEK_END));
    long n = ftell(f);
    rewind(f);
    file = malloc((size_t)n);
    assert(file && fread(file, 1, (size_t)n, f) == (size_t)n);
    fclose(f);
    nx = u16(file + 6);
    ny = u16(file + 8);
    memcpy(&lat0, file + 12, 4);
    memcpy(&lon0, file + 16, 4);
    memcpy(&dlat, file + 20, 4);
    memcpy(&dlon, file + 24, 4);
    ntiles = (uint32_t)nx * ny;
    off = (uint32_t *)(file + 28);
    first_node = calloc(ntiles + 1, 4);
    for (uint32_t t = 0; t < ntiles; t++) first_node[t + 1] = first_node[t] + (off[t] == off[t + 1] ? 0 : u16(file + off[t]));
    nnodes = first_node[ntiles];
}

static uint32_t tile_of(uint32_t v)
{
    uint32_t a = 0, b = ntiles;
    while (b - a > 1) { uint32_t m = (a + b) / 2; if (first_node[m] <= v) a = m; else b = m; }
    return a;
}

static ov_pt_t where(uint32_t v)
{
    uint32_t t = tile_of(v);
    const uint8_t *n = file + off[t] + 8 + 6 * (v - first_node[t]);
    return (ov_pt_t){ lat0 + (int32_t)(t / nx) * dlat + u16(n), lon0 + (int32_t)(t % nx) * dlon + u16(n + 2) };
}

static double apart(ov_pt_t a, ov_pt_t b, double m_lon) { return hypot((a.lat - b.lat) * 0.11132, (a.lon - b.lon) * m_lon); }

typedef struct { double d; uint32_t v; } hitem_t;
static double reference(uint32_t a, uint32_t b, const float *cost, double m_lon)
{
    double *g = malloc(nnodes * sizeof *g);
    size_t cap = 1u << 16, n = 1;
    hitem_t *h = malloc(cap * sizeof *h);
    for (uint32_t i = 0; i < nnodes; i++) g[i] = INFINITY;
    g[a] = 0;
    h[0] = (hitem_t){ 0, a };
    while (n) {
        hitem_t top = h[0], x = h[--n];
        size_t i = 0;
        for (size_t c; (c = 2 * i + 1) < n; i = c) {
            if (c + 1 < n && h[c + 1].d < h[c].d) c++;
            if (h[c].d >= x.d) break;
            h[i] = h[c];
        }
        h[i] = x;
        if (top.d > g[top.v]) continue;
        if (top.v == b) break;
        uint32_t t = tile_of(top.v);
        const uint8_t *q = file + off[t], *node = q + 8 + 6 * (top.v - first_node[t]), *edge = q + 8 + 6 * (u16(q) + 1u);
        ov_pt_t here = where(top.v);
        for (int e = u16(node + 4); e < u16(node + 10); e++) {
            const uint8_t *k = edge + 12 * e;
            uint32_t v = first_node[u16(k)] + u16(k + 2);
            double d = top.d + fmax(u16(k + 4), apart(here, where(v), m_lon)) * cost[k[6]];
            if (d >= g[v]) continue;
            g[v] = d;
            if (n == cap) h = realloc(h, (cap *= 2) * sizeof *h);
            size_t j = n++;
            for (; j && h[(j - 1) / 2].d > d; j = (j - 1) / 2) h[j] = h[(j - 1) / 2];
            h[j] = (hitem_t){ d, v };
        }
    }
    double r = g[b];
    free(g);
    free(h);
    return r;
}

static uint32_t rnd(void) { static uint64_t s = 88172645463325252ull; s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (uint32_t)(s >> 16); }

static int cmp(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }

static int compare(const char *path, double km, int pairs, int profile, uint32_t budget, int seed)
{
    load(path);
    for (int i = 0; i < seed * 1000; i++) rnd();
    double *col[7];
    for (int i = 0; i < 7; i++) col[i] = calloc((size_t)pairs, sizeof **col);
    int found = 0, none = 0, moved = 0, bad = 0, fail = 0;
    for (int k = 0; k < pairs; k++) {
        uint32_t a, b;
        ov_pt_t pa, pb;
        double m_lon, d;
        do {
            a = rnd() % nnodes;
            b = rnd() % nnodes;
            pa = where(a);
            pb = where(b);
            m_lon = 0.11132 * cos((pa.lat + (double)pb.lat) * 0.5e-6 * 0.01745329);
            d = apart(pa, pb, m_lon);
        } while (fabs(d - km * 1000) > km * 30);
        ov_routeto_opt_t opt = { .budget = budget };
        ov_routeto_t o;
        clock_t t0 = clock();
        int n = ov_routeto(path, pa, pb, profile, &opt, &o);
        double ms = 1e3 * (double)(clock() - t0) / CLOCKS_PER_SEC, ref = reference(a, b, ov_road_cost[profile], m_lon);
        if (n < 0 && !isfinite(ref)) { none++; continue; }
        if (n < 0) { printf("pair %d: result %d after %u nodes, a route of cost %.0f exists\n", k, n, o.nodes, ref); fail++; continue; }
        if (!isfinite(ref)) { moved++; free(o.pt); continue; }          /* an end on a road apart from the others: put on the next one */
        if (fabs(o.cost - ref) > 1 + ref * 2e-4) { printf("pair %d: cost %.1f, must be %.1f\n", k, (double)o.cost, ref); bad++; }
        assert(o.pt[0].lat == pa.lat && o.pt[0].lon == pa.lon && apart(o.pt[n - 1], pb, m_lon) < 1);
        assert(o.len_m >= d * 0.999 && o.len_m <= o.cost * 1.02 + 5);
        double v[7] = { o.nodes, o.bytes / 1e6, o.tiles, o.peak / 1e6, n, o.len_m / 1000.0, ms };
        for (int i = 0; i < 7; i++) col[i][found] = v[i];
        found++;
        free(o.pt);
    }
    printf("%g km profile %d: %d found, %d with an end moved, %d without a way in both, %d FAILED, %d NOT BEST\n",
           km, profile, found, moved, none, fail, bad);
    static const char *const name[7] = { "nodes", "MB read", "tiles", "MB held", "points", "km", "ms here" };
    for (int i = 0; i < 7 && found; i++) {
        qsort(col[i], (size_t)found, sizeof **col, cmp);
        printf("  %-8s median %.1f  9 of 10 %.1f  max %.1f\n", name[i], col[i][found / 2], col[i][found * 9 / 10], col[i][found - 1]);
    }
    for (int i = 0; i < 7; i++) free(col[i]);
    free(first_node);
    free(file);
    return bad || fail;
}

/* counts the calls down and stops at the last one */
static bool stop(void *ctx, uint32_t nodes) { (void)nodes; return --*(int *)ctx > 0; }

int main(int argc, char **argv)
{
    if (argc >= 4)
        return compare(argv[1], atof(argv[2]), atoi(argv[3]), argc > 4 ? atoi(argv[4]) : 0, argc > 5 ? (uint32_t)atoi(argv[5]) * 1024 : 0,
                       argc > 6 ? atoi(argv[6]) : 0);
    assert(argc == 3);
    for (int p = 0; p < 4; p++) for (int c = 0; c < 7; c++) assert(ov_road_cost[p][c] >= 1.0f);     /* or the search is not exact */
    ov_routeto_t o;
    ov_pt_t a = { LAT + 10000, LON + 7700 }, b = { LAT + 20000, LON };
    assert(ov_routeto("/nonexistent", a, b, 0, NULL, &o) == OV_ROUTER_ERROR && !o.pt);
    int n = ov_routeto(argv[1], a, b, 0, NULL, &o);
    assert(n >= 2 && o.n == n && o.pt[0].lat == a.lat && o.pt[0].lon == a.lon);
    assert(abs(o.pt[n - 1].lat - b.lat) < 900 && abs(o.pt[n - 1].lon - b.lon) < 1300);
    assert(o.len_m > 1000 && o.cost >= o.len_m * 0.99f);
    float cost = o.cost;
    free(o.pt);
    assert(ov_routeto(argv[1], a, b, 0, &(ov_routeto_opt_t){ .plain = true }, &o) >= 2 && fabsf(o.cost - cost) < 0.5f);
    free(o.pt);
    /* both ends on one road */
    n = ov_routeto(argv[1], (ov_pt_t){ LAT + 10000, LON + 7700 }, (ov_pt_t){ LAT + 10000, LON + 6700 }, 0, NULL, &o);
    assert(n >= 2 && o.len_m < 200);
    free(o.pt);
    assert(ov_routeto(argv[1], (ov_pt_t){ LAT - 40000, LON }, b, 0, NULL, &o) == OV_ROUTER_NO_ROAD);
    assert(ov_routeto(argv[1], a, (ov_pt_t){ LAT - 40000, LON }, 0, NULL, &o) == OV_ROUTETO_NO_DEST);
    assert(ov_routeto(argv[1], a, b, 0, &(ov_routeto_opt_t){ .budget = 1000 }, &o) == OV_ROUTETO_TOO_FAR && !o.pt);
    /* the big net, corner to corner: stopped by tick() at the first call; and the search with less memory drops tiles, not quality */
    ov_pt_t c = { LAT, LON }, e = { LAT + 195000, LON + 195000 };
    int all = 1 << 20, calls = all;
    assert(ov_routeto(argv[2], c, e, 0, &(ov_routeto_opt_t){ .tick = stop, .ctx = &calls }, &o) >= 2);
    free(o.pt);
    calls = all - calls;
    assert(calls > 10);
    for (int i = 1; i <= calls; i++) {          /* at every place where it can be stopped: the ends, the search, the line */
        int left = i;
        assert(ov_routeto(argv[2], c, e, 0, &(ov_routeto_opt_t){ .tick = stop, .ctx = &left }, &o) == OV_ROUTETO_STOPPED && !o.pt);
    }
    assert(ov_routeto(argv[2], c, e, 0, NULL, &o) >= 2);
    cost = o.cost;
    uint32_t tiles = o.tiles, reads = o.reads, held = o.peak;
    free(o.pt);
    ov_routeto_opt_t small = { .budget = held * 8 / 10 };
    assert(ov_routeto(argv[2], c, e, 0, &small, &o) >= 2 && o.cost == cost && o.reads > reads && o.peak <= small.budget);
    free(o.pt);
    assert(tiles > 20);
    /* a road apart from the others lies next to the corner: the ends go to the net; two ends on it stay there */
    ov_pt_t yard = { LAT - 500, LON + 1000 }, yard2 = { LAT - 500, LON + 2500 };
    assert(ov_routeto(argv[2], yard, e, 0, NULL, &o) >= 2 && o.pt[1].lat > LAT - 400);
    free(o.pt);
    n = ov_routeto(argv[2], e, yard, 0, NULL, &o);
    assert(n >= 2 && o.pt[n - 1].lat > LAT - 400);
    free(o.pt);
    n = ov_routeto(argv[2], yard, yard2, 0, NULL, &o);
    assert(n >= 2 && o.pt[n - 1].lat == yard2.lat && o.len_m < 200);
    free(o.pt);
    /* no other road near: said at once, without a search */
    ov_pt_t lost = { LAT - 5000, LON + 1500 };
    assert(ov_routeto(argv[2], lost, e, 0, NULL, &o) == OV_ROUTER_NO_ROAD && !o.nodes);
    assert(ov_routeto(argv[2], e, lost, 0, NULL, &o) == OV_ROUTETO_NO_DEST && !o.nodes);
    puts("test_ov_routeto: ok");
    return 0;
}
