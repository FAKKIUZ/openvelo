/* openvelo: see ov_mapnet.h. One task owns the radio from ov_mapnet_start to ov_mapnet_stop; the screens only set what
 * they want and poll the state. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "dbglog.h"
#include "agnss.h"
#include "mapview.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_vfs_fat.h"
#include "ov_conn.h"
#include "ov_mapdl_esp.h"
#include "ov_mapfiles.h"
#include "ov_mapnet.h"
#include "ov_net.h"
#include "ov_newver.h"
#include "ov_store.h"
#include "ov_townsign.h"
#include "ov_update_flash.h"
#include "ov_update_sig.h"
#include "ov_wifi.h"
#include "sdcard.h"
#include "utc.h"

static const char *TAG = "ov_mapnet";
#define MAPS_ROOT OV_ROOT "/maps"
#define JSON_MAX  65536
#define RADIO_WAIT 50     /* x 100 ms: the function used before may still be turning the radio off */
#define JOIN_MS    15000  /* per network */
enum { CMD_NONE, CMD_OPEN, CMD_GET, CMD_UPDATE };

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile ov_mapnet_state_t s_state;
static volatile ov_mapdl_err_t s_err;
static volatile uint32_t s_gen;          /* a task works only while this is still its number */
static volatile bool s_alive;
static volatile uint32_t s_job;          /* changes with every request and every cancel: what is older stops */
static volatile int s_cmd, s_arg;
static volatile uint32_t s_done, s_total;
static char s_ssid[33];
static ov_mapdl_index_t *s_index;        /* PSRAM, kept once allocated: the screens read them */
static ov_mapdl_catalog_t *s_cat;
static ov_update_t *s_update;
static volatile bool s_for_update, s_newer;

static void set_state(uint32_t gen, ov_mapnet_state_t st)
{
    taskENTER_CRITICAL(&s_mux);
    if (gen == s_gen) s_state = st;
    taskEXIT_CRITICAL(&s_mux);
}

/* the outcome of a request, dropped if the rider has asked for something else since */
static void finish(uint32_t gen, uint32_t job, ov_mapnet_state_t st, ov_mapdl_err_t err)
{
    taskENTER_CRITICAL(&s_mux);
    if (gen == s_gen && job == s_job) { s_err = err; s_state = st; }
    taskEXIT_CRITICAL(&s_mux);
}

static bool visiting(void *arg) { return *(const uint32_t *)arg == s_gen; }   /* false: the rider has left the page */

/* networks saved, -1 = the card cannot be read. Not inlined: the copy would stay on the stack for the whole visit. */
static __attribute__((noinline)) int saved(void)
{
    ov_wifi_set_t set;
    return ov_wifi_copy(&set) ? set.n : -1;
}

static bool join_any(uint32_t gen)
{
    if (ov_net_sta_linked()) {   /* the idle link was up */
        snprintf(s_ssid, sizeof s_ssid, "%s", ov_net_sta_ssid());
        return true;
    }
    ov_wifi_set_t set;   /* a copy: the screen may change the list meanwhile */
    if (!ov_wifi_copy(&set)) set.n = 0;
    for (int i = 0; i < set.n && gen == s_gen; i++) {
        const ov_wifi_net_t *n = &set.net[i];
        snprintf(s_ssid, sizeof s_ssid, "%s", n->ssid);
        if (ov_net_sta_join(n->ssid, n->pass, JOIN_MS, visiting, &gen) == ESP_OK) return true;
    }
    s_ssid[0] = 0;
    return false;
}

/* a small file (index, catalog) into memory */
typedef struct { char *p; size_t n; } body_t;
static bool body_begin(void *arg, bool partial) { (void)partial; ((body_t *)arg)->n = 0; return true; }
static bool body_data(void *arg, const void *p, size_t n)
{
    body_t *b = arg;
    if (n > JSON_MAX - b->n) return false;
    memcpy(b->p + b->n, p, n);
    b->n += n;
    return true;
}

static bool read_index(body_t *b)
{
    return ov_mapdl_esp_get(NULL, OV_MAPDL_INDEX_URL, 0, body_begin, body_data, b) &&
           ov_mapdl_parse_index(b->p, b->n, s_index);
}

/* kept on the card: the list of maps says "Aggiornamento disponibile" from it, without the Wi-Fi */
static void keep_catalog(const char *country, const body_t *b)
{
    char path[OV_MAPFILE_PATH], tmp[OV_MAPFILE_PATH + 16];
    int n = snprintf(path, sizeof path, MAPS_ROOT "/%s", country);
    if (n < 0 || n >= (int)sizeof path - 20) return;
    mkdir(MAPS_ROOT, 0775);
    for (char *c = path + strlen(MAPS_ROOT) + 1;; c++) {
        if (*c && *c != '/') continue;
        char was = *c;
        *c = 0;
        mkdir(path, 0775);
        *c = was;
        if (!was) break;
    }
    snprintf(tmp, sizeof tmp, "%s/catalog.tmp", path);
    strcat(path, "/catalog.json");
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    bool ok = fwrite(b->p, 1, b->n, f) == b->n;
    if (fclose(f) != 0 || !ok) { remove(tmp); return; }
    remove(path);
    rename(tmp, path);
}

typedef struct {
    uint32_t gen, job;
} prog_t;

static bool on_progress(void *ctx, uint32_t done, uint32_t total)
{
    const prog_t *p = ctx;
    if (p->job != s_job || p->gen != s_gen) return false;
    s_total = total;
    s_done = done;
    ov_conn_sta_poll();
    return true;
}

static void log_times(void *ctx, const char *name, const ov_mapdl_times_t *t)
{
    (void)ctx;
    ESP_LOGI(TAG, "%s: %u B, connect %u ms, body %u ms (card %u ms), check %u ms", name, (unsigned)t->bytes,
             (unsigned)t->connect, (unsigned)t->body, (unsigned)t->write, (unsigned)t->check);
}

static void download(uint32_t gen, uint32_t job, int area)
{
    const ov_mapdl_area_t *a = &s_cat->area[area];
    uint32_t total = 0;
    for (int i = 0; i < a->n; i++)
        if (!ov_mapdl_have(MAPS_ROOT, a->path, &a->file[i])) total += a->file[i].size;
    s_total = total;
    s_done = 0;
    prog_t p = { .gen = gen, .job = job };
    ov_mapdl_net_t net = { .get = ov_mapdl_esp_get, .progress = on_progress, .times = log_times, .ctx = &p };
    /* ov_mapdl_esp_get takes no context, so the same ctx serves the progress */
    ov_mapdl_err_t e = ov_mapdl_fetch(MAPS_ROOT, s_cat->base, a, &net);
    ESP_LOGI(TAG, "%s: result %d, internal RAM lowest %u B", a->path, (int)e,
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    if (e == OV_MAPDL_OK) finish(gen, job, OV_MAPNET_DONE, e);
    else finish(gen, job, e == OV_MAPDL_STOPPED ? OV_MAPNET_READY : OV_MAPNET_ERROR, e);
}

static ov_mapdl_err_t check_release(uint32_t gen)
{
    ov_mapdl_net_t net = { .get = ov_mapdl_esp_get };
    ov_update_check_t r = ov_update_check(&net, ov_update_sig_ok, esp_app_get_description()->version, s_update);
    ESP_LOGI(TAG, "update check: result %d", (int)r);
    s_newer = r == OV_UPDATE_AVAILABLE;
    if (r == OV_UPDATE_AVAILABLE || r == OV_UPDATE_NONE) {
        uint32_t utc = 0;
        char v[OV_NEWVER_LEN];
        if (!utc_from_network(&utc)) utc = 0;
        if (ov_newver_found(s_update->version, utc) && gen == s_gen) ov_newver_take(esp_app_get_description()->version, v);   /* the page shows it: not announced again on Home */
        return OV_MAPDL_OK;
    }
    return r == OV_UPDATE_NET ? OV_MAPDL_NET : OV_MAPDL_BAD;
}

static void download_release(uint32_t gen, uint32_t job)
{
    s_total = s_update->file.size;
    s_done = 0;
    prog_t p = { .gen = gen, .job = job };
    ov_mapdl_net_t net = { .get = ov_mapdl_esp_get, .progress = on_progress, .times = log_times, .ctx = &p };
    ov_mapdl_err_t e = ov_update_fetch(OV_ROOT, s_update, &net);
    if (e == OV_MAPDL_OK) {   /* "ready to install" is said only of an image that passes every check */
        void *image = heap_caps_malloc(s_update->file.size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        e = image ? ov_update_load(OV_ROOT, s_update, image, s_update->file.size) : OV_MAPDL_DISK;
        free(image);
    }
    ESP_LOGI(TAG, "update %s: result %d", s_update->version, (int)e);
    if (e == OV_MAPDL_OK) finish(gen, job, OV_MAPNET_DONE, e);
    else finish(gen, job, e == OV_MAPDL_STOPPED ? OV_MAPNET_READY : OV_MAPNET_ERROR, e);
}

static bool radio_pause(void *arg)
{
    if (!visiting(arg)) return false;
    vTaskDelay(pdMS_TO_TICKS(100));
    return true;
}

static void worker(void *arg)
{
    uint32_t gen = (uint32_t)(uintptr_t)arg;
    for (;;) {   /* the task of the previous visit may still be turning the radio off */
        taskENTER_CRITICAL(&s_mux);
        bool mine = gen == s_gen, free_ = !s_alive;
        if (mine && free_) s_alive = true;
        taskEXIT_CRITICAL(&s_mux);
        if (!mine) { vTaskDelete(NULL); return; }
        if (free_) break;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    bool claimed = false;
    body_t b = { heap_caps_malloc(JSON_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT), 0 };
    s_err = OV_MAPDL_NET;
    if (!b.p || !s_index || !s_cat || !s_update) goto fail;
    int n = saved();
    if (n < 0) { s_err = OV_MAPDL_CARD; goto fail; }
    if (!n) { set_state(gen, OV_MAPNET_NO_WIFI); goto done; }
    claimed = ov_net_claim_wait(OV_NET_MAPS, RADIO_WAIT, radio_pause, &gen);
    if (!claimed) { s_err = OV_MAPDL_BUSY; goto fail; }
    esp_err_t err = ov_net_sta_on(visiting, &gen);
    if (err == ESP_ERR_TIMEOUT) s_err = OV_MAPDL_BUSY;   /* the idle link has not let go */
    if (err != ESP_OK) goto fail;
    ov_net_sta_fast();
    if (!ov_net_sta_linked()) set_state(gen, OV_MAPNET_CONNECTING);
    if (!join_any(gen)) { set_state(gen, OV_MAPNET_NO_WIFI); goto done; }
    if (s_for_update) {
        uint32_t job = s_job;
        ov_mapdl_err_t e = check_release(gen);
        finish(gen, job, e == OV_MAPDL_OK ? OV_MAPNET_READY : OV_MAPNET_ERROR, e);
    } else {
        set_state(gen, OV_MAPNET_LISTING);
        if (!read_index(&b)) goto fail;
        set_state(gen, OV_MAPNET_READY);
    }
    while (gen == s_gen) {
        ov_conn_sta_poll();
        taskENTER_CRITICAL(&s_mux);
        int cmd = s_cmd, what = s_arg;
        uint32_t job = s_job;
        s_cmd = CMD_NONE;
        taskEXIT_CRITICAL(&s_mux);
        if (cmd == CMD_NONE) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }
        if (!ov_net_sta_linked() && !join_any(gen)) {
            finish(gen, job, OV_MAPNET_ERROR, OV_MAPDL_NET);
            continue;
        }
        if (cmd == CMD_OPEN && what >= 0 && what < s_index->n) {
            const ov_mapdl_country_t *c = &s_index->country[what];
            if (ov_mapdl_esp_get(NULL, c->catalog, 0, body_begin, body_data, &b) && ov_mapdl_parse(b.p, b.n, s_cat)) {
                keep_catalog(c->path, &b);
                finish(gen, job, OV_MAPNET_READY, OV_MAPDL_OK);
            } else {
                finish(gen, job, OV_MAPNET_ERROR, OV_MAPDL_NET);
            }
        } else if (cmd == CMD_GET && what >= 0 && what < s_cat->n_areas) {
            download(gen, job, what);
        } else if (cmd == CMD_UPDATE && s_newer) {
            download_release(gen, job);
        }
    }
    goto done;
fail:
    set_state(gen, OV_MAPNET_ERROR);
done:
    if (claimed) ov_net_end(OV_NET_MAPS);   /* not ours otherwise: another function may be using it */
    free(b.p);
    taskENTER_CRITICAL(&s_mux);
    s_alive = false;
    taskEXIT_CRITICAL(&s_mux);
    vTaskDelete(NULL);
}

static void start(bool for_update);
void ov_mapnet_start(void) { start(false); }
void ov_mapnet_update_start(void) { start(true); }

static void start(bool for_update)
{
    s_for_update = for_update;
    s_newer = false;
    bool linked = ov_net_user() == OV_NET_KEEP && ov_conn_wifi(true, false) >= OV_CONN_LOW;   /* the idle link hands it over */
    if (!s_update) s_update = heap_caps_calloc(1, sizeof *s_update, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_index) s_index = heap_caps_calloc(1, sizeof *s_index, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_cat) s_cat = heap_caps_calloc(1, sizeof *s_cat, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    taskENTER_CRITICAL(&s_mux);
    uint32_t gen = ++s_gen;
    s_cmd = CMD_NONE;
    s_job++;
    s_state = linked && !for_update ? OV_MAPNET_LISTING : OV_MAPNET_CONNECTING;
    taskEXIT_CRITICAL(&s_mux);
    s_ssid[0] = 0;
    if (xTaskCreate(worker, "mapnet", 8192, (void *)(uintptr_t)gen, 4, NULL) != pdPASS) {
        s_err = OV_MAPDL_NET;
        set_state(gen, OV_MAPNET_ERROR);
    }
}

void ov_mapnet_stop(void)
{
    taskENTER_CRITICAL(&s_mux);
    s_gen++;
    s_state = OV_MAPNET_OFF;
    taskEXIT_CRITICAL(&s_mux);
}

static void command(int cmd, int arg, ov_mapnet_state_t st)
{
    taskENTER_CRITICAL(&s_mux);
    s_job++;
    s_arg = arg;
    s_cmd = cmd;
    s_state = st;
    taskEXIT_CRITICAL(&s_mux);
}

void ov_mapnet_open(int country) { command(CMD_OPEN, country, OV_MAPNET_LISTING); }
void ov_mapnet_get(int area) { s_done = 0; command(CMD_GET, area, OV_MAPNET_DOWNLOADING); }
void ov_mapnet_update_get(void) { s_done = 0; command(CMD_UPDATE, 0, OV_MAPNET_DOWNLOADING); }
bool ov_mapnet_update_newer(void) { return s_newer; }
const ov_update_t *ov_mapnet_update(void)
{
    static const ov_update_t none;
    return s_update ? s_update : &none;
}
void ov_mapnet_cancel(void)
{
    taskENTER_CRITICAL(&s_mux);
    s_job++;
    s_cmd = CMD_NONE;
    s_state = OV_MAPNET_READY;
    taskEXIT_CRITICAL(&s_mux);
}

ov_mapnet_state_t ov_mapnet_state(void) { return s_state; }
bool ov_mapnet_busy(void) { return s_alive; }
ov_mapdl_err_t ov_mapnet_error(void) { return s_err; }
const char *ov_mapnet_ssid(void) { return s_ssid; }

const ov_mapdl_index_t *ov_mapnet_index(void)
{
    static const ov_mapdl_index_t none;
    return s_index ? s_index : &none;
}

const ov_mapdl_catalog_t *ov_mapnet_catalog(void)
{
    static const ov_mapdl_catalog_t none;
    return s_cat ? s_cat : &none;
}

void ov_mapnet_progress(uint32_t *done, uint32_t *total)
{
    *done = s_done;
    *total = s_total;
}

uint64_t ov_mapnet_free(void)
{
    uint64_t total = 0, free_ = 0;
    if (!sdcard_info()->mounted || esp_vfs_fat_info(SD_MOUNT_POINT, &total, &free_) != ESP_OK) return 0;
    return free_;
}

bool ov_mapnet_update_install(void)
{
    if (s_state != OV_MAPNET_DONE || !s_newer || !s_update) return false;
    ov_mapnet_stop();
    for (int i = 0; s_alive && i < 100; i++) vTaskDelay(pdMS_TO_TICKS(100));
    uint32_t len = s_update->file.size;
    void *image = NULL;
    ov_mapdl_err_t e = OV_MAPDL_BAD;
    /* the radio stays off and ours until the restart: the idle link must not come up while the flash is written */
    bool claimed = !s_alive && ov_net_claim(OV_NET_MAPS);
    if (s_alive) e = OV_MAPDL_NET;
    else if (!claimed || !ov_net_quiet()) e = OV_MAPDL_BUSY;
    else if (ov_update_flash_ready(len)) {
        image = heap_caps_malloc(len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        e = image ? ov_update_load(OV_ROOT, s_update, image, len) : OV_MAPDL_DISK;
    }
    if (e != OV_MAPDL_OK) {
        ESP_LOGW(TAG, "update not installed: %d", (int)e);
        free(image);
        if (claimed) ov_net_end(OV_NET_MAPS);
        s_err = e;
        s_state = OV_MAPNET_ERROR;
        return false;
    }
    ESP_LOGI(TAG, "installing %s, %u bytes", s_update->version, (unsigned)len);
    mapview_close();
    ov_townsign_stop();
    dbglog_shutdown();
    agnss_card_close();
    sdcard_unmount();
    vTaskDelay(pdMS_TO_TICKS(500));
    if (!ov_update_flash_start(image, len)) esp_restart();   /* the card is closed: only a restart goes on from here */
    for (;;) vTaskDelay(portMAX_DELAY);
}

void ov_mapnet_restart(void)
{
    ov_mapnet_stop();
    for (int i = 0; s_alive && i < 20; i++) vTaskDelay(pdMS_TO_TICKS(100));   /* it is idle after a finished download */
    if (!s_alive && ov_net_claim(OV_NET_MAPS)) ov_net_quiet();   /* the idle link must not come up now; restarts in any case */
    mapview_close();
    ov_townsign_stop();
    dbglog_shutdown();
    agnss_card_close();
    if (!s_alive) sdcard_unmount();
    esp_restart();
}
