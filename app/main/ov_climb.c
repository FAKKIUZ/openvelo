/* openvelo: climbs of the loaded route. SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "datasource.h"
#include "ov_climb.h"
#include "ovclimb.h"
#include "ovgpx.h"

#define MAX_CLIMBS 128
#define MAX_POINTS 64
#define NAME_LEN   19

static struct { uint32_t at_cm; char name[NAME_LEN]; } s_point[MAX_POINTS];   /* in route order */
static int s_points;

/* every <wpt> of the GPX, for the map: written by the interface, read by the render task, both under s_wpt_mux */
static ov_climb_wpt_t s_wpt[OV_WPT_MAX];
static int s_nwpt;
static portMUX_TYPE s_wpt_mux = portMUX_INITIALIZER_UNLOCKED;

/* replaces the whole list at once, so a reader never sees half of it */
static void publish_wpts(const ov_climb_wpt_t *list, int n)
{
    portENTER_CRITICAL(&s_wpt_mux);
    if (n) memcpy(s_wpt, list, (size_t)n * sizeof *s_wpt);
    s_nwpt = n;
    portEXIT_CRITICAL(&s_wpt_mux);
}

static uint32_t *s_dist;
static int32_t *s_ele, *s_lat, *s_lon;
static size_t s_n;
static ovr_climb_t *s_climbs;
static ov_track_t s_track;

static void unload(void)
{
    free(s_dist); free(s_ele); free(s_lat); free(s_lon); free(s_climbs);
    s_dist = NULL;
    s_ele = s_lat = s_lon = NULL;
    s_climbs = NULL;
    s_n = 0;
    s_points = 0;
    publish_wpts(NULL, 0);
    memset(&s_track, 0, sizeof s_track);
}

/* position and elevation at a distance along the route */
static bool at(void *ctx, uint32_t d, ov_point_t *out)
{
    (void)ctx;
    if (!s_n) return false;
    size_t lo = 0, hi = s_n - 1;
    while (hi - lo > 1) {
        size_t m = (lo + hi) / 2;
        if (s_dist[m] <= d) lo = m; else hi = m;
    }
    uint32_t len = s_dist[hi] - s_dist[lo];
    double t = d <= s_dist[lo] || !len ? 0 : d >= s_dist[hi] ? 1 : (double)(d - s_dist[lo]) / len;
    out->lat = s_lat[lo] + (int32_t)(t * ((double)s_lat[hi] - s_lat[lo]));
    out->lon = s_lon[lo] + (int32_t)(t * ((double)s_lon[hi] - s_lon[lo]));
    out->distance_cm = d;
    if (s_ele[lo] == OV_ELE_UNKNOWN || s_ele[hi] == OV_ELE_UNKNOWN) out->elevation_cm = OV_ELE_UNKNOWN;
    else out->elevation_cm = s_ele[lo] + (int32_t)(t * ((double)s_ele[hi] - s_ele[lo]));
    return true;
}

static bool climb(void *ctx, uint32_t i, ovr_climb_t *out)
{
    (void)ctx;
    if (i >= s_track.climb_count) return false;
    *out = s_climbs[i];
    return true;
}

static bool next_point(void *ctx, uint32_t d, const char **name, uint32_t *at_cm)
{
    (void)ctx;
    for (int i = 0; i < s_points; i++) {
        if (s_point[i].at_cm <= d) continue;
        *name = s_point[i].name;
        *at_cm = s_point[i].at_cm;
        return true;
    }
    return false;
}

/* the interface fonts have ASCII only: accented Latin letters lose the accent, anything else becomes '?' */
static void ascii_name(const char *in, char *out, size_t size)
{
    static const char latin[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";   /* U+00C0.. */
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p && n < size - 1; p++) {
        if (*p < 0x80) out[n++] = *p < 0x20 ? ' ' : (char)*p;
        else if (*p == 0xC3 && (p[1] & 0xC0) == 0x80) out[n++] = latin[*++p & 0x3F];
        else if ((*p & 0xC0) == 0xC0) out[n++] = '?';
    }
    out[n] = 0;
}

static void insert(uint32_t at_cm, const char *name)
{
    int i = s_points;
    while (i && s_point[i - 1].at_cm > at_cm) i--;
    if (i == MAX_POINTS) return;                         /* full: the ones nearest to the start stay */
    if (s_points < MAX_POINTS) s_points++;
    memmove(&s_point[i + 1], &s_point[i], (size_t)(s_points - 1 - i) * sizeof *s_point);
    s_point[i].at_cm = at_cm;
    ascii_name(name, s_point[i].name, sizeof s_point[i].name);
}

/* one entry for every stretch of the route that passes within the radius, at the closest place of the stretch */
static void place(int32_t lat, int32_t lon, const char *name)
{
    const double m = 0.0111319, k = cos(lat * 1e-7 * 3.14159265358979323846 / 180);   /* metres per 1e-7 deg */
    double best = -1;
    uint32_t at_cm = 0;
    for (size_t i = 0; i + 1 < s_n; i++) {
        double ax = ((double)s_lon[i] - lon) * m * k, ay = ((double)s_lat[i] - lat) * m;
        double dx = ((double)s_lon[i + 1] - s_lon[i]) * m * k, dy = ((double)s_lat[i + 1] - s_lat[i]) * m;
        double l2 = dx * dx + dy * dy, t = l2 > 0 ? -(ax * dx + ay * dy) / l2 : 0;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        double d = hypot(ax + t * dx, ay + t * dy);
        if (d <= OV_WPT_RADIUS_M) {
            if (best < 0 || d < best) {
                best = d;
                at_cm = s_dist[i] + (uint32_t)(t * (s_dist[i + 1] - s_dist[i]));
            }
        } else if (best >= 0) {
            insert(at_cm, name);
            best = -1;
        }
    }
    if (best >= 0) insert(at_cm, name);
}

static int read_file(void *ctx, uint32_t offset, void *buf, uint32_t len)
{
    return fseek(ctx, (long)offset, SEEK_SET) || fread(buf, 1, len, ctx) != len;
}

int ov_climb_waypoints(const char *path)
{
    s_points = 0;
    publish_wpts(NULL, 0);
    if (!s_n) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    ovg_t *g = malloc(sizeof *g);                        /* large (index of the file): only while reading */
    ov_waypoint_t *w = malloc(sizeof *w);
    ov_climb_wpt_t *list = malloc(OV_WPT_MAX * sizeof *list);   /* filled here, published when complete */
    int listed = 0;
    long size = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
    int result = -1;
    if (g && w && list && size > 0 && ovg_open(g, read_file, f, (uint32_t)size) == OVR_OK) {
        ov_route_source_t src = ovg_source(g);
        uint32_t count = src.waypoint_count(src.ctx);
        for (uint32_t i = 0; i < count; i++)
            if (ovg_waypoint(g, i, w) == OVR_OK) {
                place(w->lat, w->lon, w->name[0] ? w->name : "Punto");
                if (listed < OV_WPT_MAX) {
                    list[listed].lat = w->lat;
                    list[listed].lon = w->lon;
                    ascii_name(w->name[0] ? w->name : "Punto", list[listed].name, sizeof list[listed].name);
                    listed++;
                }
            }
        publish_wpts(list, listed);
        result = s_points;
    }
    free(list);
    free(w);
    free(g);
    fclose(f);
    return result;
}

int ov_climb_wpts(ov_climb_wpt_t out[OV_WPT_MAX])
{
    portENTER_CRITICAL(&s_wpt_mux);
    int n = s_nwpt;
    if (n) memcpy(out, s_wpt, (size_t)n * sizeof *s_wpt);
    portEXIT_CRITICAL(&s_wpt_mux);
    return n;
}

bool ov_climb_load(const int32_t *x20, const int32_t *y20, const float *cum_m, const int32_t *ele_cm, size_t n)
{
    unload();
    ov_climb_at(0, false);
    if (n < 2) return false;
    s_dist = malloc(n * sizeof *s_dist);
    s_ele = malloc(n * sizeof *s_ele);
    s_lat = malloc(n * sizeof *s_lat);
    s_lon = malloc(n * sizeof *s_lon);
    s_climbs = malloc(MAX_CLIMBS * sizeof *s_climbs);
    if (!s_dist || !s_ele || !s_lat || !s_lon || !s_climbs) {
        unload();
        return false;
    }
    const double world = 268435456.0, pi = 3.14159265358979323846;   /* 256 px << 20 */
    for (size_t i = 0; i < n; i++) {
        float cm = cum_m[i] * 100.0f;
        s_dist[i] = cm > 0 ? (uint32_t)cm : 0;
        if (i && s_dist[i] < s_dist[i - 1]) s_dist[i] = s_dist[i - 1];
        s_ele[i] = ele_cm[i];
        s_lon[i] = (int32_t)((x20[i] / world * 360 - 180) * 1e7);
        s_lat[i] = (int32_t)(atan(sinh(pi * (1 - 2 * (y20[i] / world)))) * 180 / pi * 1e7);
        if (!i || s_lat[i] < s_track.min_lat) s_track.min_lat = s_lat[i];
        if (!i || s_lat[i] > s_track.max_lat) s_track.max_lat = s_lat[i];
        if (!i || s_lon[i] < s_track.min_lon) s_track.min_lon = s_lon[i];
        if (!i || s_lon[i] > s_track.max_lon) s_track.max_lon = s_lon[i];
    }
    s_n = n;
    ovclimb_interpolate(s_dist, s_ele, n);
    s_track.max_elevation_cm = OV_ELE_UNKNOWN;   /* the lowest int32_t */
    for (size_t i = 0; i < n; i++) if (s_ele[i] > s_track.max_elevation_cm) s_track.max_elevation_cm = s_ele[i];
    size_t size = ovclimb_work_size(s_dist, n);
    void *work = malloc(size);                   /* only for the search; without it, no climbs */
    int found = ovclimb_detect(s_dist, s_ele, n, work, size, s_climbs, MAX_CLIMBS);
    free(work);
    s_track.total_cm = s_dist[n - 1];
    s_track.climb_count = found > 0 ? (uint32_t)found : 0;
    s_track.at = at;
    s_track.climb = climb;
    s_track.next_point = next_point;
    return true;
}

const ov_track_t *ov_climb_track(void) { return s_n ? &s_track : NULL; }

const ov_track_t *ov_climb_track_near(bool known, float off_m, const char **why)
{
    *why = !s_n ? "Nessun percorso" : !known ? "Cerco il GPS..." : "Fuori percorso";
    return s_n && known && off_m <= OV_CLIMB_OFF_M ? &s_track : NULL;
}

void ov_climb_drop_climbs(void) { s_track.climb_count = 0; }

void ov_climb_keep_gain(uint32_t min_ascent_cm)
{
    uint32_t kept = 0;
    for (uint32_t i = 0; i < s_track.climb_count; i++)
        if (s_climbs[i].ascent_cm >= min_ascent_cm) s_climbs[kept++] = s_climbs[i];
    s_track.climb_count = kept;
}

static void nothing(void)
{
    ds_invalidate(DS_CLIMB_ACTIVE);
    ds_invalidate(DS_CLIMB_DISTANCE_REM);
    ds_invalidate(DS_CLIMB_ASCENT_REM);
}

uint32_t ov_climb_at(float along_m, bool on_route)
{
    nothing();
    if (!s_n || !on_route) return 0;
    float cm = along_m * 100.0f;
    uint32_t here = cm <= 0 ? 0 : cm >= (float)s_track.total_cm ? s_track.total_cm : (uint32_t)cm;
    ds_publish_bool(DS_CLIMB_ACTIVE, false);
    for (uint32_t i = 0; i < s_track.climb_count; i++) {
        const ovr_climb_t *c = &s_climbs[i];
        if (c->end_distance_cm <= here) continue;
        ov_point_t p, top;
        if (c->start_distance_cm > here || !at(NULL, here, &p) || !at(NULL, c->end_distance_cm, &top)
            || p.elevation_cm == OV_ELE_UNKNOWN || top.elevation_cm == OV_ELE_UNKNOWN)
            break;
        ds_publish_bool(DS_CLIMB_ACTIVE, true);
        ds_publish_number(DS_CLIMB_DISTANCE_REM, (c->end_distance_cm - here) / 100.0);
        ds_publish_number(DS_CLIMB_ASCENT_REM,
                          top.elevation_cm > p.elevation_cm ? (top.elevation_cm - p.elevation_cm) / 100.0 : 0);
        break;
    }
    return here;
}

int ov_climb_near(float along_m, float within_m, bool *inside)
{
    if (inside) *inside = false;
    if (!s_n || along_m < 0) return -1;
    float cm = along_m * 100.0f;
    uint32_t here = cm >= (float)s_track.total_cm ? s_track.total_cm : (uint32_t)cm;
    for (uint32_t i = 0; i < s_track.climb_count; i++) {
        const ovr_climb_t *c = &s_climbs[i];
        if (c->end_distance_cm <= here) continue;
        bool in = c->start_distance_cm <= here;
        if (!in && (c->start_distance_cm - here) / 100.0f > within_m) return -1;   /* the next one is still too far */
        if (inside) *inside = in;
        return (int)i;
    }
    return -1;
}

bool ov_climb_info(float along_m, ov_climb_info_t *o)
{
    memset(o, 0, sizeof *o);
    if (!s_n || along_m < 0) return false;
    float cm = along_m * 100.0f;
    uint32_t here = cm >= (float)s_track.total_cm ? s_track.total_cm : (uint32_t)cm;
    for (uint32_t i = 0; i < s_track.climb_count; i++) {
        const ovr_climb_t *c = &s_climbs[i];
        if (c->end_distance_cm <= here) continue;
        bool before = c->start_distance_cm > here;
        uint32_t from = before ? c->start_distance_cm : here;
        o->index = (int)i;
        o->count = (int)s_track.climb_count;
        o->category = c->category;
        o->before = before;
        o->to_start_m = before ? (c->start_distance_cm - here) / 100.0f : 0;
        o->left_m = (c->end_distance_cm - from) / 100.0f;
        o->length_m = (c->end_distance_cm - c->start_distance_cm) / 100.0f;
        o->avg_pct = c->average_gradient / 100.0f;
        ov_point_t a, top, ahead;
        bool have = at(NULL, from, &a) && a.elevation_cm != OV_ELE_UNKNOWN;
        if (have && at(NULL, c->end_distance_cm, &top) && top.elevation_cm != OV_ELE_UNKNOWN) {
            o->have_up = true;
            o->up_m = top.elevation_cm > a.elevation_cm ? (top.elevation_cm - a.elevation_cm) / 100.0f : 0;
        }
        uint32_t span = c->end_distance_cm - from < 10000 ? c->end_distance_cm - from : 10000;   /* the next 100 m */
        if (!before && have && span >= 2000 && at(NULL, from + span, &ahead) && ahead.elevation_cm != OV_ELE_UNKNOWN) {
            o->have_grade = true;
            o->grade_pct = (ahead.elevation_cm - a.elevation_cm) * 100.0f / span;
        }
        return true;
    }
    return false;
}
