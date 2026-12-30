/* See ov_turns.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ov_turns.h"

#define LOOK_M     25.0f    /* direction before / after is taken this far away */
#define MIN_ANGLE  45.0f
#define NEAR_M     12.0f    /* a road this close to the point belongs to it */
#define ARM_M      25.0f    /* arms are measured on this circle */
#define SAME_ARM   25.0f
#define NAME_ARM   35.0f
#define JOINT_M    0.6f     /* two pieces of road that end this close are joined */
#define JOINT_TURN 100.0f   /* sharper than this is not the same road going on */
#define JOINTS     16       /* pieces followed at most */
#define RING_DIRS  24       /* a ring is looked at in this many directions... */
#define RING_HOLES 2        /* ...and a road may be missing in this many */
#define RING_STEEP 0.574f   /* sine of 35 degrees: a road that crosses the circle at more is not part of it */
#define RING_EDGE  6.0f     /* the track is in the ring up to this far outside it: GPS noise */
#define RING_CORNER 15.0f   /* the way in and out of a ring is looked at over LOOK_M, or up to a corner this far or more: closer, a kink */
#define RING_KINK  6.0f     /* a corner is told from the direction this far before and after it */
#define RING_BESIDE 3.0f    /* never closer than this, and no turn: a road beside the ring */
#define RING_OTHER 2.0f     /* a road this close to the track, and this far outside the ring, is another road */

#define DEG (180.0f / 3.14159265f)

/* Point of the track at `m` metres, searching from index i. */
static void at(const int32_t *x, const int32_t *y, const float *cum, size_t n, size_t i, float m,
               float *px, float *py)
{
    while (i > 0 && cum[i] > m) i--;
    while (i + 2 < n && cum[i + 1] < m) i++;
    float d = cum[i + 1] - cum[i], t = d > 0 ? (m - cum[i]) / d : 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    *px = (float)x[i] + t * (float)(x[i + 1] - x[i]);
    *py = (float)y[i] + t * (float)(y[i + 1] - y[i]);
}

static float angle_over(const int32_t *x, const int32_t *y, const float *cum, size_t n, size_t i, float look_m, float *out)
{
    float ax, ay, bx, by;
    at(x, y, cum, n, i, cum[i] - look_m, &ax, &ay);
    at(x, y, cum, n, i, cum[i] + look_m, &bx, &by);
    float in = atan2f((float)x[i] - ax, ay - (float)y[i]) * DEG;
    *out = atan2f(bx - (float)x[i], (float)y[i] - by) * DEG;
    return remainderf(*out - in, 360.0f);
}

static float angle_at(const int32_t *x, const int32_t *y, const float *cum, size_t n, size_t i, float *out)
{
    return angle_over(x, y, cum, n, i, LOOK_M, out);
}

/* First point at m metres or after it. */
static size_t point_from(const float *cum, size_t n, float m)
{
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (cum[mid] < m) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

bool ov_corner_next(const int32_t *x, const int32_t *y, const float *cum, size_t n, float from_m, float to_m, float *at_m)
{
    float out;
    if (n < 3) return false;
    size_t i = point_from(cum, n, from_m);
    for (i = i ? i : 1; i + 1 < n && cum[i] <= to_m; i++) {
        if (cum[i] <= from_m) continue;
        const float a = fabsf(angle_over(x, y, cum, n, i, OV_CORNER_M, &out));
        bool best = a >= MIN_ANGLE;
        for (size_t k = i - 1; best && k > 0 && cum[i] - cum[k] <= OV_CORNER_M; k--) best = fabsf(angle_over(x, y, cum, n, k, OV_CORNER_M, &out)) < a;
        for (size_t k = i + 1; best && k + 1 < n && cum[k] - cum[i] <= OV_CORNER_M; k++) best = fabsf(angle_over(x, y, cum, n, k, OV_CORNER_M, &out)) <= a;
        if (best) { *at_m = cum[i]; return true; }
    }
    return false;
}

bool ov_turn_next(const int32_t *x, const int32_t *y, const float *cum, size_t n,
                  float from_m, float to_m, ov_turn_t *turn)
{
    if (n < 3) return false;
    const size_t lo = point_from(cum, n, from_m);
    for (size_t i = lo ? lo : 1; i + 1 < n && cum[i] <= to_m; i++) {
        float out, a = angle_at(x, y, cum, n, i, &out);
        if (fabsf(a) < MIN_ANGLE) continue;
        *turn = (ov_turn_t){ .index = i, .at_m = cum[i], .angle = a, .out = out };
        for (size_t j = i + 1; j + 1 < n && cum[j] <= cum[i] + OV_TURN_CLUSTER_M; j++) {
            a = angle_at(x, y, cum, n, j, &out);
            if (fabsf(a) > fabsf(turn->angle)) *turn = (ov_turn_t){ .index = j, .at_m = cum[j], .angle = a, .out = out };
        }
        return true;
    }
    return false;
}

bool ov_turn_same(const ov_turn_t *first, const ov_turn_t *next)
{
    return fabsf(first->angle) >= MIN_ANGLE && next->at_m - first->at_m < OV_TURN_CLUSTER_M && (first->angle > 0) == (next->angle > 0) &&
           fabsf(remainderf(next->out - first->out, 360.0f)) < MIN_ANGLE;
}

bool ov_turn_at(const int32_t *x, const int32_t *y, const float *cum, size_t n, float m, ov_turn_t *turn,
                float *px, float *py)
{
    if (n < 3 || m < cum[0] || m > cum[n - 1]) return false;
    size_t i = 0;
    while (i + 2 < n && cum[i + 1] < m) i++;
    float ax, ay, bx, by;
    at(x, y, cum, n, i, m, px, py);
    at(x, y, cum, n, i, m - LOOK_M, &ax, &ay);
    at(x, y, cum, n, i, m + LOOK_M, &bx, &by);
    float in = atan2f(*px - ax, ay - *py) * DEG, out = atan2f(bx - *px, *py - by) * DEG;
    *turn = (ov_turn_t){ .index = i, .at_m = m, .angle = remainderf(out - in, 360.0f), .out = out };
    return true;
}

static void add_arm(ov_arms_t *a, float bearing, const char *name, ov_way_t kind)
{
    int i = 0;
    while (i < a->n && fabsf(remainderf(a->bearing[i] - bearing, 360.0f)) > SAME_ARM) i++;
    if (i == a->n) {
        if (a->n < OV_ARMS) a->n++;
        else {    /* full: a road takes the place of a path, a path that of a footway */
            i = 0;
            for (int k = 1; k < OV_ARMS; k++) if (a->kind[k] > a->kind[i]) i = k;
            if (a->kind[i] <= kind) return;
        }
        a->bearing[i] = bearing;
        a->name[i][0] = 0;
        a->kind[i] = kind;
    }
    if (kind < a->kind[i]) a->kind[i] = kind;
    if (name && !a->name[i][0]) snprintf(a->name[i], OV_TURN_NAME, "%.*s", (int)strcspn(name, "\r"), name);
}

bool ov_way_bikes(const char *tag)
{
    return !strcmp(tag, "bicycle=yes") || !strcmp(tag, "bicycle=designated") || !strcmp(tag, "bicycle=permissive");
}

ov_way_t ov_way_kind(const char *highway, bool bikes)
{
    static const char *const k_paths[] = { "track", "path", "cycleway", "bridleway" }, *const k_foot[] = { "footway", "steps" };
    if (strncmp(highway, "highway=", 8)) return OV_WAY_ROAD;
    for (size_t i = 0; i < sizeof k_paths / sizeof *k_paths; i++) if (!strcmp(highway + 8, k_paths[i])) return OV_WAY_PATH;
    for (size_t i = 0; i < sizeof k_foot / sizeof *k_foot; i++) if (!strcmp(highway + 8, k_foot[i])) return bikes ? OV_WAY_PATH : OV_WAY_FOOT;
    return OV_WAY_ROAD;
}

/* Metres from the point to the stretch between point i of the way and the next. */
static float stretch_m(const float *east, const float *north, size_t i)
{
    float dx = east[i + 1] - east[i], dy = north[i + 1] - north[i], l2 = dx * dx + dy * dy;
    float t = l2 > 0 ? -(east[i] * dx + north[i] * dy) / l2 : 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return hypotf(east[i] + t * dx, north[i] + t * dy);
}

static bool way_near(const float *east, const float *north, size_t n)
{
    for (size_t i = 0; i + 1 < n; i++) if (stretch_m(east, north, i) <= NEAR_M) return true;
    return false;
}

void ov_arms_way(ov_arms_t *a, const float *east, const float *north, size_t n, const char *name, ov_way_t kind)
{
    if (!way_near(east, north, n)) return;
    for (size_t i = 0; i + 1 < n; i++) {                 /* where it crosses the circle */
        float dx = east[i + 1] - east[i], dy = north[i + 1] - north[i];
        float qa = dx * dx + dy * dy, qb = 2 * (east[i] * dx + north[i] * dy);
        float qc = east[i] * east[i] + north[i] * north[i] - ARM_M * ARM_M;
        float disc = qb * qb - 4 * qa * qc;
        if (qa <= 0 || disc <= 0) continue;
        for (int s = -1; s <= 1; s += 2) {
            float t = (-qb + s * sqrtf(disc)) / (2 * qa);
            if (t >= 0 && t < 1) add_arm(a, atan2f(east[i] + t * dx, north[i] + t * dy) * DEG, name, kind);
        }
    }
}

void ov_ways_add(ov_ways_t *w, const float *east, const float *north, size_t n, const char *name, ov_way_t kind)
{
    const bool near = way_near(east, north, n);
    for (size_t i = 0; i + 1 < n; i++) {                 /* only what is inside the circle, and one point beyond */
        if (stretch_m(east, north, i) >= ARM_M) continue;
        size_t end = i + 1;
        while (end + 1 < n && stretch_m(east, north, end) < ARM_M) end++;
        size_t pts = end - i + 1;
        if (w->n < OV_WAYS && pts <= (size_t)(OV_WAY_PTS - w->n_pts)) {
            memcpy(w->east + w->n_pts, east + i, pts * sizeof *east);
            memcpy(w->north + w->n_pts, north + i, pts * sizeof *north);
            w->way[w->n].first = (uint16_t)w->n_pts;
            w->way[w->n].n = (uint16_t)pts;
            w->way[w->n].near = near;
            w->way[w->n].kind = kind;
            snprintf(w->way[w->n].name, OV_TURN_NAME, "%.*s", name ? (int)strcspn(name, "\r") : 0, name ? name : "");
            w->n++;
            w->n_pts += (int)pts;
        }
        i = end;
    }
}

static bool joined(const ov_ways_t *w, int p, int q)
{
    float dx = w->east[p] - w->east[q], dy = w->north[p] - w->north[q];
    return fabsf(dx) < JOINT_M && dx * dx + dy * dy < JOINT_M * JOINT_M;
}

/* The road that comes from point `from` to point `at`, its end, goes on along pieces that do not pass by the centre:
 * where it leaves the circle is an arm. Where it forks: a road before a path, a path before a footway, then the
 * straightest. A road that goes on as a path is a path. */
static void follow(ov_arms_t *a, const ov_ways_t *w, int from, int at, const char *name, ov_way_t kind)
{
    for (int hop = 0; hop < JOINTS; hop++) {
        const float heading = atan2f(w->east[at] - w->east[from], w->north[at] - w->north[from]) * DEG;
        float best = JOINT_TURN;
        ov_way_t best_kind = OV_WAY_FOOT;
        int way = -1, start = 0, step = 0;
        for (int i = 0; i < w->n; i++) {
            const int first = w->way[i].first, last = first + w->way[i].n - 1;
            for (int p = first; p <= last; p++) {
                if (!joined(w, p, at)) continue;
                for (int d = -1; d <= 1; d += 2) {
                    const int q = p + d;
                    if (q < first || q > last || joined(w, q, at) || joined(w, q, from)) continue;
                    float t = fabsf(remainderf(atan2f(w->east[q] - w->east[at], w->north[q] - w->north[at]) * DEG - heading, 360.0f));
                    ov_way_t k = w->way[i].kind > kind ? w->way[i].kind : kind;
                    if (t >= JOINT_TURN || k > best_kind || (k == best_kind && t >= best)) continue;
                    best = t; best_kind = k; way = i; start = p; step = d;
                }
            }
        }
        if (way < 0 || w->way[way].near) return;         /* that one has its own arms */
        kind = best_kind;
        const int first = w->way[way].first, last = first + w->way[way].n - 1;
        if (!name[0]) name = w->way[way].name;
        for (at = start; at + step >= first && at + step <= last;) {
            from = at;
            at += step;
            if (hypotf(w->east[at], w->north[at]) < ARM_M) continue;
            float dx = w->east[at] - w->east[from], dy = w->north[at] - w->north[from];
            float qa = dx * dx + dy * dy, qb = 2 * (w->east[from] * dx + w->north[from] * dy);
            float qc = w->east[from] * w->east[from] + w->north[from] * w->north[from] - ARM_M * ARM_M;
            float disc = qb * qb - 4 * qa * qc;
            if (qa <= 0 || disc < 0) return;
            float t = (-qb + sqrtf(disc)) / (2 * qa);
            add_arm(a, atan2f(w->east[from] + t * dx, w->north[from] + t * dy) * DEG, name[0] ? name : NULL, kind);
            return;
        }
    }
}

void ov_arms_join(ov_arms_t *a, const ov_ways_t *w)
{
    for (int i = 0; i < w->n; i++) {
        if (!w->way[i].near) continue;
        const int first = w->way[i].first, last = first + w->way[i].n - 1;
        for (int s = 0; s < 2; s++) {
            const int end = s ? last : first, step = s ? -1 : 1;
            int from = end;
            while (from >= first && from <= last && joined(w, from, end)) from += step;
            if (from < first || from > last || hypotf(w->east[end], w->north[end]) >= ARM_M) continue;
            follow(a, w, from, end, w->way[i].name, w->way[i].kind);
        }
    }
}

bool ov_arms_junction(const ov_arms_t *a) { return a->n >= 3; }

/* The arm that leaves towards `out`, -1 if none. */
static int arm_to(const ov_arms_t *a, float out)
{
    float best = NAME_ARM;
    int arm = -1;
    for (int i = 0; i < a->n; i++) {
        float d = fabsf(remainderf(a->bearing[i] - out, 360.0f));
        if (d <= best) { best = d; arm = i; }
    }
    return arm;
}

bool ov_arms_straight(const ov_arms_t *a, float in, float out)
{
    int f = arm_to(a, in + 180.0f), t = arm_to(a, out), n = a->n;
    if (f < 0 || t < 0 || a->kind[f] == OV_WAY_FOOT || a->kind[t] == OV_WAY_FOOT) return false;
    if (a->kind[f] == OV_WAY_ROAD && a->kind[t] == OV_WAY_ROAD) {    /* the paths that leave a road are no junction */
        for (int i = 0; i < a->n; i++) n -= a->kind[i] != OV_WAY_ROAD;
    }
    if (n < 3) return false;
    const char *from = a->name[f], *to = a->name[t];
    if (from[0] && to[0]) return strcmp(from, to) != 0;    /* the road changes its name */
    return n >= 4;                                         /* a name is missing: only a real crossing */
}

const char *ov_arms_name(const ov_arms_t *a, float out)
{
    int i = arm_to(a, out);
    return i < 0 ? "" : a->name[i];
}

/* No room: keeps only the roads that come closer than before. False if it is no use to go on. */
static bool roads_closer(ov_roads_t *w)
{
    if (w->reach < 2 * OV_RING_NEAR_M) return false;
    w->reach *= 0.8f;
    int roads = 0, pts = 0;
    for (int r = 0; r < w->n; r++) {
        const int first = w->road[r].first, n = w->road[r].n;
        bool close = false;
        for (int i = 0; i + 1 < n && !close; i++) close = stretch_m(w->east + first, w->north + first, (size_t)i) < w->reach;
        if (!close) continue;
        memmove(w->east + pts, w->east + first, (size_t)n * sizeof *w->east);
        memmove(w->north + pts, w->north + first, (size_t)n * sizeof *w->north);
        w->road[roads].first = (uint16_t)pts;
        w->road[roads++].n = (uint16_t)n;
        pts += n;
    }
    w->n = roads;
    w->n_pts = pts;
    return true;
}

void ov_roads_add(ov_roads_t *w, const float *east, const float *north, size_t n, ov_way_t kind)
{
    if (kind != OV_WAY_ROAD) return;
    if (!w->n) w->reach = OV_RING_REACH_M;
    for (size_t i = 0; i + 1 < n;) {
        if (stretch_m(east, north, i) >= w->reach) { i++; continue; }
        size_t end = i + 1;
        while (end + 1 < n && stretch_m(east, north, end) < w->reach) end++;
        const size_t pts = end - i + 1;
        if (pts <= OV_ROAD_PTS) {
            if (w->n == OV_ROADS || pts > (size_t)(OV_ROAD_PTS - w->n_pts)) {
                if (roads_closer(w)) continue;           /* the same stretch again, now shorter */
            } else {
                memcpy(w->east + w->n_pts, east + i, pts * sizeof *east);
                memcpy(w->north + w->n_pts, north + i, pts * sizeof *north);
                w->road[w->n].first = (uint16_t)w->n_pts;
                w->road[w->n].n = (uint16_t)pts;
                w->n++;
                w->n_pts += (int)pts;
            }
        }
        i = end + 1;                                     /* the stretch from `end` is out of reach */
    }
}

/* The circle through point i and the two after it. */
static bool circle(const ov_roads_t *w, int i, ov_ring_t *c)
{
    const float ax = w->east[i], ay = w->north[i];
    const float bx = w->east[i + 1] - ax, by = w->north[i + 1] - ay, cx = w->east[i + 2] - ax, cy = w->north[i + 2] - ay;
    const float d = 2 * (bx * cy - by * cx), b2 = bx * bx + by * by, c2 = cx * cx + cy * cy;
    if (fabsf(d) < 0.01f) return false;                  /* in line, or twice the same point */
    const float ux = (cy * b2 - by * c2) / d, uy = (bx * c2 - cx * b2) / d;
    *c = (ov_ring_t){ ax + ux, ay + uy, hypotf(ux, uy) };
    return true;
}

/* A road passes within `within` metres of (e, n). With `along`, (e, n) is on the ring and the road must follow it there:
 * around a block of houses the streets cross the circle. Without: a road that is not the ring itself. */
static bool road_at(const ov_roads_t *w, float e, float n, float within, const ov_ring_t *ring, bool along)
{
    const float oe = e - ring->east, on = n - ring->north, steep = RING_STEEP * hypotf(oe, on);
    for (int r = 0; r < w->n; r++) {
        for (int i = w->road[r].first, last = i + w->road[r].n - 1; i < last; i++) {
            const float ax = w->east[i] - e, ay = w->north[i] - n, dx = w->east[i + 1] - w->east[i], dy = w->north[i + 1] - w->north[i];
            const float l2 = dx * dx + dy * dy;
            float t = l2 > 0 ? -(ax * dx + ay * dy) / l2 : 0;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            const float px = ax + t * dx, py = ay + t * dy;
            if (px * px + py * py >= within * within) continue;
            if (along ? fabsf(dx * oe + dy * on) < steep * sqrtf(l2) :
                        hypotf(e + px - ring->east, n + py - ring->north) > ring->r + RING_OTHER) return true;
        }
    }
    return false;
}

/* In how many directions the circle has a road; 0 if too few. */
static int ring_roads(const ov_roads_t *w, const ov_ring_t *c)
{
    const float within = fmaxf(1.5f, 0.12f * c->r);
    int holes = 0;
    for (int i = 0; i < RING_DIRS; i++) {
        const float a = (float)(i * 7 % RING_DIRS) * (360.0f / RING_DIRS) / DEG;   /* all around first: most circles end soon */
        if (!road_at(w, c->east + c->r * cosf(a), c->north + c->r * sinf(a), within, c, true) && ++holes > RING_HOLES) return 0;
    }
    return RING_DIRS - holes;
}

static bool ring_in(const ov_ring_t *a, const ov_ring_t *b)
{
    return hypotf(a->east - b->east, a->north - b->north) + a->r < b->r;
}

bool ov_ring_find(const ov_roads_t *w, ov_ring_t *ring)
{
    int best = 0;
    float best_off = 0;
    for (int r = 0; r < w->n; r++) {
        for (int i = w->road[r].first, last = i + w->road[r].n - 1; i + 2 <= last; i++) {
            ov_ring_t c;
            if (!circle(w, i, &c) || c.r < OV_RING_MIN_M || c.r > OV_RING_MAX_M) continue;
            const float off = fmaxf(0, hypotf(c.east, c.north) - c.r);     /* how far the point is outside */
            if (off > OV_RING_NEAR_M) continue;
            const bool same = best && hypotf(c.east - ring->east, c.north - ring->north) < 0.5f * ring->r &&
                              fabsf(c.r - ring->r) < 0.3f * ring->r;
            if (same && best == RING_DIRS) continue;
            if (best && !same && !ring_in(&c, ring) && (ring_in(ring, &c) || off >= best_off)) continue;
            const int roads = ring_roads(w, &c);
            if (!roads || (same && roads <= best)) continue;     /* the same ring: the circle that fits it best */
            best = roads;
            best_off = off;
            *ring = c;
        }
    }
    return best > 0;
}

/* Metres from the start, going from `m` by `step`, where the track leaves the circle of radius r (pixels); -1 if it
 * does not before its end or `most` metres. *c: where it comes closest to the centre. */
typedef struct { float d, x, y; } closest_t;
static float leaves(const int32_t *x, const int32_t *y, const float *cum, size_t n, size_t i, float m, float step,
                    float most, float cx, float cy, float r, closest_t *c)
{
    for (float gone = 0; gone <= most; gone += fabsf(step), m += step) {
        if (m < cum[0] || m > cum[n - 1]) return -1;
        while (i > 0 && cum[i] > m) i--;
        while (i + 2 < n && cum[i + 1] < m) i++;
        float px, py;
        at(x, y, cum, n, i, m, &px, &py);
        const float d = hypotf(px - cx, py - cy);
        if (d < c->d) *c = (closest_t){ d, px, py };
        if (d > r) {
            if (gone == 0) return m;
            float in = m - step, out = m;   /* the place itself, not the step after it: the same wherever the search began */
            for (int k = 0; k < 7; k++) {
                const float mid = (in + out) / 2;
                size_t j = i;
                while (j > 0 && cum[j] > mid) j--;
                while (j + 2 < n && cum[j + 1] < mid) j++;
                at(x, y, cum, n, j, mid, &px, &py);
                if (hypotf(px - cx, py - cy) > r) out = mid;
                else in = mid;
            }
            return out;
        }
    }
    return -1;
}

/* Bearing of the track from `m` on (step 1) or back (step -1), read away from the ring: over LOOK_M, but only up to a corner
 * or to the next ring, which would bend it. False if the track ends there. */
static bool ring_way(const int32_t *x, const int32_t *y, const float *cum, size_t n, size_t i, float m, float step, float *deg)
{
    float ax, ay, bx, by, cx, cy, look = RING_CORNER;
    for (; look < LOOK_M; look += 1) {
        at(x, y, cum, n, i, m + step * (look - RING_KINK), &ax, &ay);
        at(x, y, cum, n, i, m + step * look, &bx, &by);
        at(x, y, cum, n, i, m + step * (look + RING_KINK), &cx, &cy);
        if ((bx == cx && by == cy) || (ax == bx && ay == by)) continue;   /* the end of the track, or a stop */
        const float before = atan2f(bx - ax, ay - by) * DEG, after = atan2f(cx - bx, by - cy) * DEG;
        if (fabsf(remainderf(after - before, 360.0f)) >= MIN_ANGLE) break;
    }
    at(x, y, cum, n, i, m, &ax, &ay);
    at(x, y, cum, n, i, m + step * look, &bx, &by);
    if (ax == bx && ay == by) return false;
    *deg = atan2f(bx - ax, ay - by) * DEG;
    return true;
}

bool ov_ring_pass(const ov_roads_t *w, const int32_t *x, const int32_t *y, const float *cum, size_t n, float m,
                  const ov_ring_t *ring, float px_m, ov_turn_t *turn, float *exit_m)
{
    if (n < 3 || m < cum[0] || m > cum[n - 1]) return false;
    size_t lo = 0, hi = n - 2;                           /* the last point not after m */
    while (lo < hi) {
        size_t mid = (lo + hi + 1) / 2;
        if (cum[mid] <= m) lo = mid;
        else hi = mid - 1;
    }
    size_t i = lo;
    float px, py;
    at(x, y, cum, n, i, m, &px, &py);
    const float ox = px, oy = py;                        /* the roads are in metres from here */
    const float cx = px + ring->east * px_m, cy = py - ring->north * px_m, r = (ring->r + RING_EDGE) * px_m;
    const float most = 3 * 6.2832f * (ring->r + RING_EDGE);
    closest_t c = { hypotf(px - cx, py - cy), px, py };
    if (c.d > r) {                                   /* not in it yet: go on to where the track enters */
        const float stop = m + OV_RING_NEAR_M + 2 * RING_EDGE;
        do {
            if (++m > stop || m > cum[n - 1]) return false;
            while (i + 2 < n && cum[i + 1] < m) i++;
            at(x, y, cum, n, i, m, &px, &py);
            c = (closest_t){ hypotf(px - cx, py - cy), px, py };
        } while (c.d > r);
    }
    const float in_m = leaves(x, y, cum, n, i, m, -1, most, cx, cy, r, &c);
    const float out_m = leaves(x, y, cum, n, i, m, 1, most, cx, cy, r, &c);
    if (in_m < 0 || out_m < 0) return false;
    float back, out;
    if (!ring_way(x, y, cum, n, i, in_m, -1, &back) || !ring_way(x, y, cum, n, i, out_m, 1, &out)) return false;
    const float angle = remainderf(out - back - 180.0f, 360.0f);
    if (c.d > (ring->r + RING_BESIDE) * px_m &&
        (fabsf(angle) < MIN_ANGLE || road_at(w, (c.x - ox) / px_m, (oy - c.y) / px_m, RING_OTHER, ring, false))) return false;
    while (i > 0 && cum[i] > in_m) i--;
    while (i + 2 < n && cum[i + 1] < in_m) i++;
    *turn = (ov_turn_t){ .index = i, .at_m = in_m, .angle = angle, .out = out };
    *exit_m = out_m;
    return true;
}

const char *ov_turn_text(float angle)
{
    float a = fabsf(angle);
    bool left = angle < 0;
    if (a < 67.5f) return left ? "Tieni la sinistra" : "Tieni la destra";
    if (a < 112.5f) return left ? "Svolta a sinistra" : "Svolta a destra";
    if (a < 157.5f) return left ? "Tornante a sinistra" : "Tornante a destra";
    return "Torna indietro";
}

#define OTHER_M        12.0f   /* another turn: two are never closer than 15 m; a "straight on" found again may move a little */
#define DISMISS_JUMP_M 30.0f   /* a rise of this much between two ticks is another turn, not GPS noise */

bool ov_announce_step(ov_announce_t *a, bool close, float at_m, float dist_m, float soon_m, float near_m)
{
    if (!close) {
        *a = (ov_announce_t){ 0 };
        return false;
    }
    bool other = !a->on || fabsf(at_m - a->at_m) > OTHER_M;
    if (other) a->stay = dist_m <= soon_m;
    bool near = a->stay || dist_m <= near_m, now = other || (near && !a->near);
    a->on = true;
    a->near = near;
    a->at_m = at_m;
    return now;
}

void ov_dismiss_tap(ov_dismiss_t *d)
{
    d->hidden = true;
}

bool ov_dismiss_step(ov_dismiss_t *d, bool active, float at_m, float dist_m, float far_m, float near_m)
{
    if (!active) {
        d->hidden = false;
        d->last_m = 1e9f;
        return false;
    }
    if (dist_m > far_m || dist_m > d->last_m + DISMISS_JUMP_M || fabsf(at_m - d->last_at_m) > OTHER_M) d->hidden = false;
    if (d->last_m > near_m && dist_m <= near_m) d->hidden = false;   /* closed further away: it comes back near the turn */
    d->last_m = dist_m;
    d->last_at_m = at_m;
    return d->hidden;
}
