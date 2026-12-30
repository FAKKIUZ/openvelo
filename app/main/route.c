/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/route.c
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (elevation kept per point, age of the position, position by course and continuity); see UPSTREAM.md. */
/* GPX route loader, see route.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "sdcard.h"

#include "route.h"
#include "mapfile.h"
#include "fitread.h"
#include "tracklog.h"
#include "ov_vroute.h"

static const char *TAG = "route";

static SemaphoreHandle_t s_mtx;
static int32_t *s_x, *s_y;             /* zoom-20 pixels, PSRAM */
static float *s_cum;                   /* track metres from the start at each point */
static int32_t *s_ele;                 /* elevation in cm at each point, INT32_MIN = none */
static size_t s_n;
static char s_name[ROUTE_NAME_MAX];
static float s_len_m;
static uint32_t s_gen;
static int32_t s_min_lat, s_min_lon, s_max_lat, s_max_lon;
static struct {                        /* where the rider is on it */
    bool valid, sure;                  /* sure: riding along the stretch found, see route_track() */
    size_t seg;
    float along_m, off_m;
    uint32_t at_ms;
    unsigned along_n, against_n;       /* fixes in a row along the route, against it */
    bool start;                        /* just started here: not at the end of a loop, see route_ride_start() */
    unsigned backwards_n, right_n;     /* fixes against the route since the last one along it; in a row along it, also further off */
    bool backwards;                    /* the route is ridden the other way, see route_backwards() */
    unsigned again_n;                  /* fixes in a row on the first metres after the end: another lap */
    float done_m;                      /* where the route was last ridden the right way */
    float away_m;                      /* metres ridden since done_m was set, on the route or not */
    float redo_m;                      /* the lowest place since the rider came onto the route, see REDO_M */
    bool behind;                       /* on a stretch done long before that, see route_behind() */
    int32_t qx, qy;                    /* the last fix, zoom-20 pixels */
    float m_per_px;
} s_prog;

static void lock(void)
{
    if (!s_mtx) s_mtx = xSemaphoreCreateMutex();
    xSemaphoreTake(s_mtx, portMAX_DELAY);
}

static void unlock(void) { xSemaphoreGive(s_mtx); }

void route_lock(void) { lock(); }
void route_unlock(void) { unlock(); }

/* ---- parser ------------------------------------------------------------- */

#define CHUNK 4096
#define CARRY 2048     /* longest <trkpt>...</trkpt> element handled in one piece */
#define ELE_HYST_M 5.0 /* elevation change that counts towards climb / descent */

typedef struct {
    int32_t *x, *y;
    float *cum;                /* optional: track metres at each kept point */
    int32_t *ele;              /* optional, with cum: elevation in cm */
    bool last_kept;            /* the latest point was stored (decimation) */
    size_t n, cap;
    unsigned stride, skip;     /* decimation: keep one point in `stride` */
    uint32_t total;
    double last_lat, last_lon;
    int32_t last_ele;          /* of the latest point, cm, INT32_MIN = none */
    double len_m;
    int32_t min_lat, min_lon, max_lat, max_lon;
    bool has_ele;
    double ele_ref, climb_m, descent_m;
    float min_ele, max_ele;
} build_t;

static double haversine_m(double lat1, double lon1, double lat2, double lon2)
{
    double dlat = (lat2 - lat1) * M_PI / 180.0, dlon = (lon2 - lon1) * M_PI / 180.0;
    double a = sin(dlat / 2) * sin(dlat / 2) + cos(lat1 * M_PI / 180.0) * cos(lat2 * M_PI / 180.0) * sin(dlon / 2) * sin(dlon / 2);
    return 6371000.0 * 2 * atan2(sqrt(a), sqrt(1 - a));
}

static void add_point(build_t *b, double lat, double lon)
{
    if (b->total) b->len_m += haversine_m(b->last_lat, b->last_lon, lat, lon);
    b->last_lat = lat;
    b->last_lon = lon;
    b->last_ele = INT32_MIN;
    int32_t ulat = (int32_t)(lat * 1e6), ulon = (int32_t)(lon * 1e6);
    if (!b->total) { b->min_lat = b->max_lat = ulat; b->min_lon = b->max_lon = ulon; }
    if (ulat < b->min_lat) b->min_lat = ulat;
    if (ulat > b->max_lat) b->max_lat = ulat;
    if (ulon < b->min_lon) b->min_lon = ulon;
    if (ulon > b->max_lon) b->max_lon = ulon;
    b->total++;

    b->last_kept = false;
    if (b->skip++ % b->stride) return;
    if (b->n == b->cap) {
        /* full: keep every other point and halve the input rate from now on */
        for (size_t i = 0; i < b->n / 2; i++) {
            b->x[i] = b->x[2 * i];
            b->y[i] = b->y[2 * i];
            if (b->cum) b->cum[i] = b->cum[2 * i];
            if (b->ele) b->ele[i] = b->ele[2 * i];
        }
        b->n /= 2;
        b->stride *= 2;
    }
    b->x[b->n] = (int32_t)mapfile_lon_to_px(lon, 20);
    b->y[b->n] = (int32_t)mapfile_lat_to_py(lat, 20);
    if (b->cum) b->cum[b->n] = (float)b->len_m;
    if (b->ele) b->ele[b->n] = INT32_MIN;
    b->last_kept = true;
    b->n++;
}

/* Climb / descent with a hysteresis: a change only counts once the
 * elevation has moved ELE_HYST_M away from the last counted level. */
static void add_ele(build_t *b, double ele)
{
    if (ele > -500 && ele < 9000) b->last_ele = (int32_t)lrint(ele * 100);
    if (b->ele && b->last_kept) b->ele[b->n - 1] = b->last_ele;
    if (!b->has_ele) {
        b->has_ele = true;
        b->ele_ref = ele;
        b->min_ele = b->max_ele = (float)ele;
        return;
    }
    if (ele < b->min_ele) b->min_ele = (float)ele;
    if (ele > b->max_ele) b->max_ele = (float)ele;
    double d = ele - b->ele_ref;
    if (d >= ELE_HYST_M) { b->climb_m += d; b->ele_ref = ele; }
    else if (d <= -ELE_HYST_M) { b->descent_m -= d; b->ele_ref = ele; }
}

/* Scans the text for <trkpt ...> / <rtept ...> elements: lat/lon
 * attributes and an <ele> child. The unfinished tail is kept for the next
 * chunk (`eof`: nothing more is coming, take what is there). */
static void scan(build_t *b, char *buf, size_t *len, bool eof)
{
    char *p = buf, *end = buf + *len;
    for (;;) {
        char *tag = memmem(p, end - p, "<trkpt", 6);
        char *tag2 = memmem(p, end - p, "<rtept", 6);
        if (!tag || (tag2 && tag2 < tag)) tag = tag2;
        if (!tag) { p = end; break; }
        char *close = memchr(tag, '>', end - tag);
        if (!close) { p = tag; break; }          /* tag continues in the next chunk */
        char *next = close + 1;
        char *ele = NULL;
        if (close[-1] != '/') {                  /* not self-closing: look for the element end */
            const char *etag = tag[1] == 't' ? "</trkpt>" : "</rtept>";
            char *cend = memmem(next, end - next, etag, 8);
            if (!cend && !eof && end - tag < CARRY) { p = tag; break; }   /* wait for the rest */
            if (cend) {
                ele = memmem(next, cend - next, "<ele>", 5);
                next = cend + 8;
            }
        }
        *close = 0;
        char *la = strstr(tag, "lat=\""), *lo = strstr(tag, "lon=\"");
        if (la && lo) {
            add_point(b, atof(la + 5), atof(lo + 5));
            if (ele) add_ele(b, atof(ele + 5));
        }
        p = next;
    }
    /* keep the unfinished tail (at most CARRY, at least enough for a split
     * "<trkpt") for the next chunk */
    size_t rest = end - p;
    if (rest > CARRY) { p = end - CARRY; rest = CARRY; }
    if (rest < 8 && *len >= 8) { p = end - 8; rest = 8; }
    memmove(buf, p, rest);
    *len = rest;
}

bool route_is_fit(const char *name)
{
    size_t l = strlen(name);
    return l > 4 && strcasecmp(name + l - 4, ".fit") == 0;
}

void route_path(const char *name, char *path, size_t n)
{
    if (strchr(name, '/')) snprintf(path, n, SD_MOUNT_POINT "/%s", name);
    else if (route_is_fit(name)) snprintf(path, n, TRACKLOG_DIR "/%s", name);
    else snprintf(path, n, ROUTE_DIR "/%s", name);
}

/* A recorded ride as a route: every record with a position is a point,
 * its altitude the elevation. */
static void fit_record_cb(const fit_rec_t *r, void *ctx)
{
    build_t *b = ctx;
    if (!r->has_pos) return;
    add_point(b, r->lat, r->lon);
    if (r->has_alt) add_ele(b, r->alt_m);
}

static void vroute_cb(double lat, double lon, float ele_m, void *ctx)
{
    build_t *b = ctx;
    if (b->total && lat == b->last_lat && lon == b->last_lon) return;   /* a block may repeat the point before it */
    add_point(b, lat, lon);
    if (!isnan(ele_m)) add_ele(b, ele_m);
}

/* Parses the file `name` (see route_path) into `b` (x/y/cap set by the caller). */
static esp_err_t parse_file(const char *name, build_t *b, fit_summary_t *fit)
{
    char path[ROUTE_PATH_MAX];
    route_path(name, path, sizeof path);
    b->stride = 1;
    if (route_is_fit(name)) {
        return fitread_file(path, fit_record_cb, b, fit);   /* may have no positions (indoor ride) */
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        ESP_LOGW(TAG, "cannot open %s", path);
        return ESP_ERR_NOT_FOUND;
    }
    bool vr = ov_vroute_is(name);
    char *buf = heap_caps_malloc(vr ? OV_VROUTE_BLOCK : CHUNK + CARRY, MALLOC_CAP_SPIRAM);
    if (!buf) { fclose(f); return ESP_ERR_NO_MEM; }
    if (vr) {
        ov_vroute_head_t h;
        int r = ov_vroute_head(f, &h) ? 1 : -1;
        while (r > 0) r = ov_vroute_block(f, (uint8_t *)buf, OV_VROUTE_BLOCK, vroute_cb, b);
        if (r < 0) b->total = 0;   /* damaged: not half a route */
    } else {
        size_t len = 0;
        for (;;) {
            size_t got = fread(buf + len, 1, CHUNK, f);
            if (!got) break;
            len += got;
            scan(b, buf, &len, false);
        }
        scan(b, buf, &len, true);
    }
    fclose(f);
    free(buf);
    if (!b->total) {
        ESP_LOGW(TAG, "%s: no track points", name);
        return ESP_ERR_INVALID_ARG;
    }
    return ESP_OK;
}

static bool alloc_points(build_t *b, size_t cap, bool with_cum)
{
    b->cap = cap;
    b->x = heap_caps_malloc(cap * sizeof(int32_t), MALLOC_CAP_SPIRAM);
    b->y = heap_caps_malloc(cap * sizeof(int32_t), MALLOC_CAP_SPIRAM);
    b->cum = with_cum ? heap_caps_malloc(cap * sizeof(float), MALLOC_CAP_SPIRAM) : NULL;
    b->ele = with_cum ? heap_caps_malloc(cap * sizeof(int32_t), MALLOC_CAP_SPIRAM) : NULL;
    if (b->x && b->y && ((b->cum && b->ele) || !with_cum)) return true;
    free(b->x); free(b->y); free(b->cum); free(b->ele);
    b->ele = NULL;
    b->x = b->y = NULL;
    b->cum = NULL;
    return false;
}

esp_err_t route_load(const char *name, bool reverse)
{
    route_clear();
    if (!name || !*name) return ESP_OK;

    build_t b = { 0 };
    if (!alloc_points(&b, ROUTE_MAX_POINTS, true)) return ESP_ERR_NO_MEM;
    esp_err_t err = parse_file(name, &b, NULL);
    if (err == ESP_OK && b.n < 2) {
        ESP_LOGW(TAG, "%s: no track", name);
        err = ESP_ERR_INVALID_ARG;
    }
    if (err != ESP_OK) {
        free(b.x); free(b.y); free(b.cum); free(b.ele);
        return err;
    }
    if (reverse) {
        for (size_t i = 0, j = b.n - 1; i < j; i++, j--) {
            int32_t t = b.x[i]; b.x[i] = b.x[j]; b.x[j] = t;
            t = b.y[i]; b.y[i] = b.y[j]; b.y[j] = t;
            float c = b.cum[i]; b.cum[i] = b.cum[j]; b.cum[j] = c;
            t = b.ele[i]; b.ele[i] = b.ele[j]; b.ele[j] = t;
        }
        for (size_t i = 0; i < b.n; i++) b.cum[i] = (float)b.len_m - b.cum[i];
    }
    lock();
    s_x = b.x; s_y = b.y; s_cum = b.cum; s_ele = b.ele; s_n = b.n;
    s_len_m = (float)b.len_m;
    s_min_lat = b.min_lat; s_min_lon = b.min_lon; s_max_lat = b.max_lat; s_max_lon = b.max_lon;
    strncpy(s_name, name, sizeof s_name - 1);
    s_gen++;
    unlock();
    ESP_LOGI(TAG, "%s: %u points (1/%u), %.1f km%s", name, (unsigned)s_n, b.stride, s_len_m / 1000,
             reverse ? ", reversed" : "");
    return ESP_OK;
}

/* The summary of a finished scan; the thinned points pass to `info`, the rest of `b` is released. */
static void finish_info(const char *name, build_t *b, route_info_t *info)
{
    if (b->n && !b->last_kept && b->cap > 1) {   /* thinned out: the summary still ends where the track ends */
        if (b->n == b->cap) b->n--;
        b->x[b->n] = (int32_t)mapfile_lon_to_px(b->last_lon, 20);
        b->y[b->n] = (int32_t)mapfile_lat_to_py(b->last_lat, 20);
        b->cum[b->n] = (float)b->len_m;
        b->ele[b->n++] = b->last_ele;
    }
    info->npoints = b->total;
    info->len_m = (float)b->len_m;
    info->has_ele = b->has_ele;
    info->climb_m = (float)b->climb_m;
    info->descent_m = (float)b->descent_m;
    info->min_ele_m = b->min_ele;
    info->max_ele_m = b->max_ele;
    info->min_lat = b->min_lat; info->min_lon = b->min_lon; info->max_lat = b->max_lat; info->max_lon = b->max_lon;
    info->x20 = b->x; info->y20 = b->y; info->ele = b->ele; info->dist_m = b->cum; info->n = b->n;
    b->x = b->y = b->ele = NULL;
    b->cum = NULL;
    ESP_LOGI(TAG, "%s: %lu points, %.1f km, %s+%.0f/-%.0f m", name, (unsigned long)info->npoints, b->len_m / 1000,
             info->has_ele ? "" : "no elevation ", b->climb_m, b->descent_m);
}

esp_err_t route_scan(const char *name, size_t max_points, route_info_t *info)
{
    memset(info, 0, sizeof *info);
    build_t b = { 0 };
    if (!alloc_points(&b, max_points, true)) return ESP_ERR_NO_MEM;
    info->is_fit = route_is_fit(name);
    esp_err_t err = parse_file(name, &b, info->is_fit ? &info->fit : NULL);
    if (err != ESP_OK) {
        free(b.x); free(b.y); free(b.cum); free(b.ele);
        return err;
    }
    finish_info(name, &b, info);
    return ESP_OK;
}

/* A GPX scan done in slices, so the interface task can give a few KB per tick instead of the whole file at once.
 * The same scan() and finish_info() as route_scan: the result is the same. */
struct route_scan {
    build_t b;
    FILE *f;
    char *buf;
    size_t len;
    bool vr;                   /* an original route: read by blocks */
    char name[ROUTE_NAME_MAX];
};

static void scan_free(route_scan_t *s)
{
    if (s->f) fclose(s->f);
    free(s->buf);
    free(s->b.x); free(s->b.y); free(s->b.cum); free(s->b.ele);
    free(s);
}

route_scan_t *route_scan_begin(const char *name, size_t max_points)
{
    if (route_is_fit(name)) return NULL;
    route_scan_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    char path[ROUTE_PATH_MAX];
    route_path(name, path, sizeof path);
    s->b.stride = 1;
    s->f = fopen(path, "rb");
    s->vr = ov_vroute_is(name);
    s->buf = heap_caps_malloc(s->vr ? OV_VROUTE_BLOCK : CHUNK + CARRY, MALLOC_CAP_SPIRAM);
    ov_vroute_head_t h;
    if (!s->f || !s->buf || (s->vr && !ov_vroute_head(s->f, &h)) || !alloc_points(&s->b, max_points, true)) { scan_free(s); return NULL; }
    strncpy(s->name, name, sizeof s->name - 1);
    return s;
}

int route_scan_step(route_scan_t *s, size_t max_bytes, route_info_t *info)
{
    for (size_t done = 0; done == 0 || done < max_bytes; done += CHUNK) {   /* at least one block, so max_bytes 0 still advances */
        if (s->vr) {   /* about a kilobyte a block: CHUNK counts as several of them */
            long from = ftell(s->f);
            int r = 1;
            while (r > 0 && ftell(s->f) - from < CHUNK) r = ov_vroute_block(s->f, (uint8_t *)s->buf, OV_VROUTE_BLOCK, vroute_cb, &s->b);
            if (r > 0) continue;
            if (r < 0) s->b.total = 0;
        } else {
            size_t got = fread(s->buf + s->len, 1, CHUNK, s->f);
            if (got) {
                s->len += got;
                scan(&s->b, s->buf, &s->len, false);
                continue;
            }
            scan(&s->b, s->buf, &s->len, true);
        }
        memset(info, 0, sizeof *info);
        esp_err_t err = s->b.total ? ESP_OK : ESP_ERR_INVALID_ARG;
        if (err == ESP_OK) finish_info(s->name, &s->b, info);
        else ESP_LOGW(TAG, "%s: no track points", s->name);
        scan_free(s);
        return err;
    }
    return ROUTE_SCAN_MORE;
}

void route_scan_cancel(route_scan_t *s)
{
    if (s) scan_free(s);
}

void route_info_free(route_info_t *info)
{
    free(info->x20); free(info->y20); free(info->ele); free(info->dist_m);
    info->x20 = info->y20 = info->ele = NULL;
    info->dist_m = NULL;
    info->n = 0;
}

void route_clear(void)
{
    lock();
    free(s_x); free(s_y); free(s_cum); free(s_ele);
    s_ele = NULL;
    s_x = s_y = NULL;
    s_cum = NULL;
    s_n = 0;
    s_prog.valid = s_prog.start = false;
    s_name[0] = 0;
    s_len_m = 0;
    s_gen++;
    unlock();
}

bool route_loaded(void) { return s_n > 0; }
const char *route_name(void) { return s_name; }
float route_length_m(void) { return s_len_m; }
uint32_t route_generation(void) { return s_gen; }

size_t route_points(const int32_t **x20, const int32_t **y20)
{
    *x20 = s_x;
    *y20 = s_y;
    return s_n;
}

size_t route_profile(const float **cum_m, const int32_t **ele_cm)
{
    *cum_m = s_cum;
    *ele_cm = s_ele;
    return s_n;
}

/* ---- position on the route ---------------------------------------------- */

#define TRACK_WINDOW   32     /* points around the last match searched first */
#define TRACK_STICK_M  50.0f  /* stay with the local match while this close */
/* Where the route uses a road twice, both stretches are equally close. The match is the lowest of: metres from the
 * route, plus these. */
#define HEADING_M      30.0f  /* for a stretch that goes against the rider (from 60 to 120 degrees: in proportion) */
#define HEADING_KMH    3.0f   /* slower than this the course means nothing */
#define HEADING_CHORD  15.0f  /* direction of the route over at least this many metres: dense points shake */
#define JUMP_FREE_M    60.0f  /* a move along the route up to this, plus the ground covered since the last fix, costs nothing */
#define JUMP_SLOPE     0.05f  /* beyond it, for each metre */
#define JUMP_MAX_M     40.0f  /* at most this: more than HEADING_M, so a match we are sure of stays */
#define JUMP_LOST_M    10.0f  /* the same while not sure of it */
#define SURE_FIXES     3      /* fixes in a row along the match: sure */
#define AGAINST_FIXES  5      /* fixes in a row against it: no more sure, the whole route is searched */
#define BACKWARDS_FIXES 10    /* fixes against the route: ridden backwards; the search has had time to find another stretch */
#define ON_TRACK_M     25.0f
#define DONE_M         300.0f /* a stretch this far before the place last ridden the right way is done: it counts only on it */
#define REDO_M         150.0f /* far from the place last ridden the right way it counts again only after this much along it: a road
                               * crossed at a slant goes the way of the rider for a few fixes */
#define KEEP_M         10.0f  /* further than that from the route the place stays, unless another is nearer by this much */
#define START_M        50.0f  /* a ride that starts this close to the first point starts the route */
#define START_ROUTE_M  150.0f /* the end of the route left out then; the first metres, for another lap */
#define AGAIN_M        5.0f   /* another lap: the first metres are nearer than the end by this much */

typedef struct { size_t seg; float t, d_m, cost, against; } match_t;   /* against: 0 along the route .. 1 the other way */

/* How much the route at segment i goes against the course, 0..1. */
static float against_at(size_t i, float course_deg)
{
    size_t a = i, b = i + 1;
    while (s_cum[b] - s_cum[a] < HEADING_CHORD && (a > 0 || b + 1 < s_n)) {
        if (a > 0) a--;
        if (b + 1 < s_n) b++;
    }
    float bearing = atan2f((float)(s_x[b] - s_x[a]), (float)(s_y[a] - s_y[b])) * (float)(180 / M_PI);
    float k = (fabsf(remainderf(bearing - course_deg, 360.0f)) - 60) / 60;
    return k < 0 ? 0 : k > 1 ? 1 : k;
}

/* The first segment after i, before `to`, that reaches further than `cum` metres along the route; steps that double, then
 * halve: next to nothing for a short way, few points read for a long one. */
static size_t skip_to(size_t i, size_t to, float cum)
{
    size_t step = 1;
    i++;
    while (i + step < to && s_cum[i + step] <= cum) { i += step; step *= 2; }
    for (; step; step /= 2) if (i + step < to && s_cum[i + step] <= cum) i += step;
    return i < to && s_cum[i + 1] <= cum ? i + 1 : i;
}

/* The best match among the segments [from, to). course_deg < 0: unknown. A jump costs jump_max at most. */
static match_t best_match(int32_t qx, int32_t qy, float m_per_px, size_t from, size_t to, float course_deg, float free_m, float jump_max)
{
    match_t m = { .seg = from, .d_m = INFINITY, .cost = INFINITY };
    /* The place of the last fix goes first: mostly near the answer, so the rest is passed over in long steps. */
    for (size_t i = s_prog.seg, next = from; i < to; i = next, next = i + 1) {
        float ax = (float)(s_x[i] - qx), ay = (float)(s_y[i] - qy);
        float dx = (float)(s_x[i + 1] - s_x[i]), dy = (float)(s_y[i + 1] - s_y[i]);
        float l2 = dx * dx + dy * dy, t = 0;
        if (l2 > 0) {
            t = -(ax * dx + ay * dy) / l2;
            if (t < 0) t = 0;
            else if (t > 1) t = 1;
        }
        float ex = ax + t * dx, ey = ay + t * dy, d = sqrtf(ex * ex + ey * ey) * m_per_px;
        if (d >= m.cost) {
            /* The route comes nearer by no more than its own length: what is closer than that cannot be better. A tenth is
             * kept back: the scale of the map changes a little with the latitude. */
            next = skip_to(i, to, s_cum[i] + (d - m.cost) * 0.9f);
            continue;
        }
        float along = s_cum[i] + t * (s_cum[i + 1] - s_cum[i]);
        float jump = (fabsf(along - s_prog.along_m) - free_m) * JUMP_SLOPE;
        float cost = d + (jump < 0 ? 0 : jump > jump_max ? jump_max : jump);
        if (cost >= m.cost) continue;
        float against = course_deg < 0 ? 0 : against_at(i, course_deg);
        cost += against * HEADING_M;
        if (cost < m.cost) m = (match_t){ i, t, d, cost, against };
    }
    return m;
}

/* The last point within `m` metres from the start, at least the second one. */
static size_t point_within(float m)
{
    size_t i = 1;
    while (i + 1 < s_n && s_cum[i + 1] <= m) i++;
    return i;
}

/* The route is finished and the rider goes on along its first metres: a loop ridden again. */
static bool another_lap(int32_t qx, int32_t qy, float m_per_px, float course_deg, float end_d_m, match_t *m)
{
    size_t seg = s_prog.seg;
    s_prog.seg = 0;                                      /* where the search begins */
    match_t a = best_match(qx, qy, m_per_px, 0, point_within(START_ROUTE_M), course_deg, 0, 0);
    s_prog.seg = seg;
    s_prog.again_n = a.against == 0 && a.d_m <= ON_TRACK_M && a.d_m + AGAIN_M < end_d_m ? s_prog.again_n + 1 : 0;
    if (s_prog.again_n < SURE_FIXES) return false;
    *m = a;
    return true;
}

/* The best place among the points around the last one. */
static match_t match_near(int32_t qx, int32_t qy, float m_per_px, float course_deg, float free_m, float jump_max)
{
    size_t from = s_prog.seg > TRACK_WINDOW ? s_prog.seg - TRACK_WINDOW : 0;
    size_t to = s_prog.seg + TRACK_WINDOW < s_n - 1 ? s_prog.seg + TRACK_WINDOW : s_n - 1;
    return best_match(qx, qy, m_per_px, from, to, course_deg, free_m, jump_max);
}

static float along_of(const match_t *m) { return s_cum[m->seg] + m->t * (s_cum[m->seg + 1] - s_cum[m->seg]); }
static bool done_before(float along_m) { return along_m < s_prog.done_m - DONE_M; }

/* The best place on the part of the route that is not done. */
static match_t best_to_ride(int32_t qx, int32_t qy, float m_per_px, float course_deg, float free_m)
{
    const size_t seg = s_prog.seg, from = skip_to(0, s_n - 1, s_prog.done_m - DONE_M);
    if (s_prog.seg < from) s_prog.seg = from;            /* where the search begins */
    match_t m = best_match(qx, qy, m_per_px, from, s_n - 1, course_deg, free_m, JUMP_LOST_M);
    s_prog.seg = seg;
    return m;
}

static float to_start_m(void) { return hypotf((float)(s_x[0] - s_prog.qx), (float)(s_y[0] - s_prog.qy)) * s_prog.m_per_px; }

void route_ride_start(void)
{
    lock();
    s_prog.backwards = false;
    s_prog.backwards_n = s_prog.right_n = 0;
    s_prog.done_m = 0;
    s_prog.behind = false;
    if (s_n >= 2 && s_prog.valid) {
        float d = to_start_m();
        s_prog.start = d <= START_M;
        if (s_prog.start) {
            s_prog.along_m = 0;
            s_prog.seg = 0;
            s_prog.off_m = d;
            s_prog.sure = false;
            s_prog.along_n = s_prog.against_n = s_prog.again_n = 0;
        }
    }
    unlock();
}

void route_track(double lat, double lon, float course_deg, float speed_kmh)
{
    lock();
    if (s_n < 2) { unlock(); return; }
    int32_t qx = (int32_t)mapfile_lon_to_px(lon, 20), qy = (int32_t)mapfile_lat_to_py(lat, 20);
    float m_per_px = (float)(156543.03392 * cos(lat * M_PI / 180.0) / (1 << 20));
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    bool heading = speed_kmh > HEADING_KMH && course_deg >= 0;
    if (!heading) course_deg = -1;
    if (!s_prog.valid) {                                 /* a new route: at its start, if that is as good as any other place */
        s_prog.along_m = 0;
        s_prog.seg = 0;
        s_prog.sure = false;
        s_prog.along_n = s_prog.against_n = s_prog.again_n = 0;
        s_prog.backwards = false;
        s_prog.backwards_n = s_prog.right_n = 0;
        s_prog.start = true;
        s_prog.done_m = 0;
        s_prog.behind = false;
        s_prog.at_ms = now;
    }
    float free_m = JUMP_FREE_M + (heading ? speed_kmh / 3.6f * (float)(uint32_t)(now - s_prog.at_ms) / 1000 : 0);
    if (heading && s_prog.valid) s_prog.away_m += hypotf((float)(qx - s_prog.qx), (float)(qy - s_prog.qy)) * m_per_px;
    s_prog.qx = qx;
    s_prog.qy = qy;
    s_prog.m_per_px = m_per_px;
    if (s_prog.start && (s_prog.sure || to_start_m() > START_M)) s_prog.start = false;
    match_t m = { .d_m = INFINITY };
    if (s_prog.start) {
        size_t to = point_within(fmaxf(START_ROUTE_M, s_len_m - START_ROUTE_M));
        if (s_prog.seg >= to) s_prog.seg = 0;
        m = best_match(qx, qy, m_per_px, 0, to, course_deg, free_m, JUMP_LOST_M);
    } else if (s_prog.valid && s_prog.sure) {
        m = match_near(qx, qy, m_per_px, course_deg, free_m, JUMP_MAX_M);
    }
    if (!(m.d_m <= TRACK_STICK_M)) {
        s_prog.sure = false;
        m = best_match(qx, qy, m_per_px, 0, s_n - 1, course_deg, free_m, JUMP_LOST_M);
        if (s_prog.valid && m.d_m > ON_TRACK_M) {        /* riding away, the course says nothing about the way of the route */
            match_t near = match_near(qx, qy, m_per_px, -1, free_m, 0);
            if (near.d_m <= m.d_m + KEEP_M) m = near;
        }
        /* off the route what is done does not count, however near; on it, it does, up to where such a stretch is left */
        if (done_before(along_of(&m)) && m.d_m > (s_prog.behind ? TRACK_STICK_M : ON_TRACK_M)) {
            m = best_to_ride(qx, qy, m_per_px, course_deg, free_m);
            match_t near = match_near(qx, qy, m_per_px, -1, free_m, 0);
            if (!done_before(along_of(&near)) && near.d_m <= m.d_m + KEEP_M) m = near;
        }
    }
    if (heading && along_of(&m) >= s_len_m - ON_TRACK_M) {
        if (another_lap(qx, qy, m_per_px, course_deg, m.d_m, &m)) {
            s_prog.sure = false;
            s_prog.done_m = 0;                           /* all of it is to ride again */
        }
    } else {
        s_prog.again_n = 0;
    }
    const bool on = m.d_m <= ON_TRACK_M;
    const float along = along_of(&m);
    /* a corner, where the course is across for a moment, does not start it again; the other way the lowest place follows */
    if (!on || !s_prog.valid || fabsf(along - s_prog.along_m) > free_m || along < s_prog.redo_m) s_prog.redo_m = along;
    if (heading) {                                       /* standing still says nothing: the counts wait */
        s_prog.along_n = on && m.against == 0 ? s_prog.along_n + 1 : 0;
        const bool ridden = along - s_prog.redo_m >= REDO_M;
        s_prog.against_n = on && m.against == 1 ? s_prog.against_n + 1 : 0;
        if (s_prog.along_n >= SURE_FIXES && (ridden || !done_before(along))) {
            s_prog.sure = true;
            /* the same for a stretch far ahead: only crossed, it does not make what is before it done */
            if (ridden || s_prog.done_m <= 0 || along - s_prog.done_m <= DONE_M) {
                s_prog.done_m = along;
                s_prog.away_m = 0;
            }
        }
        if (s_prog.against_n >= AGAINST_FIXES) s_prog.sure = false;
        /* Its own look at the direction: further than ON_TRACK_M the match may have left it out. Across the route says nothing. */
        float against = against_at(m.seg, course_deg);
        s_prog.right_n = against == 0 ? s_prog.right_n + 1 : 0;
        if (against == 0) s_prog.backwards_n = 0;
        else if (on && against == 1) s_prog.backwards_n++;
        /* on a stretch done long ago the whole route has been searched already: no need to wait */
        if (s_prog.backwards_n >= (done_before(along) ? 1 : BACKWARDS_FIXES)) s_prog.backwards = true;
        if (s_prog.right_n >= SURE_FIXES) s_prog.backwards = false;
    }
    if (m.d_m > TRACK_STICK_M) {                         /* off the route: nothing to say about its direction */
        s_prog.backwards = false;
        s_prog.backwards_n = 0;
    }
    s_prog.seg = m.seg;
    s_prog.along_m = along;
    s_prog.behind = m.d_m <= TRACK_STICK_M && done_before(s_prog.along_m);
    s_prog.off_m = m.d_m;
    s_prog.at_ms = now;
    s_prog.valid = true;
    unlock();
}

bool route_tracked_within(uint32_t ms)
{
    lock();
    bool ok = s_prog.valid && (uint32_t)(esp_timer_get_time() / 1000) - s_prog.at_ms <= ms;
    unlock();
    return ok;
}

bool route_backwards(void)
{
    lock();
    bool back = s_prog.valid && s_prog.backwards;
    unlock();
    return back;
}

bool route_behind(void)
{
    lock();
    bool behind = s_prog.valid && s_prog.behind;
    unlock();
    return behind;
}

bool route_left(float *left_m, float *off_track_m)
{
    lock();
    bool ok = s_prog.valid && s_n >= 2;
    if (ok) {
        /* off the route the place is only the nearest one: further on than the rider can have gone, it is not believed */
        const bool jumped = s_prog.off_m > TRACK_STICK_M && s_prog.done_m > 0 && s_prog.along_m > s_prog.done_m + s_prog.away_m + DONE_M;
        *left_m = fmaxf(0, s_len_m - (s_prog.behind || jumped ? s_prog.done_m : s_prog.along_m));
        if (off_track_m) *off_track_m = s_prog.off_m;
    }
    unlock();
    return ok;
}

bool route_remaining(float *remaining_m, float *off_track_m)
{
    lock();
    bool ok = s_prog.valid && s_n >= 2;
    if (ok) {
        *remaining_m = s_len_m - s_prog.along_m;
        if (*remaining_m < 0) *remaining_m = 0;
        if (off_track_m) *off_track_m = s_prog.off_m;
    }
    unlock();
    return ok;
}

void route_bbox(int32_t *min_lat, int32_t *min_lon, int32_t *max_lat, int32_t *max_lon)
{
    *min_lat = s_min_lat; *min_lon = s_min_lon; *max_lat = s_max_lat; *max_lon = s_max_lon;
}

void route_title(const char *name, char *out, size_t n)
{
    snprintf(out, n, "%s", name);
    if (!ov_vroute_is(name)) return;
    char path[ROUTE_PATH_MAX];
    route_path(name, path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    ov_vroute_head_t h;
    if (ov_vroute_head(f, &h) && h.name[0]) snprintf(out, n, "%s", h.name);
    fclose(f);
}

#define LIST_MAX 64

/* newest first, same date by name; past `max` the oldest drop off */
static void list_add(char names[][ROUTE_NAME_MAX], time_t *when, int *n, int max, const char *name, time_t t)
{
    int pos = 0;
    while (pos < *n && (when[pos] > t || (when[pos] == t && strcmp(names[pos], name) < 0))) pos++;
    if (pos >= max) return;
    int last = *n < max ? *n : max - 1;
    for (int i = last; i > pos; i--) { memcpy(names[i], names[i - 1], ROUTE_NAME_MAX); when[i] = when[i - 1]; }
    strcpy(names[pos], name);
    when[pos] = t;
    if (*n < max) (*n)++;
}

int route_list(char names[][ROUTE_NAME_MAX], int max, int *total)
{
    if (total) *total = 0;
    if (max > LIST_MAX) max = LIST_MAX;
    if (max <= 0) return 0;
    time_t when[LIST_MAX];
    int n = 0, all = 0;
    struct dirent *e;
    DIR *d = opendir(ROUTE_DIR);   /* ours: the file date */
    while (d && (e = readdir(d)) != NULL) {
        size_t l = strlen(e->d_name);
        if (l < 5 || l >= ROUTE_NAME_MAX || strcasecmp(e->d_name + l - 4, ".gpx") != 0) continue;
        char path[ROUTE_PATH_MAX + 1];
        struct stat st;
        char nm[ROUTE_NAME_MAX];
        memcpy(nm, e->d_name, l + 1);   /* l < ROUTE_NAME_MAX, checked above */
        snprintf(path, sizeof path, "%s/%s", ROUTE_DIR, nm);
        list_add(names, when, &n, max, nm, stat(path, &st) == 0 ? st.st_mtime : 0);
        all++;
    }
    if (d) closedir(d);
    d = opendir(SD_MOUNT_POINT "/" OV_VROUTE_DIR);   /* the original firmware's: the date written inside */
    while (d && (e = readdir(d)) != NULL) {
        char nm[ROUTE_NAME_MAX], path[ROUTE_PATH_MAX];
        if (snprintf(nm, sizeof nm, OV_VROUTE_DIR "/%.*s", ROUTE_NAME_MAX, e->d_name) >= (int)sizeof nm || !ov_vroute_is(nm)) continue;
        route_path(nm, path, sizeof path);
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        ov_vroute_head_t h;
        if (ov_vroute_head(f, &h)) { list_add(names, when, &n, max, nm, (time_t)h.created); all++; }
        fclose(f);
    }
    if (d) closedir(d);
    if (total) *total = all;
    return n;
}
