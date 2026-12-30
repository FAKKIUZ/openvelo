/* SPDX-License-Identifier: GPL-3.0-or-later
 * The router is compiled a second time in here, under other names and with counted reads: ov_router.c stays as it is,
 * and what is measured is its code. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_timer.h"
#else
#include <time.h>
#endif

static struct { uint32_t reads, bytes, psram_low; int64_t io_us; } s_io;

static int64_t now_us(void)
{
#ifdef ESP_PLATFORM
    return esp_timer_get_time();
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
#endif
}

static size_t counted_read(void *p, size_t size, size_t n, FILE *f)
{
    int64_t t = now_us();
    size_t got = fread(p, size, n, f);
    s_io.io_us += now_us() - t;
    s_io.reads++;
    s_io.bytes += (uint32_t)(size * got);
#ifdef ESP_PLATFORM
    uint32_t left = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    if (!s_io.psram_low || left < s_io.psram_low) s_io.psram_low = left;
#endif
    return got;
}

static int counted_seek(FILE *f, long at, int whence)
{
    int64_t t = now_us();
    int r = fseek(f, at, whence);
    s_io.io_us += now_us() - t;
    return r;
}

#define ov_router_open   probe_router_open
#define ov_router_close  probe_router_close
#define ov_router_covers probe_router_covers
#define ov_router_each   probe_router_each
#define ov_router_back   probe_router_back
#define ov_road_cost     probe_road_cost
#define fread counted_read
#define fseek counted_seek
#include "ov_router.c"
#undef fread
#undef fseek
#include "ov_routeprobe.h"

float ov_routeprobe_straight(ov_pt_t a, ov_pt_t b)
{
    float m_lon = M_LAT * cosf((float)a.lat * 1e-6f * 0.01745329f);
    return hypotf((float)(a.lat - b.lat) * M_LAT, (float)(a.lon - b.lon) * m_lon);
}

void ov_routeprobe_run(const char *path, ov_pt_t from, ov_pt_t to, int profile, ov_routeprobe_t *out)
{
    enum { PTS = 600 };                         /* as ov_back.c */
    memset(out, 0, sizeof *out);
    out->result = OV_ROUTER_ERROR;
    int64_t t0 = now_us();
    ov_pt_t *line = BIG_ALLOC(PTS * sizeof *line);
    ov_router_t *r = line ? ov_router_open(path) : NULL;
    if (!r) goto done;
    r->m_lon = M_LAT * cosf((float)to.lat * 1e-6f * 0.01745329f);
    snap_t s = { 0 };
    snap(r, to, &s, line);                      /* line: only as the 260 points snap() works in */
    out->open_us = now_us() - t0;
    if (s.node < 0) { out->result = OV_ROUTER_NO_ROAD; goto done; }
    for (int i = 0; i < CACHE_TILES; i++) drop(r, &r->cache[i]);
    memset(&s_io, 0, sizeof s_io);
    t0 = now_us();
    out->result = ov_router_back(r, from, -1, &s.foot, 1, profile, line, PTS, &out->len_m);
    out->total_us = now_us() - t0;
    out->nodes = r->nvisit;
    out->reads = s_io.reads;
    out->bytes = s_io.bytes;
    out->io_us = s_io.io_us;
    out->psram_low = s_io.psram_low;
done:
    ov_router_close(r);
    free(line);
}

void ov_routeprobe_print(FILE *f, const char *name, int profile, float straight_m, const ov_routeprobe_t *p)
{
    fprintf(f, "ROUTE %s profile=%d straight_m=%.0f result=%d len_m=%.0f nodes=%lu reads=%lu kb=%lu total_ms=%ld io_ms=%ld open_ms=%ld psram_low=%lu\n",
            name, profile, (double)straight_m, p->result, (double)p->len_m, (unsigned long)p->nodes, (unsigned long)p->reads,
            (unsigned long)(p->bytes / 1024), (long)(p->total_us / 1000), (long)(p->io_us / 1000), (long)(p->open_us / 1000),
            (unsigned long)p->psram_low);
}

/* Public places in the province of Bergamo: the plain with the town, and a valley. */
const ov_routeprobe_case_t ov_routeprobe_cases[] = {
    { "town-2km",    { 45690500, 9675000 }, { 45704000, 9662500 } },
    { "town-5km",    { 45690500, 9675000 }, { 45660000, 9628000 } },
    { "town-10km",   { 45690500, 9675000 }, { 45610000, 9617000 } },
    { "valley-2km",  { 45793800, 9665700 }, { 45812000, 9661500 } },
    { "valley-5km",  { 45793800, 9665700 }, { 45836000, 9638000 } },
    { "valley-10km", { 45793800, 9665700 }, { 45882000, 9648000 } },
};
const int ov_routeprobe_ncases = sizeof ov_routeprobe_cases / sizeof *ov_routeprobe_cases;

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ov_mapfiles.h"
#include "ov_store.h"

static volatile bool s_running;
static char s_args[128];

/* Every file whose rectangle holds the start, until one has a road there: as find_way() in ov_back.c. */
static void run_case(char (*paths)[OV_MAPFILE_PATH], int n, const char *name, ov_pt_t from, ov_pt_t to, int profile)
{
    bool any = false;
    for (int i = 0; i < n; i++) {
        if (!ov_router_covers(paths[i], from)) continue;
        any = true;
        ov_routeprobe_t p;
        ov_routeprobe_run(paths[i], from, to, profile, &p);
        printf("ROUTE_FILE %s\n", paths[i]);
        ov_routeprobe_print(stdout, name, profile, ov_routeprobe_straight(from, to), &p);
        if (p.result != OV_ROUTER_NO_ROAD) break;
    }
    if (!any) printf("ROUTE %s no .ovroads file holds the start\n", name);
    vTaskDelay(pdMS_TO_TICKS(200));
}

static void probe_task(void *arg)
{
    (void)arg;
    char (*paths)[OV_MAPFILE_PATH] = malloc(OV_MAPFILE_MAX * OV_MAPFILE_PATH);
    int n = paths ? ov_mapfiles_list(OV_ROOT "/maps", ".ovroads", paths, OV_MAPFILE_MAX) : 0;
    printf("ROUTE_START files=%d psram_free=%u internal_free=%u\n", n, (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    double a, b, c, d;
    int profile = 0;
    if (sscanf(s_args, "%lf %lf %lf %lf %d", &a, &b, &c, &d, &profile) >= 4)
        run_case(paths, n, "manual", (ov_pt_t){ (int32_t)lround(a * 1e6), (int32_t)lround(b * 1e6) },
                 (ov_pt_t){ (int32_t)lround(c * 1e6), (int32_t)lround(d * 1e6) }, profile);
    else
        for (profile = 0; profile <= 2; profile += 2)       /* road and mtb: the two extremes of the cost table */
            for (int i = 0; i < ov_routeprobe_ncases; i++)
                run_case(paths, n, ov_routeprobe_cases[i].name, ov_routeprobe_cases[i].from, ov_routeprobe_cases[i].to, profile);
    free(paths);
    printf("ROUTE_END stack_free=%u\n", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    s_running = false;
    vTaskDelete(NULL);
}

bool ov_routeprobe_command(const char *args)
{
    double v[4];
    int profile = 0;
    if (s_running || !args || strlen(args) >= sizeof s_args) return false;
    if (strcmp(args, "bench") && (sscanf(args, "%lf %lf %lf %lf %d", &v[0], &v[1], &v[2], &v[3], &profile) < 4
                                  || fabs(v[0]) > 90 || fabs(v[2]) > 90 || fabs(v[1]) > 180 || fabs(v[3]) > 180
                                  || profile < 0 || profile > 3)) return false;
    strcpy(s_args, args);
    s_running = true;
    if (xTaskCreate(probe_task, "routeprobe", 8192, NULL, 2, NULL) != pdPASS) { s_running = false; return false; }
    return true;
}
#endif
