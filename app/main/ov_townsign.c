/* openvelo: see ov_townsign.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "gps.h"
#include "mapview.h"
#include "ov_beep.h"
#include "ov_mapfiles.h"
#include "ov_store.h"
#include "ov_towns.h"
#include "ov_townsign.h"
#include "ride.h"

#define TOWNS_FILE OV_ROOT "/maps/comuni.ovtowns"
#define TOWNS_IT   OV_ROOT "/maps/europe/italy/comuni.ovtowns"
/* room for the towns around the rider, whatever the size of the file; the second size only where the first is not enough */
static const size_t k_room[] = { 256u << 10, 1u << 20 };
#define SIGN_MS    5000

static const char *TAG = "townsign";
static ov_towns_t s_towns;
static ov_town_state_t s_state;
static int s_enabled = -1;          /* -1 = not read yet */
static int s_have = -1;             /* which .ovtowns is in s_towns */
static int32_t s_lat, s_lon;        /* the towns in s_towns are the ones around here */

bool ov_townsign_enabled(void)
{
    if (s_enabled < 0) {
        if (!ov_store_ready()) return true;
        char v = '1';
        s_enabled = !ov_store_load("townsign", &v, 1) || v != '0';
    }
    return s_enabled;
}

void ov_townsign_enable(bool on)
{
    s_enabled = on;
    ov_store_save("townsign", on ? "1" : "0", 1);
}

static void drop(ov_towns_t *t)
{
    free((void *)t->data);
    memset(t, 0, sizeof *t);
}

static bool load_from(const char *path, int32_t lat, int32_t lon, ov_towns_t *t)
{
    drop(t);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    int64_t t0 = esp_timer_get_time();
    char *io = heap_caps_malloc(16u << 10, MALLOC_CAP_SPIRAM);   /* the whole file is scanned: few large reads */
    if (io) setvbuf(f, io, _IOFBF, 16u << 10);
    void *buf = NULL;
    size_t len = 0;
    for (size_t i = 0; i < sizeof k_room / sizeof k_room[0] && !len; i++) {
        free(buf);
        if (!(buf = heap_caps_malloc(k_room[i], MALLOC_CAP_SPIRAM))) break;
        len = ov_towns_window(f, lat, lon, buf, k_room[i]);
    }
    ESP_LOGI(TAG, "%s: %u B kept, %d ms", path, (unsigned)len, (int)((esp_timer_get_time() - t0) / 1000));
    if (len) {   /* give back what the towns did not use */
        void *fit = heap_caps_realloc(buf, len, MALLOC_CAP_SPIRAM);
        if (fit) buf = fit;
    }
    bool ok = len && ov_towns_open(t, buf, len);
    fclose(f);
    free(io);
    if (!ok) {
        ESP_LOGW(TAG, "%s not usable", path);
        free(buf);
    }
    return ok;
}

typedef struct {
    char (*paths)[OV_MAPFILE_PATH];
    int areas;          /* paths[0..areas) are one per map area, then the two comuni.ovtowns */
    int32_t lat, lon;
} search_t;

static bool exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

/* "lombardia.ovtowns" comes with "lombardia.map" */
static void map_of(const char *path, char *out)
{
    snprintf(out, OV_MAPFILE_PATH, "%.*s.map", (int)(strlen(path) - strlen(".ovtowns")), path);
}

/* An area file is read only inside its map (the whole file is scanned). The comuni.ovtowns are
 * last in the list, so they are read only where no area file has the position: their towns may reach past the areas. */
static bool want(void *ctx, int i)
{
    const search_t *s = ctx;
    char map[OV_MAPFILE_PATH];
    if (!exists(s->paths[i])) return false;
    if (i >= s->areas) return true;
    map_of(s->paths[i], map);
    return !exists(map) || ov_mapfile_covers(map, s->lat, s->lon);
}

static bool load_one(void *ctx, int i, ov_towns_t *t)
{
    const search_t *s = ctx;
    return load_from(s->paths[i], s->lat, s->lon, t);
}

/* Reading a file takes most of a second, so it happens in a task of its own and the interface keeps using s_towns. The task
 * owns s_job while s_reading is JOB_RUN, the interface timer owns it otherwise. */
enum { JOB_IDLE, JOB_RUN, JOB_DONE };
static atomic_int s_reading;
static atomic_bool s_stopped;
static struct {
    int32_t lat, lon;
    int have, found;
    bool stale;
    ov_towns_t out;
} s_job;

/* One file per map area (europe/italy/lombardia/lombardia.ovtowns), the one around the rider stays in memory. The list is
 * read once, when the card is there. The older comuni.ovtowns come last: the downloaded one, then the loose one. */
static int find(void)
{
    static char (*paths)[OV_MAPFILE_PATH];
    static int n;
    if (!paths) {
        if (!(paths = malloc((OV_MAPFILE_MAX + 2) * OV_MAPFILE_PATH))) return -1;
        int found = ov_mapfiles_list(OV_ROOT "/maps", ".ovtowns", paths, OV_MAPFILE_MAX);
        for (int i = 0; i < found; i++)
            if (strcmp(strrchr(paths[i], '/') + 1, "comuni.ovtowns")) {
                if (n != i) memmove(paths[n], paths[i], OV_MAPFILE_PATH);
                n++;
            }
        strcpy(paths[n++], TOWNS_IT);
        strcpy(paths[n++], TOWNS_FILE);
    }
    search_t s = { paths, n - 2, s_job.lat, s_job.lon };
    return ov_towns_find(s_job.have, s_job.stale, &s_job.out, n, want, load_one, &s, s_job.lat, s_job.lon);
}

static void read_task(void *arg)
{
    (void)arg;
    s_job.found = find();
    atomic_store(&s_reading, JOB_DONE);
    vTaskDelete(NULL);
}

static void take(void)
{
    if (atomic_load(&s_reading) != JOB_DONE) return;
    if (s_job.found >= 0) {
        drop(&s_towns);
        s_towns = s_job.out;
        memset(&s_job.out, 0, sizeof s_job.out);
        s_have = s_job.found;
        s_lat = s_job.lat;
        s_lon = s_job.lon;
    } else {
        drop(&s_job.out);
        if (s_job.stale) {   /* the file in use cannot be read any more */
            drop(&s_towns);
            s_have = -1;
        }
    }
    atomic_store(&s_reading, JOB_IDLE);
}

/* true if there are towns to look the position up in */
static bool load(int32_t lat, int32_t lon)
{
    static bool searched;
    static int32_t at_lat, at_lon;
    take();
    bool have = s_towns.data != NULL;
    if (atomic_load(&s_reading) != JOB_IDLE || !ov_store_ready()) return have;
    bool stale = s_have >= 0 && have && ov_towns_stale(s_lat, s_lon, lat, lon);
    if (!stale) {
        if (have && ov_towns_at(&s_towns, lat, lon, NULL)) return true;
        /* outside every town in memory: look at the files, again only after about 500 m */
        if (searched && labs((long)(lat - at_lat)) < 5000 && labs((long)(lon - at_lon)) < 5000) return have;
    }
    s_job.lat = lat;
    s_job.lon = lon;
    s_job.have = s_have;
    s_job.stale = stale;
    atomic_store(&s_reading, JOB_RUN);
    if (atomic_load(&s_stopped) || xTaskCreate(read_task, "townsign", 8192, NULL, 2, NULL) != pdPASS) {
        atomic_store(&s_reading, JOB_IDLE);
        return have;
    }
    searched = true;
    at_lat = lat;
    at_lon = lon;
    return have;
}

void ov_townsign_stop(void)
{
    atomic_store(&s_stopped, true);
    for (int i = 0; atomic_load(&s_reading) == JOB_RUN && i < 50; i++) vTaskDelay(pdMS_TO_TICKS(100));
}

void ov_townsign_resume(void)
{
    atomic_store(&s_stopped, false);
}

static void hide_cb(lv_timer_t *t)
{
    mapview_sign_hide();
}

/* The sign shows on the map only. Off the map the last town is kept and shown once the map is on screen;
 * a newer town replaces it. */
static char s_pending[OV_TOWN_NAME];

/* now: the town was entered just now. A sign that comes later, or out of a ride, is silent. */
static void show_pending(bool now)
{
    static lv_timer_t *timer;
    if (!s_pending[0] || !mapview_sign_show(s_pending)) return;
    s_pending[0] = 0;
    if (now && ride_mode() != RIDE_IDLE) ov_beep_alert(OV_TONE_START);
    if (!timer) timer = lv_timer_create(hide_cb, SIGN_MS, NULL);
    lv_timer_reset(timer);
}

static void tick_cb(lv_timer_t *t)
{
    gps_fix_t fix;
    bool now = false;
    gps_get(&fix);
    if (!ov_townsign_enabled()) { s_pending[0] = 0; return; }
    if (fix.valid && (uint32_t)(esp_timer_get_time() / 1000) - fix.last_rx_ms <= 3000 && load((int32_t)(fix.lat * 1e6), (int32_t)(fix.lon * 1e6))) {
        const char *name = ov_towns_update(&s_towns, &s_state, (int32_t)(fix.lat * 1e6), (int32_t)(fix.lon * 1e6));
        if (name) snprintf(s_pending, sizeof s_pending, "%s", name);
        now = name != NULL;
    }
    show_pending(now);
}

void ov_townsign_start(void)
{
    lv_timer_create(tick_cb, 1000, NULL);
}
