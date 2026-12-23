/* openvelo: see ov_mapnet.h. One task owns the radio from ov_mapnet_start to ov_mapnet_stop; the screens only set what
 * they want and poll the state. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "dbglog.h"
#include "mapview.h"
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_vfs_fat.h"
#include "esp_wifi.h"
#include "ov_conn.h"
#include "ov_mapdl_esp.h"
#include "ov_mapfiles.h"
#include "ov_mapnet.h"
#include "ov_net.h"
#include "ov_store.h"
#include "ov_townsign.h"
#include "ov_update_flash.h"
#include "ov_update_sig.h"
#include "ov_wifi.h"
#include "sdcard.h"

static const char *TAG = "ov_mapnet";
#define MAPS_ROOT OV_ROOT "/maps"
#define JSON_MAX  65536
#define RADIO_WAIT 50     /* x 100 ms: the function used before may still be turning the radio off */
#define GOT_IP    BIT0
#define LOST_LINK BIT1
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

static void net_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)data;
    EventGroupHandle_t ev = arg;
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupClearBits(ev, LOST_LINK);
        xEventGroupSetBits(ev, GOT_IP);
        ov_conn_sta_up();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(ev, GOT_IP);
        xEventGroupSetBits(ev, LOST_LINK);
        ov_conn_wifi_down();
    }
}

static bool join(EventGroupHandle_t ev, uint32_t gen, const ov_wifi_net_t *n)
{
    wifi_config_t cfg = {0};
    memcpy(cfg.sta.ssid, n->ssid, strlen(n->ssid));
    memcpy(cfg.sta.password, n->pass, strlen(n->pass));
    cfg.sta.pmf_cfg.capable = true;
    if (esp_wifi_set_config(WIFI_IF_STA, &cfg) != ESP_OK) return false;
    xEventGroupClearBits(ev, GOT_IP | LOST_LINK);
    if (esp_wifi_connect() != ESP_OK) return false;
    for (int i = 0; i < 60 && gen == s_gen; i++) {   /* 15 s */
        EventBits_t b = xEventGroupWaitBits(ev, GOT_IP | LOST_LINK, pdFALSE, pdFALSE, pdMS_TO_TICKS(250));
        if (b & GOT_IP) return true;
        if (b & LOST_LINK) break;
    }
    esp_wifi_disconnect();
    vTaskDelay(pdMS_TO_TICKS(300));
    return false;
}

static bool join_any(EventGroupHandle_t ev, uint32_t gen)
{
    for (int i = 0; i < ov_wifi_count() && gen == s_gen; i++) {
        const ov_wifi_net_t *n = ov_wifi_get(i);
        if (!n) continue;
        snprintf(s_ssid, sizeof s_ssid, "%s", n->ssid);
        if (join(ev, gen, n)) return true;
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

static void download(uint32_t gen, uint32_t job, int area)
{
    const ov_mapdl_area_t *a = &s_cat->area[area];
    uint32_t total = 0;
    for (int i = 0; i < a->n; i++)
        if (!ov_mapdl_have(MAPS_ROOT, a->path, &a->file[i])) total += a->file[i].size;
    s_total = total;
    s_done = 0;
    prog_t p = { .gen = gen, .job = job };
    ov_mapdl_net_t net = { .get = ov_mapdl_esp_get, .progress = on_progress, .ctx = &p };
    /* ov_mapdl_esp_get takes no context, so the same ctx serves the progress */
    ov_mapdl_err_t e = ov_mapdl_fetch(MAPS_ROOT, s_cat->base, a, &net);
    ESP_LOGI(TAG, "%s: result %d, internal RAM lowest %u B", a->path, (int)e,
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    if (e == OV_MAPDL_OK) finish(gen, job, OV_MAPNET_DONE, e);
    else finish(gen, job, e == OV_MAPDL_STOPPED ? OV_MAPNET_READY : OV_MAPNET_ERROR, e);
}

static ov_mapdl_err_t check_release(void)
{
    ov_mapdl_net_t net = { .get = ov_mapdl_esp_get };
    ov_update_check_t r = ov_update_check(&net, ov_update_sig_ok, esp_app_get_description()->version, s_update);
    ESP_LOGI(TAG, "update check: result %d", (int)r);
    s_newer = r == OV_UPDATE_AVAILABLE;
    if (r == OV_UPDATE_AVAILABLE || r == OV_UPDATE_NONE) return OV_MAPDL_OK;
    return r == OV_UPDATE_NET ? OV_MAPDL_NET : OV_MAPDL_BAD;
}

static void download_release(uint32_t gen, uint32_t job)
{
    s_total = s_update->file.size;
    s_done = 0;
    prog_t p = { .gen = gen, .job = job };
    ov_mapdl_net_t net = { .get = ov_mapdl_esp_get, .progress = on_progress, .ctx = &p };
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

static bool radio_pause(void *arg)   /* false: the rider has left the page */
{
    if (*(const uint32_t *)arg != s_gen) return false;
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
    bool claimed = false, own_loop = false, initialized = false, started = false;
    esp_netif_t *netif = NULL;
    esp_event_handler_instance_t ip_h = NULL, lost_h = NULL;
    EventGroupHandle_t ev = xEventGroupCreate();
    body_t b = { heap_caps_malloc(JSON_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT), 0 };
    s_err = OV_MAPDL_NET;
    if (!ev || !b.p || !s_index || !s_cat || !s_update) goto fail;
    if (!ov_wifi_count()) { set_state(gen, OV_MAPNET_NO_WIFI); goto done; }
    claimed = ov_net_claim_wait(OV_NET_MAPS, RADIO_WAIT, radio_pause, &gen);
    if (!claimed) { s_err = OV_MAPDL_BUSY; goto fail; }
    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) goto fail;
    err = esp_event_loop_create_default();
    if (err == ESP_OK) own_loop = true;
    else if (err != ESP_ERR_INVALID_STATE) goto fail;
    netif = esp_netif_create_default_wifi_sta();
    if (!netif) goto fail;
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&init) != ESP_OK) goto fail;
    initialized = true;
    if (esp_wifi_set_storage(WIFI_STORAGE_RAM) != ESP_OK || esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK ||
        esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, net_event, ev, &ip_h) != ESP_OK ||
        esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, net_event, ev, &lost_h) != ESP_OK ||
        esp_wifi_start() != ESP_OK) goto fail;
    started = true;
    esp_wifi_set_ps(WIFI_PS_NONE);
    if (!join_any(ev, gen)) { set_state(gen, OV_MAPNET_NO_WIFI); goto done; }
    if (s_for_update) {
        uint32_t job = s_job;
        ov_mapdl_err_t e = check_release();
        finish(gen, job, e == OV_MAPDL_OK ? OV_MAPNET_READY : OV_MAPNET_ERROR, e);
    } else {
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
        if (!(xEventGroupGetBits(ev) & GOT_IP) && !join_any(ev, gen)) {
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
    if (started) esp_wifi_stop();
    if (claimed) ov_conn_wifi_down();
    if (ip_h) esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, ip_h);
    if (lost_h) esp_event_handler_instance_unregister(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, lost_h);
    if (initialized) esp_wifi_deinit();
    if (netif) esp_netif_destroy_default_wifi(netif);
    if (own_loop) esp_event_loop_delete_default();
    if (ev) vEventGroupDelete(ev);
    free(b.p);
    if (claimed) ov_net_release(OV_NET_MAPS);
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
    if (!s_update) s_update = heap_caps_calloc(1, sizeof *s_update, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_index) s_index = heap_caps_calloc(1, sizeof *s_index, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_cat) s_cat = heap_caps_calloc(1, sizeof *s_cat, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    taskENTER_CRITICAL(&s_mux);
    uint32_t gen = ++s_gen;
    s_cmd = CMD_NONE;
    s_job++;
    s_state = OV_MAPNET_CONNECTING;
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
    if (s_alive) e = OV_MAPDL_NET;
    else if (ov_update_flash_ready(len)) {
        image = heap_caps_malloc(len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        e = image ? ov_update_load(OV_ROOT, s_update, image, len) : OV_MAPDL_DISK;
    }
    if (e != OV_MAPDL_OK) {
        ESP_LOGW(TAG, "update not installed: %d", (int)e);
        free(image);
        s_err = e;
        s_state = OV_MAPNET_ERROR;
        return false;
    }
    ESP_LOGI(TAG, "installing %s, %u bytes", s_update->version, (unsigned)len);
    mapview_close();
    ov_townsign_stop();
    dbglog_shutdown();
    sdcard_unmount();
    vTaskDelay(pdMS_TO_TICKS(500));
    if (!ov_update_flash_start(image, len)) esp_restart();   /* the card is closed: only a restart goes on from here */
    for (;;) vTaskDelay(portMAX_DELAY);
}

void ov_mapnet_restart(void)
{
    ov_mapnet_stop();
    for (int i = 0; s_alive && i < 20; i++) vTaskDelay(pdMS_TO_TICKS(100));   /* it is idle after a finished download */
    mapview_close();
    ov_townsign_stop();
    dbglog_shutdown();
    if (!s_alive) sdcard_unmount();
    esp_restart();
}
