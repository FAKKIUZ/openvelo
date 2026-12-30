/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "config.h"
#include "gps.h"
#include "mapfile.h"
#include "mapview.h"
#include "ov_back.h"
#include "ov_mapfiles.h"
#include "ov_profile.h"
#include "ov_router.h"
#include "ov_store.h"
#include "ov_turns.h"
#include "ride.h"
#include "route.h"

#define MAPS_DIR   OV_ROOT "/maps"
#define PTS        600
#define LEAVE_S    5         /* seconds further than OV_BACK_LEAVE_M from the track: compute */
#define ASTRAY_M   40.0f     /* this far from the computed line: compute again */

static SemaphoreHandle_t s_mtx;
static int32_t *s_x, *s_y;             /* the line, PTS of them */
static float *s_cum;
static size_t s_n;
static uint32_t s_gen;
static float s_left, s_angle, s_turn_m;
static char s_name[OV_TURN_NAME];
static volatile bool s_behind;         /* the line starts behind the rider; written by the task */
static ov_turn_t s_turn;               /* the next turn, searched once and kept until it is passed */
static char s_turn_name[OV_TURN_NAME];
static uint32_t s_turn_gen;            /* line it belongs to */
static bool s_turn_ok;
static volatile uint32_t s_arrived;      /* bumps each time the rider is back on the track after being off it */
static volatile ov_back_fail_t s_fail;   /* written by the task, read by the strip */

bool ov_back_active(void) { return s_n >= 2; }
uint32_t ov_back_generation(void) { return s_gen; }
uint32_t ov_back_arrived(void) { return s_arrived; }

ov_back_fail_t ov_back_fail(void) { return s_fail; }

const char *ov_back_fail_text(ov_back_fail_t why)
{
    switch (why) {
    case OV_BACK_OK: return "";
    case OV_BACK_NO_ROADS_FILE: return "Mancano le strade per il rientro";
    case OV_BACK_NO_ROAD: return "Nessuna strada vicina";
    default: return "Rientro non disponibile";
    }
}

void ov_back_lock(void) { if (s_mtx) xSemaphoreTake(s_mtx, portMAX_DELAY); }
void ov_back_unlock(void) { if (s_mtx) xSemaphoreGive(s_mtx); }

size_t ov_back_points(const int32_t **x20, const int32_t **y20)
{
    *x20 = s_x;
    *y20 = s_y;
    return s_n;
}

bool ov_back_info(float *left_m, float *angle, float *turn_m, char *name)
{
    ov_back_lock();
    bool ok = s_n >= 2;
    *left_m = s_left;
    *angle = s_angle;
    *turn_m = s_turn_m;
    strcpy(name, s_name);
    ov_back_unlock();
    return ok;
}

bool ov_back_behind(void) { return s_behind; }

bool ov_back_enabled(void) { return !config_get()->rejoin_off; }

static void clear(void)
{
    if (!s_n) return;
    ov_back_lock();
    s_n = 0;
    s_gen++;
    ov_back_unlock();
}

/* The part of the route between from_m and to_m (the points around them included), as points for the router. Free with heap_caps_free. */
static ov_pt_t *ahead(float from_m, float to_m, size_t *count)
{
    const int32_t *x, *y, *ele;
    const float *cum;
    route_lock();
    size_t n = route_points(&x, &y), first = 0;
    route_profile(&cum, &ele);
    while (first + 1 < n && cum[first] < from_m) first++;
    size_t end = first;
    while (end + 1 < n && cum[end] < to_m) end++;
    end++;                                     /* one past the last point */
    ov_pt_t *p = n && end > first ? heap_caps_malloc((end - first) * sizeof *p, MALLOC_CAP_SPIRAM) : NULL;
    n = end;
    /* under the lock only copy the pixels (lat holds x, lon holds y for now); the trigonometry runs after the unlock,
     * so the GPS task and the progress card do not wait for it */
    for (size_t i = first; p && i < n; i++) p[i - first] = (ov_pt_t){ x[i], y[i] };
    route_unlock();
    for (size_t i = 0; p && i < n - first; i++) {
        int32_t px = p[i].lat, py = p[i].lon;
        p[i] = (ov_pt_t){ (int32_t)lround(mapfile_py_to_lat(py, 20) * 1e6), (int32_t)lround(mapfile_px_to_lon(px, 20) * 1e6) };
    }
    *count = p ? n - first : 0;
    return p;
}

static int compute(ov_router_t *r, const gps_fix_t *fix, float from_m)
{
    ov_pt_t *out = heap_caps_malloc(PTS * sizeof *out, MALLOC_CAP_SPIRAM);
    float len = 0, lo, hi;
    int got = 0;
    ov_back_window(from_m, &lo, &hi);
    /* first only the stretch near where the route was followed; if that fails (not for lack of a road), all of it from there on */
    for (int pass = 0; pass < 2 && out; pass++) {
        size_t n;
        ov_pt_t *track = ahead(pass ? from_m : lo, pass ? INFINITY : hi, &n);
        got = track ? ov_router_back(r, (ov_pt_t){ (int32_t)lround(fix->lat * 1e6), (int32_t)lround(fix->lon * 1e6) },
                                     fix->speed_kmh > 3 ? fix->course_deg : -1, track, n, ov_profile(ov_profile_current())->type, out, PTS, &len)
                    : 0;
        heap_caps_free(track);
        if (got >= 2 || got == OV_ROUTER_NO_ROAD || hi >= route_length_m()) break;   /* nothing wider to try when the window reaches the end */
    }
    s_fail = got >= 2 ? OV_BACK_OK : got == OV_ROUTER_NO_ROAD ? OV_BACK_NO_ROAD : OV_BACK_OTHER;
    if (got >= 2) {
        float m_per_px = (float)(156543.03392 * cos(fix->lat * M_PI / 180.0) / (1 << 20));
        ov_back_lock();
        for (int i = 0; i < got; i++) {
            s_x[i] = (int32_t)mapfile_lon_to_px(out[i].lon * 1e-6, 20);
            s_y[i] = (int32_t)mapfile_lat_to_py(out[i].lat * 1e-6, 20);
            s_cum[i] = i ? s_cum[i - 1] + hypotf((float)(s_x[i] - s_x[i - 1]), (float)(s_y[i] - s_y[i - 1])) * m_per_px : 0;
        }
        s_n = (size_t)got;
        s_left = s_cum[got - 1];
        s_angle = 0;
        s_behind = false;
        s_turn_m = -1;
        s_name[0] = 0;
        s_gen++;
        ov_back_unlock();
    } else {
        clear();
    }
    heap_caps_free(out);
    return got;
}

/* One .ovroads open at a time: the one that worked last, else the others whose rectangle holds the rider
 * (rectangles of neighbouring regions overlap, so a file may hold the position and not its roads). */
typedef struct {
    ov_router_t **roads;
    char *open_path;
    const gps_fix_t *fix;
    float from_m;
} try_ctx_t;

static int try_file(const char *path, void *arg)
{
    try_ctx_t *c = arg;
    if (!*c->roads || strcmp(path, c->open_path)) {
        ov_router_close(*c->roads);
        *c->roads = ov_router_open(path);
        if (!*c->roads) return OV_ROUTER_ERROR;
        strcpy(c->open_path, path);
    }
    return compute(*c->roads, c->fix, c->from_m);
}

/* Returns how many files were tried. */
static int find_way(ov_router_t **roads, char *open_path, const gps_fix_t *fix, float from_m)
{
    int n = 0, tried = 0, got = 0;
    char (*paths)[OV_MAPFILE_PATH] = malloc(OV_MAPFILE_MAX * OV_MAPFILE_PATH);
    if (paths) n = ov_mapfiles_list(MAPS_DIR, ".ovroads", paths, OV_MAPFILE_MAX);
    ov_pt_t here = { (int32_t)lround(fix->lat * 1e6), (int32_t)lround(fix->lon * 1e6) };
    try_ctx_t c = { roads, open_path, fix, from_m };
    if (n) got = ov_router_each(paths[0], OV_MAPFILE_PATH, n, here, *roads ? open_path : "", try_file, &c, &tried);
    if (got < 2) {
        s_fail = paths && !n ? OV_BACK_NO_ROADS_FILE : got == OV_ROUTER_NO_ROAD ? OV_BACK_NO_ROAD : OV_BACK_OTHER;
        clear();
    }
    free(paths);
    return tried;
}

/* Where the rider is on the line: metres along it and how far from it. Only this task writes the line. */
static void locate(const gps_fix_t *fix, float *along, float *off)
{
    float qx = (float)mapfile_lon_to_px(fix->lon, 20), qy = (float)mapfile_lat_to_py(fix->lat, 20);
    float m_per_px = (float)(156543.03392 * cos(fix->lat * M_PI / 180.0) / (1 << 20));
    float best = INFINITY;
    for (size_t i = 0; i + 1 < s_n; i++) {
        float ax = s_x[i] - qx, ay = s_y[i] - qy, dx = (float)(s_x[i + 1] - s_x[i]), dy = (float)(s_y[i + 1] - s_y[i]);
        float l2 = dx * dx + dy * dy, t = l2 > 0 ? fminf(1, fmaxf(0, -(ax * dx + ay * dy) / l2)) : 0;
        float d = hypotf(ax + t * dx, ay + t * dy);
        if (d < best) { best = d; *along = s_cum[i] + t * (s_cum[i + 1] - s_cum[i]); }
    }
    *off = best * m_per_px;
}

/* The first turn of the line after `along` that is at a junction (a bend of one road is not a turn). */
static bool next_turn(float along)
{
    static ov_arms_t arms;
    if (s_turn_gen == s_gen && (!s_turn_ok || s_turn.at_m >= along - 10)) return s_turn_ok;
    s_turn_gen = s_gen;
    s_turn_ok = false;
    s_turn_name[0] = 0;
    float from = along;
    for (int i = 0; i < 24 && ov_turn_next(s_x, s_y, s_cum, s_n, from, s_cum[s_n - 1], &s_turn); i++) {
        memset(&arms, 0, sizeof arms);
        if (!mapview_arms(mapfile_py_to_lat(s_y[s_turn.index], 20), mapfile_px_to_lon(s_x[s_turn.index], 20), &arms)) {
            s_turn_ok = true;
        } else if (ov_arms_junction(&arms)) {
            snprintf(s_turn_name, sizeof s_turn_name, "%s", ov_arms_name(&arms, s_turn.out));
            s_turn_ok = true;
        }
        if (s_turn_ok) break;
        from = s_turn.at_m + 30;
    }
    return s_turn_ok;
}

static void guide(const gps_fix_t *fix, float along)
{
    bool behind = s_behind;
    float turn_m = -1;
    bool turn = next_turn(along);
    if (turn) turn_m = fmaxf(0, s_turn.at_m - along);
    size_t a = 0, b;                          /* the line, about 30 m ahead, against the course */
    while (a + 2 < s_n && s_cum[a + 1] <= along) a++;
    for (b = a + 1; b + 1 < s_n && s_cum[b] < along + 30; b++) {}
    float bearing = atan2f((float)(s_x[b] - s_x[a]), (float)(s_y[a] - s_y[b])) * 57.29578f;
    float angle = ov_back_arrow(fix->speed_kmh, remainderf(bearing - fix->course_deg, 360.0f), turn_m, s_turn.angle, s_angle, &behind);
    if (behind) turn = false;                 /* first the way round: that turn is told later */
    ov_back_lock();
    s_left = fmaxf(0, s_cum[s_n - 1] - along);
    s_angle = angle;
    s_behind = behind;
    s_turn_m = turn ? turn_m : -1;
    strcpy(s_name, turn ? s_turn_name : "");
    ov_back_unlock();
}

static void back_task(void *arg)
{
    (void)arg;
    ov_router_t *roads = NULL;
    static char roads_path[OV_MAPFILE_PATH];
    uint32_t gen = 0, wait = 0;
    float on_m = 0;            /* metres of the route done when it was last followed */
    int out_s = 0;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        gps_fix_t fix;
        gps_get(&fix);
        float remaining, off;
        bool fresh = fix.valid && (uint32_t)(esp_timer_get_time() / 1000) - fix.last_rx_ms < 3000;
        if (route_generation() != gen) { gen = route_generation(); on_m = 0; out_s = 0; s_fail = OV_BACK_OK; clear(); }
        if (ride_mode() == RIDE_IDLE || !route_loaded()) { out_s = 0; on_m = 0; s_fail = OV_BACK_OK; clear(); continue; }
        if (!fresh || !route_remaining(&remaining, &off)) continue;   /* keep what is shown */
        const ov_back_where_t where = ov_back_where(off, route_behind(), route_backwards(), s_n > 0);
        if (where == OV_BACK_HOME) { out_s = 0; s_fail = OV_BACK_OK; clear(); continue; }   /* on_m stays where the route was followed */
        if (where == OV_BACK_ON_ROUTE) {
            if (off <= OV_BACK_ON_M && ov_back_enabled() && (s_n || out_s >= OV_BACK_OFF_STRIP_S)) s_arrived++;   /* was off: a line was shown, or the strip */
            on_m = fmaxf(0, route_length_m() - remaining - 50);
            out_s = 0;
            s_fail = OV_BACK_OK;
            clear();
            continue;
        }
        if (!ov_back_enabled()) { out_s = 0; s_fail = OV_BACK_OK; clear(); continue; }   /* setting off: nothing computed (on_m keeps following the track) */
        if (wait) wait--;
        float along = 0, astray = 0;
        if (s_n) locate(&fix, &along, &astray);
        else if (++out_s < LEAVE_S) continue;
        if (!s_n || astray > ASTRAY_M) {
            if (wait) continue;
            wait = 10;                                  /* not more often than every 10 s */
            int tried = find_way(&roads, roads_path, &fix, on_m);
            if (!s_n) {
                if (tried > 1) wait = 10u * (tried < 6 ? tried : 6);   /* every file failed: each one costs a search */
                continue;
            }
            locate(&fix, &along, &astray);
        }
        guide(&fix, along);
    }
}

void ov_back_start(void)
{
    s_x = heap_caps_malloc(PTS * sizeof *s_x, MALLOC_CAP_SPIRAM);
    s_y = heap_caps_malloc(PTS * sizeof *s_y, MALLOC_CAP_SPIRAM);
    s_cum = heap_caps_malloc(PTS * sizeof *s_cum, MALLOC_CAP_SPIRAM);
    s_mtx = xSemaphoreCreateMutex();
    if (s_x && s_y && s_cum && s_mtx) xTaskCreate(back_task, "ov_back", 8192, NULL, 2, NULL);
}
