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

static float angle_at(const int32_t *x, const int32_t *y, const float *cum, size_t n, size_t i, float *out)
{
    float ax, ay, bx, by;
    at(x, y, cum, n, i, cum[i] - LOOK_M, &ax, &ay);
    at(x, y, cum, n, i, cum[i] + LOOK_M, &bx, &by);
    float in = atan2f((float)x[i] - ax, ay - (float)y[i]) * DEG;
    *out = atan2f(bx - (float)x[i], (float)y[i] - by) * DEG;
    return remainderf(*out - in, 360.0f);
}

bool ov_turn_next(const int32_t *x, const int32_t *y, const float *cum, size_t n,
                  float from_m, float to_m, ov_turn_t *turn)
{
    if (n < 3) return false;
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (cum[mid] < from_m) lo = mid + 1;
        else hi = mid;
    }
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
    return fabsf(first->angle) >= MIN_ANGLE && next->at_m - first->at_m < OV_TURN_CLUSTER_M && (first->angle > 0) == (next->angle > 0);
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

static void add_arm(ov_arms_t *a, float bearing, const char *name)
{
    int i = 0;
    while (i < a->n && fabsf(remainderf(a->bearing[i] - bearing, 360.0f)) > SAME_ARM) i++;
    if (i == OV_ARMS) return;
    if (i == a->n) {
        a->n++;
        a->bearing[i] = bearing;
        a->name[i][0] = 0;
    }
    if (name && !a->name[i][0]) snprintf(a->name[i], OV_TURN_NAME, "%.*s", (int)strcspn(name, "\r"), name);
}

void ov_arms_way(ov_arms_t *a, const float *east, const float *north, size_t n, const char *name)
{
    bool near = false;
    for (size_t i = 0; i + 1 < n && !near; i++) {
        float dx = east[i + 1] - east[i], dy = north[i + 1] - north[i], l2 = dx * dx + dy * dy;
        float t = l2 > 0 ? -(east[i] * dx + north[i] * dy) / l2 : 0;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        near = hypotf(east[i] + t * dx, north[i] + t * dy) <= NEAR_M;
    }
    if (!near) return;
    for (size_t i = 0; i + 1 < n; i++) {                 /* where it crosses the circle */
        float dx = east[i + 1] - east[i], dy = north[i + 1] - north[i];
        float qa = dx * dx + dy * dy, qb = 2 * (east[i] * dx + north[i] * dy);
        float qc = east[i] * east[i] + north[i] * north[i] - ARM_M * ARM_M;
        float disc = qb * qb - 4 * qa * qc;
        if (qa <= 0 || disc <= 0) continue;
        for (int s = -1; s <= 1; s += 2) {
            float t = (-qb + s * sqrtf(disc)) / (2 * qa);
            if (t >= 0 && t < 1) add_arm(a, atan2f(east[i] + t * dx, north[i] + t * dy) * DEG, name);
        }
    }
}

bool ov_arms_junction(const ov_arms_t *a) { return a->n >= 3; }

bool ov_arms_straight(const ov_arms_t *a, float in, float out)
{
    if (a->n < 3) return false;
    const char *from = ov_arms_name(a, in + 180.0f), *to = ov_arms_name(a, out);
    if (from[0] && to[0]) return strcmp(from, to) != 0;    /* the road changes its name */
    return a->n >= 4;                                      /* a name is missing: only a real crossing */
}

const char *ov_arms_name(const ov_arms_t *a, float out)
{
    float best = NAME_ARM;
    const char *name = "";
    for (int i = 0; i < a->n; i++) {
        float d = fabsf(remainderf(a->bearing[i] - out, 360.0f));
        if (d <= best) { best = d; name = a->name[i]; }
    }
    return name;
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
