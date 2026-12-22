/* openvelo: see ov_totals.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "esp_log.h"
#include "lvgl.h"
#include "board.h"
#include "fitread.h"
#include "ov_home.h"
#include "ov_slot.h"
#include "ov_store.h"
#include "ov_totcache.h"
#include "ov_totals.h"
#include "tracklog.h"

#define MAX_RIDES 256   /* as many as the history looks at */
#define STEP_MS   120
#define HURRY_MS  5
#define CACHE     OV_CONFIG_DIR "/totals.bin"

static ov_totent_t *s_ride;   /* MAX_RIDES entries, PSRAM, taken on first update (10 KB less internal .bss) */
static int s_n;
static lv_timer_t *s_timer;
static bool s_pending, s_hurry, s_logged, s_dirty;   /* dirty: CACHE no longer matches s_ride */
static int s_read;
static uint32_t s_since;

static bool is_fit(const char *n)
{
    size_t l = strlen(n);
    return l > 4 && !strcasecmp(n + l - 4, ".fit");
}

static void show(void)
{
    double m = 0;
    uint64_t ms = 0;
    for (int i = 0; i < s_n; i++) { m += s_ride[i].c.metres; ms += s_ride[i].c.ms; }
    ov_home_set_totals((uint32_t)(m / 1000), (uint32_t)(ms / 60000));
    ov_home_set_history(s_n);
}

static void load_cache(void)
{
    size_t max = ov_totcache_size(MAX_RIDES);
    void *buf = malloc(max);
    ov_totride_t *c = malloc(MAX_RIDES * sizeof *c);
    if (buf && c && ov_store_ready()) {
        int n = ov_totcache_decode(buf, ov_file_read(CACHE, buf, max), c, MAX_RIDES);
        for (s_n = 0; s_n < n; s_n++) s_ride[s_n] = (ov_totent_t){ .c = c[s_n], .read = true };
    }
    free(c);
    free(buf);
}

static void save_cache(void)
{
    if (!s_dirty || !ov_store_dir(OV_CONFIG_DIR)) return;
    void *buf = malloc(ov_totcache_size(s_n));
    ov_totride_t *c = malloc(MAX_RIDES * sizeof *c);
    if (buf && c) {
        for (int i = 0; i < s_n; i++) c[i] = s_ride[i].c;
        if (ov_file_replace(CACHE, buf, ov_totcache_encode(c, s_n, buf))) s_dirty = false;
        else ESP_LOGW("totals", "cache not saved");
    }
    free(c);
    free(buf);
}

static void finish(void)
{
    s_pending = false;
    show();
    save_cache();
    if (s_read || !s_logged) ESP_LOGI("totals", "%d rides, %d read, %u ms", s_n, s_read, (unsigned)lv_tick_elaps(s_since));
    s_logged = true;
}

static void step_cb(lv_timer_t *t)
{
    for (int i = 0; i < s_n; i++) {
        ov_totent_t *r = &s_ride[i];
        if (r->read) continue;
        char path[300];
        snprintf(path, sizeof path, "%s/%s", r->c.vendor ? SD_MOUNT_POINT "/FITS/FIT" : TRACKLOG_DIR, r->c.name);
        fit_summary_t sum;
        r->c.metres = 0;
        r->c.ms = 0;
        r->c.ok = (r->c.vendor ? fitread_vendor_summary(path, &sum) : fitread_file(path, NULL, NULL, &sum)) == ESP_OK;
        if (r->c.ok) {
            if (sum.distance_m > 0) r->c.metres = sum.distance_m;
            r->c.ms = sum.timer_ms ? sum.timer_ms : sum.elapsed_ms;
            s_dirty = true;
        }
        r->read = true;
        s_read++;
        return;
    }
    lv_timer_pause(t);
    finish();
}

static void scan_dir(const char *dir, bool vendor, const char *rec)
{
    struct dirent *e;
    DIR *d = opendir(dir);
    while (d && (e = readdir(d)) != NULL) {
        if (!is_fit(e->d_name)) continue;
        if (rec && !strcmp(e->d_name, rec + 1)) continue;
        char path[300];
        struct stat st;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (stat(path, &st)) continue;
        ov_totcache_see(s_ride, &s_n, MAX_RIDES, e->d_name, vendor, (uint32_t)st.st_size);
    }
    if (d) closedir(d);
}

void ov_totals_update(void)
{
    if (!s_ride) {
        s_ride = calloc(MAX_RIDES, sizeof *s_ride);
        if (!s_ride) return;
        load_cache();
    }
    const char *rec = tracklog_active() ? strrchr(tracklog_filename(), '/') : NULL;
    for (int i = 0; i < s_n; i++) s_ride[i].seen = false;
    scan_dir(TRACKLOG_DIR, false, rec);
    scan_dir(SD_MOUNT_POINT "/FITS/FIT", true, NULL);
    if (ov_totcache_sweep(s_ride, &s_n)) s_dirty = true;
    bool unread = false;
    for (int i = 0; i < s_n; i++) unread |= !s_ride[i].read;
    if (!s_pending) {   /* a second look while reading belongs to the same round in the log */
        s_read = 0;
        s_since = lv_tick_get();
    }
    if (!unread) {
        if (s_timer) lv_timer_pause(s_timer);
        finish();
        return;
    }
    s_pending = true;
    if (!s_timer) s_timer = lv_timer_create(step_cb, s_hurry ? HURRY_MS : STEP_MS, NULL);
    lv_timer_resume(s_timer);
}

bool ov_totals_done(void) { return !s_pending; }

void ov_totals_hurry(bool on)
{
    s_hurry = on;
    if (s_timer) lv_timer_set_period(s_timer, on ? HURRY_MS : STEP_MS);
}
