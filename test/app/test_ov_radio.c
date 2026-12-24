/* Host test of app/main/ov_net_esp.c and of what uses it (ov_scan.c, wifi_aid.c, ov_mapnet.c, ov_upload.c, ov_netkeep_esp.c) against a fake
 * Wi-Fi (fake_wifi.h): whatever call fails on the way up, everything that was turned on is turned off again, in the right
 * order, and the radio is free for the next one. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <ucontext.h>
#include <unistd.h>
#include "fake_wifi.h"
#include "agnss.h"
#include "dbglog.h"
#include "gps.h"
#include "l10n.h"
#include "mapview.h"
#include "ov_conn.h"
#include "ov_clock.h"
#include "ov_mapdl_esp.h"
#include "ov_mapnet.h"
#include "ov_net.h"
#include "ov_netkeep_esp.h"
#include "ov_recover.h"
#include "ov_scan.h"
#include "ov_newver.h"
#include "ov_townsign.h"
#include "ov_tr.h"
#include "ov_update_flash.h"
#include "ov_update_sig.h"
#include "ov_upload.h"
#include "ov_wifi.h"
#include "ride.h"
#include "route.h"
#include "sdcard.h"
#include "utc.h"
#include "wifi_aid.h"

/* the fake: what is on, and which call is to fail */
struct fake_events { EventBits_t bits; };
struct fake_handler { int base; int32_t id; esp_event_handler_t fn; void *arg; bool used; };
struct fake_netif { int unused; };
enum link { LINK_OK, LINK_REFUSED, LINK_SILENT };
static struct {
    int calls, fail_at;                  /* the fail_at-th call that can fail does; 0 = none */
    bool loop, foreign_loop, netif, init, started, sntp, linked, icon;
    bool trying, lost_later;             /* an attempt with no answer yet; the event of a disconnection still to come */
    int groups, handlers;
    enum link link;
    bool no_time;
    int utc, epo;
    int joins, fetched, scans;
    unsigned waited;                     /* ms spent waiting for an answer from a network */
    bool fast;
    char ssid[33];
    bool ap, server;                     /* our own network; the web server of the phone page */
    wifi_config_t own;
    int pages;
    void (*step)(void);                  /* what the rider does meanwhile: called at every wait of the task */
    void (*task)(void *);
    void *arg;
} f;
static struct fake_handler s_h[4];

static bool fails(void) { return ++f.calls == f.fail_at; }

static bool s_let_go_now;          /* the idle link lets go while the new task is being made */
int xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg, unsigned prio, void *out)
{
    if (s_let_go_now) ov_net_keep_end();
    if (fails()) return 0;
    f.task = fn;
    f.arg = arg;
    return pdPASS;
}
void vTaskDelete(void *task) { assert(!task); }
EventGroupHandle_t xEventGroupCreate(void)
{
    if (fails()) return NULL;
    f.groups++;
    return calloc(1, sizeof(struct fake_events));
}
void vEventGroupDelete(EventGroupHandle_t e) { f.groups--; free(e); }
EventBits_t xEventGroupSetBits(EventGroupHandle_t e, EventBits_t b) { return e->bits |= b; }
EventBits_t xEventGroupClearBits(EventGroupHandle_t e, EventBits_t b) { return e->bits &= ~b; }

static void send(int base, int32_t id)
{
    for (int i = 0; i < 4; i++)
        if (s_h[i].used && s_h[i].base == base && (s_h[i].id == id || s_h[i].id == ESP_EVENT_ANY_ID)) s_h[i].fn(s_h[i].arg, base, id, NULL);
}
static void phone(bool joined) { send(WIFI_EVENT, joined ? WIFI_EVENT_AP_STACONNECTED : WIFI_EVENT_AP_STADISCONNECTED); }
static bool s_late_phone;          /* a phone joins while everything is closing */
static void late_event(void)
{
    if (f.lost_later) { f.lost_later = false; send(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED); }
}
static uint32_t s_ticks;
static int s_waits, s_run_line;     /* a task that never ends fails here, with the line that ran it */
static void waited(unsigned ticks)
{
    s_ticks += ticks;
    if (++s_waits < 100000) return;
    printf("the task run at line %d never ends\n", s_run_line);
    abort();
}
uint32_t xTaskGetTickCount(void) { return s_ticks; }
void vTaskDelay(unsigned ticks) { waited(ticks); late_event(); if (f.step) f.step(); }
EventBits_t xEventGroupGetBits(EventGroupHandle_t e) { return e->bits; }
EventBits_t xEventGroupWaitBits(EventGroupHandle_t e, EventBits_t b, int clear, int all, unsigned ticks)
{
    late_event();
    if (!(e->bits & b)) { waited(ticks); f.waited += ticks; if (f.step) f.step(); }
    return e->bits & b;
}
esp_err_t esp_event_loop_create_default(void)
{
    if (f.loop) return ESP_ERR_INVALID_STATE;
    if (fails()) return ESP_ERR_NO_MEM;
    f.loop = true;
    return ESP_OK;
}
esp_err_t esp_event_loop_delete_default(void)
{
    assert(f.loop && !f.foreign_loop && !f.init && !f.netif && !f.handlers);
    f.loop = false;
    return ESP_OK;
}
esp_err_t esp_event_handler_instance_register(esp_event_base_t base, int32_t id, esp_event_handler_t fn, void *arg, esp_event_handler_instance_t *out)
{
    assert(f.loop);
    if (fails()) return ESP_ERR_NO_MEM;
    for (int i = 0; i < 4; i++) {
        if (s_h[i].used) continue;
        s_h[i] = (struct fake_handler){ base, id, fn, arg, true };
        *out = &s_h[i];
        f.handlers++;
        return ESP_OK;
    }
    abort();
}
esp_err_t esp_event_handler_instance_unregister(esp_event_base_t base, int32_t id, esp_event_handler_instance_t h)
{
    assert(f.loop && h->used && h->base == base && h->id == id);
    if (s_late_phone) phone(true);
    h->used = false;
    f.handlers--;
    return ESP_OK;
}
esp_err_t esp_netif_init(void) { return fails() ? ESP_ERR_NO_MEM : ESP_OK; }
esp_netif_t *esp_netif_create_default_wifi_sta(void)
{
    static esp_netif_t n;
    assert(f.loop && !f.netif);
    if (fails()) return NULL;
    f.netif = true;
    return &n;
}
esp_netif_t *esp_netif_create_default_wifi_ap(void) { return esp_netif_create_default_wifi_sta(); }
void esp_netif_destroy_default_wifi(void *netif) { assert(netif && f.netif && !f.init); f.netif = false; }

esp_err_t esp_netif_sntp_init(const esp_sntp_config_t *c)
{
    assert(f.linked && !f.sntp);
    if (fails()) return ESP_ERR_NO_MEM;
    f.sntp = true;
    return ESP_OK;
}
esp_err_t esp_netif_sntp_sync_wait(unsigned ticks) { assert(f.sntp); return f.no_time ? ESP_FAIL : ESP_OK; }
void esp_netif_sntp_deinit(void) { assert(f.sntp && f.started); f.sntp = false; }

static esp_err_t up(void) { assert(f.init); return fails() ? ESP_FAIL : ESP_OK; }   /* a call that needs the driver */
esp_err_t esp_wifi_init(const wifi_init_config_t *c)
{
    assert(!f.init && f.netif);
    if (fails()) return ESP_ERR_NO_MEM;
    f.init = true;
    return ESP_OK;
}
esp_err_t esp_wifi_deinit(void) { assert(f.init && !f.started); f.init = false; return ESP_OK; }
esp_err_t esp_wifi_set_storage(int s) { assert(s == WIFI_STORAGE_RAM); return up(); }
esp_err_t esp_wifi_set_mode(int m) { f.ap = m == WIFI_MODE_AP; return up(); }
esp_err_t esp_wifi_set_config(int ifx, wifi_config_t *c)
{
    assert(f.ap == (ifx == WIFI_IF_AP));
    if (f.ap) { f.own = *c; return up(); }
    if (f.trying) return ESP_FAIL;
    memcpy(f.ssid, c->sta.ssid, 32);
    return up();
}
esp_err_t esp_wifi_set_ps(int ps) { assert(f.started); f.fast = ps == WIFI_PS_NONE; return ESP_OK; }
esp_err_t esp_wifi_start(void)
{
    esp_err_t e = up();
    if (e == ESP_OK) { f.started = true; if (f.ap) send(WIFI_EVENT, WIFI_EVENT_AP_START); }
    return e;
}
esp_err_t esp_wifi_stop(void)
{
    assert(f.started && !f.sntp && !f.server);
    f.started = f.fast = false;
    if (f.ap && f.icon) send(WIFI_EVENT, WIFI_EVENT_AP_STADISCONNECTED);
    f.trying = f.lost_later = false;
    f.linked = false;   /* its event may come after the handler is gone: the code must not count on it */
    return ESP_OK;
}
esp_err_t esp_wifi_connect(void)
{
    assert(f.started && !f.trying);
    if (fails()) return ESP_FAIL;
    enum link link = !strcmp(f.ssid, "refuses") ? LINK_REFUSED : !strcmp(f.ssid, "silent") ? LINK_SILENT : f.link;
    if (link == LINK_OK) { f.joins++; f.linked = true; send(IP_EVENT, IP_EVENT_STA_GOT_IP); }
    else if (link == LINK_REFUSED) send(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED);
    else f.trying = true;
    return ESP_OK;
}
esp_err_t esp_wifi_disconnect(void)
{
    assert(f.started);
    f.lost_later = f.trying || f.linked;
    f.trying = f.linked = false;
    return ESP_OK;
}
static void (*s_in_scan)(void);    /* what happens during a search, that cannot be stopped */
static const char *s_air[2] = { "far", "near" };
esp_err_t esp_wifi_scan_start(const void *c, bool block)
{
    assert(f.started && block);
    f.scans++;
    if (s_in_scan) s_in_scan();
    return up();
}
esp_err_t esp_wifi_scan_get_ap_records(uint16_t *n, wifi_ap_record_t *rec)
{
    if (up() != ESP_OK) return ESP_FAIL;
    assert(*n >= 2);
    *n = 2;
    strcpy((char *)rec[0].ssid, s_air[0]);  rec[0].rssi = -80; rec[0].authmode = WIFI_AUTH_WPA2_PSK;
    strcpy((char *)rec[1].ssid, s_air[1]); rec[1].rssi = -40; rec[1].authmode = WIFI_AUTH_OPEN;
    return ESP_OK;
}

/* the rest of the firmware */
const char *esp_err_to_name(esp_err_t e) { return "error"; }
void ov_conn_sta_up(void) { f.icon = true; }
void ov_conn_sta_poll(void) {}
void ov_conn_wifi_up(int dbm) { assert(dbm == 0); f.icon = true; }
void ov_conn_wifi_down(void) { f.icon = false; }
ov_conn_t ov_conn_wifi(bool switch_on, bool ride_off) { return f.icon ? OV_CONN_FULL : OV_CONN_IDLE; }
void utc_set_network(uint32_t t) { f.utc++; }
esp_err_t gps_assist_utc(uint32_t t) { return ESP_OK; }
esp_err_t agnss_update(unsigned *accepted, uint32_t *expires) { assert(f.linked); f.epo++; return ESP_OK; }
const char *tr(const char *s) { return s; }
int l10n_format(char *out, size_t size, const char *format, ...)
{
    va_list a;
    va_start(a, format);
    int n = vsnprintf(out, size, format, a);
    va_end(a);
    return n;
}

/* maps and updates: the network is there only while the fake is linked; nothing is written */
static ov_wifi_net_t s_saved[3];
static int s_n_saved;
static bool s_card_error;
static unsigned s_changed;
unsigned ov_wifi_changes(void) { return s_changed; }
bool ov_wifi_copy(ov_wifi_set_t *out)
{
    if (s_card_error) return false;
    ov_wifi_set_init(out);
    out->n = (uint8_t)s_n_saved;
    memcpy(out->net, s_saved, sizeof s_saved);
    return true;
}
bool ov_mapdl_esp_get(void *ctx, const char *url, uint32_t from, bool (*begin)(void *, bool),
                      bool (*data)(void *, const void *, size_t), void *arg)
{
    return f.linked && begin(arg, false) && data(arg, "{}", 2);
}
bool ov_mapdl_parse_index(const char *json, size_t len, ov_mapdl_index_t *out)
{
    assert(ov_mapnet_state() == OV_MAPNET_LISTING || ov_mapnet_state() == OV_MAPNET_OFF);   /* no longer "Collego il Wi-Fi" */
    out->n = 1;
    return true;
}
bool ov_mapdl_parse(const char *json, size_t len, ov_mapdl_catalog_t *out) { out->n_areas = 1; return true; }
bool ov_mapdl_have(const char *root, const char *path, const ov_mapdl_file_t *file) { return false; }
static ov_mapdl_err_t fetch(void)
{
    if (!f.linked) return OV_MAPDL_NET;
    assert(f.fast && ov_net_user() == OV_NET_MAPS);
    f.fetched++;
    return OV_MAPDL_OK;
}
ov_mapdl_err_t ov_mapdl_fetch(const char *root, const char *base, const ov_mapdl_area_t *a, const ov_mapdl_net_t *net) { return fetch(); }
ov_mapdl_err_t ov_update_fetch(const char *root, const ov_update_t *u, const ov_mapdl_net_t *net) { return fetch(); }
ov_mapdl_err_t ov_update_load(const char *root, const ov_update_t *u, void *buf, uint32_t max) { return OV_MAPDL_OK; }
/* what the check by hand leaves for the notice on Home */
static int s_found, s_told;
static bool s_leaves, s_latest;    /* the rider leaves during the check; nothing newer */
bool utc_from_network(uint32_t *t) { *t = 77; return false; }
bool ov_newver_found(const char *latest, uint32_t utc) { assert(!strcmp(latest, "9.9.9") && !utc); s_found++; return true; }
bool ov_newver_take(const char *installed, char out[OV_NEWVER_LEN]) { assert(s_found && !strcmp(installed, "0.0.0")); s_told++; return true; }
ov_update_check_t ov_update_check(const ov_mapdl_net_t *net, ov_update_verify_t verify, const char *installed, ov_update_t *out)
{
    out->file.size = 16;
    strcpy(out->version, "9.9.9");
    if (s_leaves) ov_mapnet_stop();
    if (f.linked && s_latest) return OV_UPDATE_NONE;
    return f.linked ? OV_UPDATE_AVAILABLE : OV_UPDATE_NET;
}
bool ov_update_sig_ok(const void *msg, size_t len, const void *sig, size_t sig_len) { return true; }
const esp_app_desc_t *esp_app_get_description(void) { static const esp_app_desc_t d = { "0.0.0" }; return &d; }
/* installing: from the first check to the write, the radio is off and nobody else can have it */
static bool s_no_slot, s_card_closed, s_restarted;
static jmp_buf s_written;
static enum { NO_LINK, GIVES_WAY, HOLDS_ON } s_link;   /* the idle link, that comes up as soon as the page has let go */
static void quiet(void)
{
    assert(!f.started && !f.init && !f.icon && ov_net_user() == OV_NET_MAPS && !ov_net_keeping());
    assert(!ov_net_claim(OV_NET_KEEP));
}
static void closing(void)          /* a restart goes on also with the radio on, an installation does not come this far */
{
    if (s_link == HOLDS_ON) assert(f.started && ov_net_keeping());
    else quiet();
}
bool ov_update_flash_ready(uint32_t len) { quiet(); return !s_no_slot; }
bool ov_update_flash_start(const void *image, uint32_t len)
{
    quiet();
    assert(s_card_closed);
    free((void *)image);
    longjmp(s_written, 1);
}
void esp_restart(void) { closing(); assert(s_card_closed); s_restarted = true; longjmp(s_written, 1); }
void mapview_close(void) { closing(); }
void ov_townsign_stop(void) {}
void dbglog_shutdown(void) {}
static bool s_gps_data_closed;
void agnss_card_close(void) { closing(); s_gps_data_closed = true; }
esp_err_t sdcard_unmount(void)
{
    closing();
    assert(s_gps_data_closed);
    s_gps_data_closed = false;
    s_card_closed = true;
    return ESP_OK;
}
const sdcard_info_t *sdcard_info(void) { abort(); }
esp_err_t esp_vfs_fat_info(const char *path, uint64_t *total, uint64_t *free_) { abort(); }

/* the phone page: the server starts and stops; the requests made are a network (wifi_form), routes and a map (routes_sent) */
struct fake_server { int unused; };
static esp_err_t (*s_wifi_post)(httpd_req_t *req), (*s_route_post)(httpd_req_t *req), (*s_map_post)(httpd_req_t *req);
static const char *s_body, *s_reply, *s_query, *s_status;
static ride_mode_t s_ride;
ride_mode_t ride_mode(void) { return s_ride; }

/* the card is a folder of this test: ov_upload.c works with real files there (linked with --wrap) */
static char s_card[] = "/tmp/ov_radio_XXXXXX";
static const char *on_card(const char *p, char *out, size_t n)
{
    size_t l = strlen(SD_MOUNT_POINT);
    if (strncmp(p, SD_MOUNT_POINT, l)) return p;
    snprintf(out, n, "%s%s", s_card, p + l);
    return out;
}
FILE *__real_fopen(const char *p, const char *mode);
FILE *__wrap_fopen(const char *p, const char *mode) { char b[256]; return __real_fopen(on_card(p, b, sizeof b), mode); }
int __real_stat(const char *p, struct stat *st);
int __wrap_stat(const char *p, struct stat *st) { char b[256]; return __real_stat(on_card(p, b, sizeof b), st); }
int __real_unlink(const char *p);
int __wrap_unlink(const char *p) { char b[256]; return __real_unlink(on_card(p, b, sizeof b)); }
int __real_rename(const char *from, const char *to);
int __wrap_rename(const char *from, const char *to)
{
    char a[256], b[256];
    return __real_rename(on_card(from, a, sizeof a), on_card(to, b, sizeof b));
}
esp_err_t httpd_start(httpd_handle_t *out, const httpd_config_t *c)
{
    static struct fake_server one;
    assert(f.started && f.ap && !f.server);
    ov_upload_info_t i;
    ov_upload_info(&i);
    assert(!strcmp(i.message, "Accendo il Wi-Fi..."));   /* the network starting is no news of a phone */
    if (fails()) return ESP_FAIL;
    f.server = true;
    *out = &one;
    return ESP_OK;
}
esp_err_t httpd_stop(httpd_handle_t h)
{
    assert(h && f.server && f.started);
    f.server = false;
    if (s_late_phone) phone(true);
    return ESP_OK;
}
esp_err_t httpd_register_uri_handler(httpd_handle_t h, const httpd_uri_t *u)
{
    assert(h && f.server);
    if (fails()) return ESP_FAIL;
    if (!strcmp(u->uri, "/wifi")) s_wifi_post = u->handler;
    if (!strcmp(u->uri, "/upload")) s_route_post = u->handler;
    if (!strcmp(u->uri, "/map")) s_map_post = u->handler;
    f.pages++;
    return ESP_OK;
}
uint32_t esp_random(void) { return 42; }
language_t l10n_current(void) { return LANG_IT; }
esp_err_t httpd_resp_sendstr(httpd_req_t *r, const char *s) { s_reply = s; return ESP_OK; }
esp_err_t httpd_resp_sendstr_chunk(httpd_req_t *r, const char *s) { abort(); }
esp_err_t httpd_resp_send_chunk(httpd_req_t *r, const char *s, ssize_t n) { abort(); }
esp_err_t httpd_resp_set_type(httpd_req_t *r, const char *s) { abort(); }
esp_err_t httpd_resp_set_status(httpd_req_t *r, const char *s) { s_status = s; return ESP_OK; }
esp_err_t httpd_resp_set_hdr(httpd_req_t *r, const char *k, const char *v) { abort(); }
int httpd_req_recv(httpd_req_t *r, char *buf, size_t n)      /* in pieces */
{
    n = n > 7 ? 7 : n;
    memcpy(buf, s_body, n);
    s_body += n;
    return (int)n;
}
esp_err_t httpd_req_get_url_query_str(httpd_req_t *r, char *buf, size_t n)
{
    assert(s_query && strlen(s_query) < n);
    strcpy(buf, s_query);
    return ESP_OK;
}
esp_err_t httpd_query_key_value(const char *q, const char *key, char *out, size_t n)
{
    size_t l = strlen(key);
    for (const char *p = q; p; p = strchr(p, '&') ? strchr(p, '&') + 1 : NULL) {
        if (strncmp(p, key, l) || p[l] != '=') continue;
        size_t v = strcspn(p + l + 1, "&");
        assert(v < n);
        memcpy(out, p + l + 1, v);
        out[v] = 0;
        return ESP_OK;
    }
    return ESP_FAIL;
}
void ov_clock_from_phone(uint32_t t) { assert(t == 1766570000u); }
bool ov_recover_is_open(const char *path) { abort(); }
bool ov_store_dir(const char *dir) { assert(!strcmp(dir, OV_ROUTES_DIR)); return true; }
bool ov_mapdl_stage(const char *part, const char *dest) { abort(); }
const char *ov_tr(const char *s) { return s; }

static void reset(int fail_at)
{
    memset(&f, 0, sizeof f);
    f.fail_at = fail_at;
}
static void run_at(int line)       /* it may start another one, for the next run() */
{
    void (*task)(void *) = f.task;
    assert(task);
    f.task = NULL;
    s_waits = 0;
    s_run_line = line;
    task(f.arg);
}
#define run() run_at(__LINE__)
static bool parked(void)          /* a function has left the radio on for the idle link */
{
    if (ov_net_user() != OV_NET_KEEP || ov_net_keeping()) return false;
    assert(f.started && f.linked && f.icon && !f.ap && !f.fast && !f.sntp && !f.server);
    return true;
}
/* also from a radio left on: then nobody wants the link, and it closes */
static void all_off(void)
{
    if (parked()) {
        assert(ov_net_adopt());
        ov_net_keep_end();
    }
    assert(!f.netif && !f.init && !f.started && !f.sntp && !f.server && !f.linked && !f.icon && !f.groups && !f.handlers);
    assert(f.loop == f.foreign_loop);
    assert(ov_net_user() == OV_NET_FREE);
}
static bool said(const char *part)
{
    char t[160];
    wifi_aid_status(t, sizeof t);
    return strstr(t, part) != NULL;
}

static void save(int n, const char *a, const char *b, const char *c)
{
    const char *name[] = { a, b, c };
    s_n_saved = n;
    for (int i = 0; i < n; i++) {
        strcpy(s_saved[i].ssid, name[i]);
        strcpy(s_saved[i].pass, "password");
    }
}

static void scan(void)
{
    reset(0);
    save(1, "home", NULL, NULL);
    assert(ov_scan_start() == ESP_OK && ov_net_user() == OV_NET_SCAN && ov_scan_busy());
    assert(ov_scan_start() == ESP_ERR_INVALID_STATE);
    assert(wifi_aid_start() == ESP_ERR_INVALID_STATE && !wifi_aid_busy());
    run();
    all_off();
    assert(!ov_scan_busy() && !ov_scan_failed() && ov_scan_count() == 2);
    assert(!strcmp(ov_scan_get(0)->ssid, "near") && ov_scan_get(0)->open && !ov_scan_get(1)->open);

    /* a search that cannot even start leaves the networks on the screen as they are */
    assert(ov_net_claim(OV_NET_PHONE));
    assert(ov_scan_start() == ESP_ERR_INVALID_STATE && !ov_scan_busy() && ov_scan_count() == 2 && ov_scan_get(1));
    ov_net_release(OV_NET_PHONE);
    reset(1);
    assert(ov_scan_start() == ESP_ERR_NO_MEM && !ov_scan_busy() && ov_scan_count() == 2 && ov_scan_get(1));
    all_off();

    int k = 2;
    for (;; k++) {                                  /* every call of the worker in turn */
        reset(k);
        assert(ov_scan_start() == ESP_OK);
        run();
        all_off();
        if (f.calls < k) break;                     /* past the last one: nothing failed */
        assert(ov_scan_failed() && ov_scan_count() == 0);
    }
    assert(k > 8 && !ov_scan_failed() && ov_scan_count() == 2);
}

/* one run of the time: which network it ends on, NULL = none, and the ms spent waiting for an answer */
static void picks(const char *ssid, unsigned wait)
{
    reset(0);
    assert(wifi_aid_start() == ESP_OK);
    run();
    all_off();
    assert(f.scans == 1 && f.waited == wait && f.joins == (ssid ? 1 : 0) && f.utc == f.joins);
    if (ssid) assert(!strcmp(f.ssid, ssid));
}

/* the order of the saved list does not count */
static void pick(void)
{
    save(2, "far", "near", NULL);                   /* `near` is open and saved with a password: another network */
    picks("far", 0);
    s_saved[1].pass[0] = 0;                         /* the same one: the strongest */
    picks("near", 0);
    save(2, "hidden", "far", NULL);                 /* one nearby comes before one the search did not see */
    picks("far", 0);
    save(1, "hidden", NULL, NULL);
    picks("hidden", 0);

    s_air[1] = "silent";                            /* the strongest does not answer: the next one, then the unseen one */
    save(3, "hidden", "far", "silent");
    s_saved[2].pass[0] = 0;
    picks("far", 15000);
    save(2, "hidden", "silent", NULL);
    s_saved[1].pass[0] = 0;
    picks("hidden", 15000);
    save(1, "silent", NULL, NULL);
    s_saved[0].pass[0] = 0;
    picks(NULL, 15000);                             /* tried once, not again as unseen */
    assert(said("Wi-Fi failed"));
    s_air[1] = "near";

    save(1, "refuses", NULL, NULL);                 /* not there */
    picks(NULL, 0);
    assert(said("No saved network nearby"));
    save(1, "near", NULL, NULL);                    /* the search shows only an open one with its name: ours may be behind it */
    picks("near", 0);
}

static void kept(const char *name);
static void stop_time(void) { wifi_aid_stop(); }
static void stop_and_back(void)    /* the rider leaves the page and opens it again before the job has looked */
{
    wifi_aid_stop();
    assert(wifi_aid_start() == ESP_OK && !f.task);
}

/* the page closed: the search for a network ends, a job already joined does not */
static void leave_time(void)
{
    save(2, "silent", "hidden", NULL);
    reset(0);
    f.step = stop_time;
    assert(wifi_aid_start() == ESP_OK);
    run();
    all_off();
    assert(!f.joins && !f.utc && f.waited <= 1000 && said("Wi-Fi busy"));   /* no other network tried */

    s_in_scan = stop_time;
    reset(0);
    assert(wifi_aid_start() == ESP_OK);             /* the stop before does not count for this one */
    run();
    all_off();
    s_in_scan = NULL;
    assert(f.scans == 1 && !f.joins && !f.waited && !f.utc);

    reset(0);
    f.step = stop_and_back;
    assert(wifi_aid_start() == ESP_OK);
    run();
    all_off();
    assert(f.waited == 15000 && f.joins == 1 && f.utc == 1 && !strcmp(f.ssid, "hidden"));
}

static bool three_times(void *arg) { return ++*(int *)arg <= 3; }

/* the time alone, on the idle link: told to stop, it leaves nothing on */
static void ntp(void)
{
    kept("home");
    int asked = 0;
    f.no_time = true;
    assert(wifi_aid_ntp(three_times, &asked) == ESP_ERR_NOT_FINISHED && asked == 4 && !f.sntp && !f.utc);
    f.no_time = false;
    asked = 0;
    assert(wifi_aid_ntp(three_times, &asked) == ESP_OK && !f.sntp && f.utc == 1);
    ov_net_keep_end();
    all_off();
}

static void aid(void)
{
    reset(0);
    s_n_saved = 0;                                  /* nothing saved, card not read: the radio is left alone */
    assert(wifi_aid_start() == ESP_ERR_NOT_FOUND && ov_net_user() == OV_NET_FREE && !f.task);
    save(1, "home", NULL, NULL);
    s_card_error = true;
    assert(wifi_aid_start_epo() == ESP_ERR_NOT_FOUND && ov_net_user() == OV_NET_FREE && !f.task);
    s_card_error = false;
    assert(wifi_aid_start_epo() == ESP_OK && wifi_aid_busy());
    assert(ov_scan_start() == ESP_ERR_INVALID_STATE);
    run();
    all_off();
    assert(!wifi_aid_busy() && f.utc == 1 && f.epo == 1);

    int k = 1;
    for (;; k++) {
        reset(k);
        esp_err_t e = wifi_aid_start();
        if (e == ESP_OK) run();
        else assert(e == ESP_ERR_NO_MEM);
        all_off();
        if (f.calls < k) break;
        assert(f.utc == 0 && (e != ESP_OK || said("error")));
    }
    assert(k > 12 && f.utc == 1);

    save(1, "far", NULL, NULL);
    static const enum link bad[] = { LINK_REFUSED, LINK_SILENT };
    for (int i = 0; i < 2; i++) {
        reset(0);
        f.link = bad[i];
        assert(wifi_aid_start() == ESP_OK);
        run();
        all_off();
        assert(f.utc == 0 && said("Wi-Fi failed") && f.waited == (i ? 15000 : 0));
    }
    ntp();
    pick();
    leave_time();
    save(1, "home", NULL, NULL);
    reset(0);
    f.no_time = true;
    assert(wifi_aid_start() == ESP_OK);
    run();
    all_off();
    assert(f.utc == 0 && said("NTP timeout"));

    reset(0);                                       /* an event loop made by others is not deleted */
    f.loop = f.foreign_loop = true;
    assert(wifi_aid_start() == ESP_OK);
    run();
    all_off();
}

/* one visit, several networks: one that refuses or never answers does not spoil the next */
static void join(void)
{
    reset(0);
    assert(ov_net_claim(OV_NET_MAPS) && ov_net_sta_on(NULL, NULL) == ESP_OK);
    f.link = LINK_REFUSED;
    assert(ov_net_sta_join("one", "password", 1000, NULL, NULL) == ESP_ERR_TIMEOUT && !f.icon && f.started);
    f.link = LINK_SILENT;
    assert(ov_net_sta_join("lost", "password", 1000, NULL, NULL) == ESP_ERR_TIMEOUT && !f.icon && f.started);
    f.link = LINK_OK;
    assert(ov_net_sta_join("two", "password", 1000, NULL, NULL) == ESP_OK && f.icon && ov_net_sta_linked());
    send(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED);
    assert(!ov_net_sta_linked() && !f.icon);
    ov_net_end(OV_NET_MAPS);
    ov_net_end(OV_NET_MAPS);
    assert(!ov_net_sta_linked());
    all_off();

    int k = 1;
    for (;; k++) {                                  /* an error on the way up leaves nothing on, without ov_net_end */
        reset(k);
        esp_err_t e = ov_net_sta_on(NULL, NULL);
        if (f.calls < k) { assert(e == ESP_OK); break; }
        assert(e != ESP_OK);
        all_off();
    }
    assert(k > 8);
    ov_net_end(OV_NET_MAPS);
    all_off();
}

static int s_steps;                /* since the visit began */
static ov_mapnet_state_t s_end;    /* what the page showed when the rider left it */
static void leave(void) { s_end = ov_mapnet_state(); ov_mapnet_stop(); }
static void drop(void) { f.linked = false; send(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED); }

/* the list, a country, the network drops, a download, out */
static void visit_maps(void)
{
    ov_mapnet_state_t st = ov_mapnet_state();
    assert(++s_steps < 1000);
    if (st == OV_MAPNET_CONNECTING || st == OV_MAPNET_LISTING || st == OV_MAPNET_DOWNLOADING) return;
    if (st != OV_MAPNET_READY) { leave(); return; }
    if (ov_mapnet_catalog()->n_areas == 0) { ov_mapnet_open(0); return; }
    drop();
    ov_mapnet_get(0);
}
static void visit_update(void)
{
    ov_mapnet_state_t st = ov_mapnet_state();
    assert(++s_steps < 1000);
    if (st == OV_MAPNET_CONNECTING || st == OV_MAPNET_DOWNLOADING) return;
    if (st == OV_MAPNET_READY) { assert(ov_mapnet_update_newer()); ov_mapnet_update_get(); }
    else leave();
}
static void leave_ready(void) { assert(++s_steps < 1000); if (ov_mapnet_state() == OV_MAPNET_READY) leave(); }
static void leave_soon(void) { if (++s_steps == 3) ov_mapnet_stop(); }
static void phone_ends(void)
{
    if (++s_steps == 3) { ov_net_release(OV_NET_PHONE); f.step = visit_maps; }
}
static void gone_for_good(void)    /* the network drops and does not come back */
{
    if (ov_mapnet_state() == OV_MAPNET_READY && f.linked) { drop(); f.link = LINK_REFUSED; ov_mapnet_get(0); }
    else if (ov_mapnet_state() == OV_MAPNET_ERROR) leave();
}

static void visit(int fail_at, void (*step)(void))
{
    reset(fail_at);
    s_steps = 0;
    s_end = OV_MAPNET_OFF;
    f.step = step;
    ((ov_mapdl_catalog_t *)ov_mapnet_catalog())->n_areas = 0;
}

static void maps(void)
{
    save(3, "refuses", "silent", "home");
    reset(0);
    ov_mapnet_start();             /* makes the lists, kept from now on */
    ov_mapnet_stop();
    run();
    all_off();
    assert(f.joins == 0 && !ov_mapnet_busy());

    visit(0, visit_maps);
    ov_mapnet_start();
    run();
    all_off();
    assert(s_end == OV_MAPNET_DONE && f.fetched == 1 && f.joins == 2);   /* joined again after the drop */
    assert(f.waited == 2 * 15000 && !strcmp(ov_mapnet_ssid(), "home") && !ov_mapnet_busy());

    s_found = s_told = 0;
    visit(0, visit_update);
    ov_mapnet_update_start();
    run();
    all_off();
    assert(s_end == OV_MAPNET_DONE && f.fetched == 1 && f.joins == 1);
    assert(s_found == 1 && s_told == 1);       /* seen on the page: not told again on Home */

    s_leaves = true;                           /* gone before the answer: remembered, still to be told */
    visit(0, NULL);
    ov_mapnet_update_start();
    run();
    all_off();
    assert(s_found == 2 && s_told == 1);
    s_leaves = false;

    s_latest = true;                           /* nothing newer is remembered too: a version may be withdrawn */
    visit(0, leave_ready);
    ov_mapnet_update_start();
    run();
    all_off();
    assert(s_found == 3 && !ov_mapnet_update_newer());
    s_latest = false;

    visit(0, gone_for_good);
    ov_mapnet_start();
    run();
    all_off();
    assert(s_end == OV_MAPNET_ERROR && ov_mapnet_error() == OV_MAPDL_NET && f.fetched == 0 && !ov_mapnet_ssid()[0]);

    /* out of the page while a network does not answer: no waiting for the rest of its 15 s, no other network */
    save(2, "silent", "home", NULL);
    visit(0, leave_soon);
    ov_mapnet_start();
    run();
    all_off();
    assert(f.waited < 1000 && f.joins == 0 && ov_mapnet_state() == OV_MAPNET_OFF);

    /* the radio is taken: nothing of the other function is touched, not even its icon */
    save(1, "home", NULL, NULL);
    visit(0, NULL);
    f.icon = true;
    assert(ov_net_claim(OV_NET_PHONE));
    ov_mapnet_start();
    run();
    assert(ov_mapnet_state() == OV_MAPNET_ERROR && ov_mapnet_error() == OV_MAPDL_BUSY);
    assert(f.icon && f.calls == 1 && ov_net_user() == OV_NET_PHONE);
    visit(0, leave_soon);          /* and the rider does not wait for it */
    ov_mapnet_start();
    run();
    assert(s_steps == 3 && f.calls == 1 && ov_net_user() == OV_NET_PHONE);
    visit(0, phone_ends);          /* free again while waiting */
    ov_mapnet_start();
    run();
    all_off();
    assert(s_end == OV_MAPNET_DONE);

    save(0, NULL, NULL, NULL);
    visit(0, NULL);
    ov_mapnet_start();
    run();
    all_off();
    assert(ov_mapnet_state() == OV_MAPNET_NO_WIFI && f.calls == 1);

    s_card_error = true;           /* not the same as no network */
    visit(0, NULL);
    ov_mapnet_start();
    run();
    all_off();
    assert(ov_mapnet_state() == OV_MAPNET_ERROR && ov_mapnet_error() == OV_MAPDL_CARD && f.calls == 1);
    s_card_error = false;

    save(1, "home", NULL, NULL);
    int k = 1;
    for (;; k++) {                 /* every call in turn, the second join included */
        visit(k, visit_maps);
        ov_mapnet_start();
        if (f.task) run();
        all_off();
        if (f.calls < k) break;
        ov_mapnet_state_t st = s_end != OV_MAPNET_OFF ? s_end : ov_mapnet_state();
        assert((st == OV_MAPNET_ERROR || st == OV_MAPNET_NO_WIFI) && f.fetched == 0 && !ov_mapnet_busy());
    }
    assert(k > 14 && s_end == OV_MAPNET_DONE);
}

static bool shown(const char *text)
{
    ov_upload_info_t i;
    ov_upload_info(&i);
    return !strcmp(i.message, text);
}
static bool ready(void)
{
    ov_upload_info_t i;
    ov_upload_info(&i);
    return i.ready;
}
/* one phone comes and goes, then another; the rider leaves the page with it still connected */
static void phone_visit(void)
{
    switch (++s_steps) {
    case 1:
        assert(ready() && f.server && f.pages == 7 && shown("In attesa del telefono") && !f.icon);
        assert(ov_scan_start() == ESP_ERR_INVALID_STATE && wifi_aid_start() == ESP_ERR_INVALID_STATE);
        phone(true);
        assert(f.icon && shown("Dispositivo connesso"));
        phone(false);
        assert(!f.icon && shown("In attesa del telefono"));
        phone(true);
        ov_upload_stop();
        ov_upload_start();         /* back on the page before the task has seen the stop: it goes on */
        break;
    case 2:
        assert(ready());
        ov_upload_stop();
        break;
    default:
        abort();
    }
}

/* sends a network as the phone page does; true: it waits for the screen, with this name and password */
static bool wifi_form(const char *body, const char *ssid, const char *pass)
{
    httpd_req_t r = { .content_len = strlen(body) };
    ov_upload_wifi_t w;
    s_body = body;
    s_reply = NULL;
    assert(s_wifi_post(&r) == ESP_OK && s_reply);
    if (!ov_upload_take_wifi(&w)) return false;
    assert(!strcmp(w.ssid, ssid) && !strcmp(w.pass, pass) && !strcmp(s_reply, "Rete ricevuta: guarda il dispositivo") && shown("Rete ricevuta"));
    return true;
}
static void wifi_forms(void)
{
    assert(wifi_form("ssid=Casa&pass=password", "Casa", "password"));
    assert(wifi_form("ssid=Bar&pass=", "Bar", "") && wifi_form("ssid=Bar", "Bar", ""));
    assert(wifi_form("ssid=+Caf%C3%A9+%E2%82%AC+&pass=+10%E2%82%AC+al+giorno+", "Café €", " 10€ al giorno "));
    assert(!wifi_form("ssid=Casa&pass=corta", "", "") && strstr(s_reply, "Password non valida") && shown("Rete non valida"));
    assert(!wifi_form("ssid=Casa&pass=%E2%82%AC%E2%82%AC%E2%82%AC%E2%82%AC%E2%82%AC%E2%82%AC%E2%82%AC%E2%82%AC%E2%82%AC%E2%82%AC%E2%82%AC"
                      "%E2%82%AC%E2%82%AC%E2%82%AC%E2%82%AC%E2%82%AC%E2%82%AC%E2%82%AC%E2%82%AC%E2%82%AC%E2%82%AC%E2%82%AC", "", "") &&
           strstr(s_reply, "contano di pi\xC3\xB9"));          /* 22 characters, 66 bytes */
    char body[160] = "ssid=Casa&pass=";
    memset(body + 15, 'p', 70);                              /* once cut to 64 and saved */
    assert(!wifi_form(body, "", "") && strstr(s_reply, "Password non valida"));
    assert(!wifi_form("ssid=0123456789abcdef0123456789abcdefg&pass=password", "", "") && strstr(s_reply, "Nome della rete"));
    assert(!wifi_form("ssid=++&pass=password", "", "") && !wifi_form("pass=password", "", "") && strstr(s_reply, "Scrivi il nome"));
}

/* one request as the page makes it; true: the route was taken */
static bool route_sent(const char *query, const char *body)
{
    httpd_req_t r = { .content_len = strlen(body) };
    s_query = query;
    s_body = body;
    s_reply = s_status = NULL;
    esp_err_t err = s_route_post(&r);
    assert(s_reply && (err == ESP_OK) == !s_status);
    return err == ESP_OK;
}
static bool on_the_card(const char *name)
{
    struct stat st;
    char path[128];
    snprintf(path, sizeof path, OV_ROUTES_DIR "/%s", name);
    if (stat(path, &st) != 0) return false;
    unlink(path);
    return true;
}
static void routes_sent(void)
{
    static const char gpx[] = "<gpx><trk/></gpx>";
    ov_upload_info_t a, b;
    ov_upload_info(&a);
    assert(route_sent("name=solo.gpx", gpx) && shown("Percorso ricevuto"));           /* a page loaded before the update: no numbers */
    ov_upload_info(&b);
    assert(b.of == 1 && b.sends == (uint8_t)(a.sends + 1) && !strcmp(b.received, "solo.gpx"));
    assert(route_sent("t=1766570000&i=1&n=1&name=solo.gpx", gpx) && on_the_card("solo.gpx") && on_the_card("solo-2.gpx"));

    ov_upload_info(&a);
    assert(route_sent("t=1766570000&i=1&n=3&name=a.gpx", gpx) && shown("Percorsi ricevuti: 1 di 3"));
    assert(!route_sent("t=1766570000&i=2&n=3&name=b.gpx", "no route here") && strstr(s_status, "400") && shown("Percorsi ricevuti: 1 di 3"));
    ov_upload_info(&b);
    assert(b.sends == a.sends && b.more);
    assert(route_sent("t=1766570000&i=3&n=3&name=c.gpx", gpx) && shown("Percorsi ricevuti: 2 di 3"));
    ov_upload_info(&b);
    assert(b.sends == (uint8_t)(a.sends + 1) && !b.more && on_the_card("a.gpx") && !on_the_card("b.gpx") && on_the_card("c.gpx"));
    assert(!on_the_card("upload.part"));

    s_ride = RIDE_PAUSED;                                    /* routes yes, maps no */
    assert(route_sent("i=1&n=1&name=pausa.gpx", gpx) && on_the_card("pausa.gpx"));
    httpd_req_t r = { .content_len = 100 };
    s_query = "name=bergamo.map";
    assert(s_map_post(&r) == ESP_FAIL && strstr(s_status, "409") && !strcmp(s_reply, "Finisci prima la corsa") && shown("Finisci prima la corsa"));
    s_ride = RIDE_IDLE;
}

static void card(bool make)
{
    char top[64], dir[80];
    if (make) assert(mkdtemp(s_card));
    snprintf(top, sizeof top, "%s/openvelo", s_card);
    snprintf(dir, sizeof dir, "%s/routes", top);
    if (make) assert(!mkdir(top, 0700) && !mkdir(dir, 0700));
    else assert(!rmdir(dir) && !rmdir(top) && !rmdir(s_card));   /* nothing left behind */
}

/* the requests, with the page open; then the phone goes away with a route still to come: what arrived counts as a finished send */
static void phone_sends(void)
{
    ov_upload_info_t a, b;
    if (++s_steps > 1) { ov_upload_stop(); return; }
    phone(true);
    routes_sent();
    ov_upload_info(&a);
    assert(route_sent("i=1&n=2&name=a.gpx", "<gpx/>") && on_the_card("a.gpx"));
    phone(false);
    ov_upload_info(&b);
    assert(b.sends == a.sends + 1 && !b.more && b.stored == 1);
}

static void upload(void)
{
    reset(0);
    s_steps = 0;
    f.step = phone_visit;
    ov_upload_start();
    assert(ov_net_user() == OV_NET_PHONE && !ready());
    run();
    all_off();
    assert(s_steps == 2 && !ready() && shown("Dispositivo connesso"));   /* leaving says nothing new */
    wifi_forms();
    card(true);
    reset(0);
    s_steps = 0;
    f.step = phone_sends;
    ov_upload_start();
    run();
    all_off();
    card(false);
    reset(0);
    s_steps = 1;
    f.step = phone_visit;
    ov_upload_start();
    run();
    assert(!memcmp(f.own.ap.ssid, "OpenVelo", 9) && f.own.ap.ssid_len == 8 && !strcmp((char *)f.own.ap.password, "00000042"));
    assert(f.own.ap.authmode == WIFI_AUTH_WPA2_PSK && f.own.ap.max_connection == 1 && f.own.ap.channel == 6);

    reset(0);                      /* a phone that joins while everything is closing leaves no icon */
    s_steps = 1;
    f.step = phone_visit;
    s_late_phone = true;
    ov_upload_start();
    run();
    s_late_phone = false;
    all_off();
    assert(shown("In attesa del telefono"));

    reset(0);                      /* the radio is taken */
    assert(ov_net_claim(OV_NET_SCAN));
    ov_upload_start();
    assert(!f.task && ov_net_user() == OV_NET_SCAN && shown("Wi-Fi occupato, riprova tra poco"));
    ov_net_release(OV_NET_SCAN);

    int k = 1;
    for (;; k++) {
        reset(k);
        s_steps = 1;
        f.step = phone_visit;
        ov_upload_start();
        if (f.task) run();
        all_off();
        assert(!ready());
        if (f.calls < k) break;
        assert(shown(k == 1 ? "Memoria insufficiente" : "Wi-Fi non disponibile"));
    }
    assert(k > 16);
}

/* the idle link, joined to `name` (NULL: on, not joined), as its task leaves it when another function asks for the radio */
static void kept(const char *name)
{
    reset(0);
    assert(ov_net_claim(OV_NET_KEEP) && ov_net_keep_on() == ESP_OK);
    if (name) assert(ov_net_sta_join(name, "password", 1000, NULL, NULL) == ESP_OK && !strcmp(ov_net_sta_ssid(), name));
    f.calls = 0;
}
static int s_wait;
static void let_go(void) { if (++s_wait == 3) ov_net_keep_end(); }
static void let_go_then_maps(void) { let_go(); if (s_wait > 3) visit_maps(); }
static void let_go_then_phone(void) { let_go(); if (s_wait > 3) phone_visit(); }

static int s_delays;
static void count(void) { s_delays++; }
static void leave_time_soon(void) { if (++s_steps == 3) wifi_aid_stop(); }
static void leave_phone(void) { if (++s_steps == 3) ov_upload_stop(); }

static void keep(void)
{
    kept("home");                                   /* nobody asked: off */
    ov_net_keep_end();
    all_off();

    kept("home");                                   /* the search waits, then uses the radio as it is */
    s_wait = 0;
    f.step = let_go;
    assert(ov_scan_start() == ESP_OK && ov_net_user() == OV_NET_SCAN && f.linked);
    run();
    all_off();
    assert(s_wait == 3 && f.calls == 3 && !ov_scan_failed() && ov_scan_count() == 2);   /* the task and the two of the scan */

    save(1, "home", NULL, NULL);
    kept("home");                                   /* the time: the network of the link, no search, no second join */
    assert(wifi_aid_start() == ESP_OK);
    ov_net_keep_end();
    assert(f.linked && f.icon);
    run();
    all_off();
    assert(f.joins == 1 && !f.scans && f.utc == 1);
    kept("home");                                   /* linked, and the page closed: it finishes */
    assert(wifi_aid_start() == ESP_OK);
    wifi_aid_stop();
    ov_net_keep_end();
    run();
    all_off();
    assert(f.joins == 1 && f.utc == 1);
    kept("home");                                   /* the link drops before the job runs: it picks a network again */
    save(2, "home", "far", NULL);
    assert(wifi_aid_start() == ESP_OK);
    ov_net_keep_end();
    drop();
    run();
    all_off();
    assert(f.joins == 2 && f.scans == 1 && f.utc == 1 && !strcmp(f.ssid, "far"));

    save(1, "home", NULL, NULL);                    /* maps: one join for the link, one after the drop of the visit */
    kept("home");
    s_wait = s_steps = 0;
    f.step = let_go_then_maps;
    ov_mapnet_start();
    run();
    all_off();
    assert(f.fetched == 1 && f.joins == 2);

    kept("home");                                   /* the phone needs the other mode */
    s_wait = s_steps = 0;
    f.step = let_go_then_phone;
    ov_upload_start();
    run();
    all_off();
    assert(f.ap && f.pages == 7);

    for (int leaves = 0; leaves < 2; leaves++)      /* it does not let go, or the rider leaves first: the radio is not touched */
        for (int user = 0; user < 4; user++) {
            if (leaves && !user) continue;          /* a search has no way out */
            kept("home");
            s_delays = s_steps = 0;
            f.step = !leaves ? count : user == 1 ? leave_phone : user == 3 ? leave_time_soon : leave_soon;
            if (user == 0) assert(ov_scan_start() == ESP_OK);
            else if (user == 1) ov_upload_start();
            else if (user == 2) ov_mapnet_start();
            else assert(wifi_aid_start() == ESP_OK);
            run();
            assert(f.started && f.linked && ov_net_user() == OV_NET_FREE && ov_net_keeping());
            assert(leaves ? s_steps == 3 : s_delays == 160);           /* 8 s */
            if (user == 0) assert(ov_scan_failed());
            else if (user == 1) assert(!ready() && (leaves || shown("Wi-Fi occupato, riprova tra poco")));
            else if (user == 3) assert(said("Wi-Fi busy") && !f.utc);
            else if (!leaves) assert(ov_mapnet_state() == OV_MAPNET_ERROR && ov_mapnet_error() == OV_MAPDL_BUSY);
            ov_net_keep_end();
            all_off();
        }

    for (int first = 0; first < 2; first++) {       /* a user that claims and cannot start: one of the two turns it off */
        kept("home");
        assert(ov_net_claim(OV_NET_SCAN));
        if (first) ov_net_keep_end(); else ov_net_end(OV_NET_SCAN);
        assert(f.started);
        if (first) ov_net_end(OV_NET_SCAN); else ov_net_keep_end();
        all_off();
    }

    s_let_go_now = true;                            /* the same with the real ones, that find no memory for their task */
    for (int user = 0; user < 3; user++) {
        kept("home");
        f.fail_at = 1;
        if (user == 0) assert(ov_scan_start() == ESP_ERR_NO_MEM);
        else if (user == 1) assert(wifi_aid_start() == ESP_ERR_NO_MEM);
        else ov_upload_start();
        assert(!f.task);
        all_off();
    }
    s_let_go_now = false;

    for (int user = 0; user < 4; user++)            /* every call of the new user in turn, the link joined or only on */
        for (int name = 0; name < 2; name++) {
            static const int least[4][2] = { { 4, 2 }, { 3, 3 }, { 5, 3 }, { 16, 16 } };
            int k = 1;
            for (;; k++) {
                kept(name ? "home" : NULL);
                f.fail_at = k;
                s_steps = user == 3 ? 1 : 0;
                if (user == 0) wifi_aid_start();
                else if (user == 1) ov_scan_start();
                else if (user == 2) {
                    f.step = visit_maps;
                    s_end = OV_MAPNET_OFF;
                    ov_mapnet_start();
                    assert(!f.task || ov_mapnet_state() == (name ? OV_MAPNET_LISTING : OV_MAPNET_CONNECTING));   /* at once */
                }
                else { f.step = phone_visit; ov_upload_start(); }
                ov_net_keep_end();
                if (f.task) run();
                all_off();
                if (f.calls < k) break;
            }
            assert(k > least[user][name]);
            assert(user != 0 || f.utc == 1);
            assert(user != 1 || !ov_scan_failed());
            assert(user != 2 || (s_end == OV_MAPNET_DONE && f.fetched == 1));
            assert(user != 3 || f.pages == 7);
        }
}

/* The task of the idle link. The clock goes on only while it waits; a tick a second is given by hand. */
static void tick(void) { ov_netkeep_tick(true, true, false); }
static bool starts_after(unsigned ms)      /* not a moment before */
{
    s_ticks += ms - 1;
    tick();
    if (f.task) return false;
    s_ticks++;
    tick();
    return f.task != NULL;
}
static void nets(int n, const char *a, const char *b, const char *c)
{
    save(n, a, b, c);
    s_changed++;
}
static void again(void)                    /* from the start, `far` and a second one in the air */
{
    reset(0);
    s_steps = 0;
    ov_netkeep_tick(true, true, true);
    tick();
}
static void ride(void) { if (++s_steps == 4) ov_netkeep_tick(true, true, true); }
static void ride_now(void) { ov_netkeep_tick(true, true, true); }
static void forget(void) { if (++s_steps == 4) { nets(0, NULL, NULL, NULL); tick(); } }   /* the tick leaves it to the task */
static void add(void)
{
    if (++s_steps == 4) nets(2, "far", "other", NULL);
    if (s_steps > 4) assert(f.linked);
    if (s_steps == 8) ride_now();
}
static void new_password(void) { if (++s_steps == 4) { strcpy(s_saved[0].pass, "different"); s_changed++; } }
static void drop_soon(void) { if (++s_steps == 4) drop(); }
static void drop_late(void) { if (++s_steps == 300) drop(); }
static void time_soon(void) { if (++s_steps == 4) assert(wifi_aid_start() == ESP_OK); }
static void phone_soon(void) { if (++s_steps == 4) ov_upload_start(); }
static void time_now(void) { assert(wifi_aid_start() == ESP_OK); }
static void nothing_twice(void)            /* a tick while the task lives does not make another */
{
    tick();
    assert(!f.task);
    if (++s_steps == 8) ride_now();
}

static void keep_task(void)
{
    static const unsigned pause[] = { 30000, 60000, 120000, 300000, 600000, 600000 };
    s_ticks = 0xffffffffu - 40000;                  /* the clock wraps meanwhile */
    nets(1, "far", NULL, NULL);
    reset(0);
    ov_netkeep_tick(false, true, false);            /* not ready, switched off, riding */
    ov_netkeep_tick(true, false, false);
    ov_netkeep_tick(true, true, true);
    assert(!f.task && !f.calls);

    again();                                        /* linked until the ride */
    assert(f.task && ov_net_user() == OV_NET_KEEP);
    f.step = nothing_twice;
    run();
    all_off();
    assert(f.joins == 1 && f.scans == 1 && !strcmp(f.ssid, "far"));
    again();                                        /* the ride is over: again, at once */
    f.step = ride;
    run();
    all_off();
    assert(f.joins == 1);

    nets(1, "elsewhere", NULL, NULL);               /* not nearby: the pauses, then a new network cuts them short */
    again();
    for (int i = 0; i < 6; i++) {
        run();
        all_off();
        assert(!f.joins && starts_after(pause[i]));
    }
    run();
    nets(1, "far", NULL, NULL);
    tick();
    f.step = ride;
    run();
    all_off();
    assert(f.joins == 1);

    nets(1, "elsewhere", NULL, NULL);               /* the screen woken: not right after a search, and once */
    again();
    run();
    ov_netkeep_woken();
    tick();
    assert(!f.task && starts_after(30000));
    run();
    s_ticks += 30000;
    tick();
    assert(!f.task);
    ov_netkeep_woken();
    tick();
    run();
    tick();
    assert(!f.task && f.scans == 3);

    s_air[1] = "refuses";                           /* wrong password, no answer: the next one, each once */
    s_saved[0] = (ov_wifi_net_t){ "refuses", "" };
    strcpy(s_saved[1].ssid, "far");
    strcpy(s_saved[1].pass, "password");
    s_n_saved = 2;
    s_changed++;
    again();
    f.step = ride;
    run();
    all_off();
    assert(f.joins == 1 && !strcmp(f.ssid, "far"));
    s_air[1] = "silent";
    strcpy(s_saved[0].ssid, "silent");
    s_n_saved = 1;
    s_changed++;
    again();
    run();
    all_off();
    assert(!f.joins && f.waited == 15000 && starts_after(30000));
    f.waited = 0;                                   /* the ride, or a change, does not wait for the answer */
    f.step = ride;
    run();
    all_off();
    assert(f.waited <= 1000);
    again();
    f.step = forget;
    run();
    all_off();
    assert(f.waited <= 1000);
    tick();
    assert(!f.task);                                /* nothing saved: the radio is not turned on */
    s_air[1] = "near";

    nets(1, "far", NULL, NULL);                     /* the network in use forgotten, with a new password, another one added */
    again();
    f.step = forget;
    run();
    all_off();
    tick();
    assert(s_steps == 4 && !f.task);
    nets(1, "far", NULL, NULL);
    again();
    f.step = new_password;
    run();
    all_off();
    tick();
    assert(s_steps == 4 && f.task);
    s_steps = 0;
    f.step = ride;
    run();
    all_off();
    assert(f.joins == 2);
    nets(1, "far", NULL, NULL);
    again();
    f.step = add;
    run();
    all_off();
    assert(s_steps == 8 && f.joins == 1);

    nets(1, "far", NULL, NULL);                     /* dropped: a short link waits, a good one does not */
    again();
    f.step = drop_soon;
    run();
    all_off();
    assert(starts_after(30000));
    s_steps = 0;
    f.step = drop_late;
    run();
    all_off();
    tick();
    assert(f.task);
    s_steps = 0;
    f.step = ride;
    run();
    all_off();

    again();                                        /* the time and the phone take it over; it comes back after them */
    f.step = time_soon;
    run();
    assert(f.linked && f.task && ov_net_user() == OV_NET_TIME && !ov_net_keeping());
    tick();                                         /* taken: not a failure */
    f.step = NULL;
    run();
    assert(parked() && f.utc == 1);
    tick();
    assert(f.task && ov_net_user() == OV_NET_KEEP && ov_net_keeping());
    s_steps = 0;
    f.step = phone_soon;
    run();
    assert(f.linked && ov_net_user() == OV_NET_PHONE && f.joins == 1 && f.scans == 1);   /* the same link all along */
    f.step = phone_visit;
    s_steps = 0;
    run();
    all_off();
    assert(f.pages == 7);
    tick();
    s_steps = 0;
    f.step = NULL;
    f.joins = 0;
    s_in_scan = time_now;                           /* also in the middle of a search: it does not join */
    run();
    s_in_scan = NULL;
    assert(f.started && !f.linked && !f.joins && ov_net_user() == OV_NET_TIME && !ov_net_keeping());
    run();
    all_off();
    tick();
    assert(f.task && !f.started);
    f.joins = 0;
    s_in_scan = ride_now;
    run();
    s_in_scan = NULL;
    all_off();
    assert(!f.joins);

    assert(ov_net_claim(OV_NET_PHONE));             /* the radio in use when it is due: as soon as it is free */
    again();
    tick();
    assert(!f.task);
    ov_net_release(OV_NET_PHONE);
    tick();
    assert(f.task);
    f.step = ride;
    run();
    all_off();

    s_card_error = true;                            /* the card cannot be read: the pauses, no radio */
    again();
    assert(!f.task && !f.calls);
    s_card_error = false;
    assert(starts_after(30000));
    f.step = ride;
    run();
    all_off();

    int k = 1;
    for (;; k++) {                                  /* every call in turn */
        ride_now();
        reset(k);
        s_steps = 0;
        f.step = ride;
        tick();
        assert((k == 1) == !f.task);
        if (f.task) run();
        all_off();
        if (f.calls < k) break;
        assert(!f.joins && starts_after(30000));    /* and it tries again */
        s_steps = 0;
        run();
        all_off();
        assert(f.joins == 1);
    }
    assert(k > 12);
    ride_now();
}

/* the time has just used the link and left it on; `meanwhile` happens before the tick sees it */
static void left_on(void (*meanwhile)(void))
{
    nets(1, "far", NULL, NULL);
    again();
    f.step = time_soon;
    run();
    f.step = NULL;
    run();
    assert(parked() && f.joins == 1);
    if (meanwhile) meanwhile();
    s_steps = 0;
}
static void add_then_time(void)
{
    if (++s_steps == 4) nets(2, "far", "other", NULL);
    if (s_steps == 6) assert(wifi_aid_start() == ESP_OK);
}
static void time_late(void) { if (++s_steps == 300) assert(wifi_aid_start() == ESP_OK); }
static void other_password(void) { strcpy(s_saved[0].pass, "different"); s_changed++; }
static void forgotten(void) { nets(0, NULL, NULL, NULL); }

static void way_back(void)
{
    left_on(NULL);                                  /* a ride began, or switched off: closed */
    ride_now();
    assert(f.task);
    run();
    assert(!f.started);
    all_off();
    left_on(NULL);
    ov_netkeep_tick(true, false, false);
    run();
    assert(!f.started);
    all_off();

    left_on(NULL);                                  /* the ride begins between the tick and the task */
    tick();
    ride_now();
    run();
    assert(!f.started);
    all_off();

    left_on(drop);                                  /* dropped: closed, and searched again without a pause */
    tick();
    run();
    assert(!f.started);
    tick();
    f.step = ride;
    run();
    all_off();
    assert(f.joins == 2);

    left_on(other_password);                        /* not kept with the old password */
    tick();
    run();
    assert(!f.started);
    tick();
    f.step = ride;
    run();
    all_off();
    assert(f.joins == 2 && f.scans == 2);
    left_on(forgotten);
    tick();
    run();
    assert(!f.started);
    tick();
    assert(!f.task);
    all_off();
    left_on(NULL);                                  /* changed just after the tick */
    tick();
    other_password();
    run();
    assert(!f.started);
    all_off();

    nets(1, "far", NULL, NULL);                     /* another network added meanwhile: the one in use is kept all the same */
    again();
    f.step = add_then_time;
    run();
    f.step = NULL;
    run();
    assert(parked());
    tick();
    s_steps = 0;
    f.step = ride;
    run();
    all_off();
    assert(f.utc == 1 && f.joins == 1 && f.scans == 1);

    for (int old = 0; old < 2; old++) {             /* taken back, then dropped: the age of the link counts from its start */
        nets(1, "far", NULL, NULL);
        again();
        f.step = old ? time_late : time_soon;
        run();
        f.step = NULL;
        run();
        assert(parked());
        tick();
        s_steps = 0;
        f.step = drop_soon;
        run();
        all_off();
        if (old) tick();
        else assert(starts_after(30000));
        assert(f.task && f.scans == 1);
        s_steps = 0;
        f.step = ride;
        run();
        all_off();
    }

    left_on(NULL);                                  /* another function before the tick: at once, on the same link */
    assert(wifi_aid_start() == ESP_OK && !ov_net_keeping());
    tick();
    s_delays = 0;
    f.step = count;
    run();
    assert(parked() && f.utc == 2 && f.joins == 1 && f.scans == 1 && !s_delays);
    tick();                                         /* and between the tick and the task */
    void (*link)(void *) = f.task;
    assert(link && wifi_aid_start() == ESP_OK && f.task != link);
    link(NULL);
    assert(f.linked && ov_net_user() == OV_NET_TIME && !ov_net_keeping());
    run();
    assert(parked() && f.utc == 3 && f.joins == 1 && f.scans == 1);
    all_off();

    left_on(NULL);                                  /* no memory for the task: closed, not left on */
    f.fail_at = f.calls + 1;
    tick();
    assert(!f.task && !f.started);
    all_off();

    save(1, "home", NULL, NULL);                    /* each of the others leaves it on too, the phone does not */
    kept("home");
    assert(ov_scan_start() == ESP_OK);
    ov_net_keep_end();
    run();
    assert(parked());
    all_off();
    visit(0, visit_maps);
    ov_mapnet_start();
    run();
    assert(s_end == OV_MAPNET_DONE && parked());
    all_off();
    reset(0);
    s_steps = 1;
    f.step = phone_visit;
    ov_upload_start();
    run();
    assert(!parked() && !f.started);
    all_off();
}

/* Installing. The task of the page and the rider's side both wait for each other here, so the task has its own stack and
 * every wait of one runs the other. */
static ucontext_t s_rider, s_page;
static bool s_in_page, s_page_alive;
static void page_task(void)
{
    f.task(f.arg);
    f.task = NULL;
    s_page_alive = s_in_page = false;                  /* and back to the rider (uc_link) */
}
static void turns(void)
{
    assert(++s_steps < 10000);
    if (s_in_page) {
        s_in_page = false;
        swapcontext(&s_page, &s_rider);
    } else if (s_page_alive) {
        s_in_page = true;
        swapcontext(&s_rider, &s_page);
        if (!s_page_alive && s_link != NO_LINK) assert(ov_net_adopt());   /* the page left the radio on */
    } else if (s_link == GIVES_WAY && ov_net_keeping() && ov_net_user() == OV_NET_MAPS) {
        ov_net_keep_end();
    }
}
/* the update page up to "ready to install" */
static void downloaded(void)
{
    static char stack[256 * 1024];
    save(1, "home", NULL, NULL);
    visit(0, turns);
    s_card_closed = s_restarted = false;
    ov_mapnet_update_start();
    assert(f.task && getcontext(&s_page) == 0);
    s_page.uc_stack.ss_sp = stack;
    s_page.uc_stack.ss_size = sizeof stack;
    s_page.uc_link = &s_rider;
    makecontext(&s_page, page_task, 0);
    s_page_alive = true;
    while (ov_mapnet_state() != OV_MAPNET_READY) turns();
    ov_mapnet_update_get();
    while (ov_mapnet_state() == OV_MAPNET_DOWNLOADING) turns();
    assert(ov_mapnet_state() == OV_MAPNET_DONE && f.linked && ov_net_user() == OV_NET_MAPS);
}

static void install(void)
{
    static const int link[] = { NO_LINK, GIVES_WAY };
    for (volatile int i = 0; i < 2; i++) {
        s_link = link[i];
        downloaded();
        if (!setjmp(s_written)) {
            ov_mapnet_update_install();
            abort();                                   /* it wrote nothing */
        }
        assert(!s_restarted);
        quiet();                                       /* no end to it: the device restarts */
        ov_net_release(OV_NET_MAPS);
        all_off();

        downloaded();                                  /* the restart after a map: the same */
        if (!setjmp(s_written)) ov_mapnet_restart();
        assert(s_restarted);
        ov_net_release(OV_NET_MAPS);
        all_off();

        s_no_slot = true;                              /* refused: the radio is free again */
        downloaded();
        assert(!ov_mapnet_update_install());
        s_no_slot = false;
        assert(ov_mapnet_state() == OV_MAPNET_ERROR && ov_mapnet_error() == OV_MAPDL_BAD && !s_card_closed);
        all_off();
    }
    s_link = HOLDS_ON;                                 /* nothing is written with the radio on */
    downloaded();
    assert(!ov_mapnet_update_install());
    assert(ov_mapnet_state() == OV_MAPNET_ERROR && ov_mapnet_error() == OV_MAPDL_BUSY && !s_card_closed);
    assert(f.started && ov_net_keeping());
    ov_net_keep_end();
    all_off();

    downloaded();                                      /* the restart waits its 8 s, then goes on */
    s_steps = 0;
    if (!setjmp(s_written)) ov_mapnet_restart();
    assert(s_restarted && s_steps >= 160 && s_steps < 200);
    ov_net_release(OV_NET_MAPS);
    ov_net_keep_end();
    all_off();
    s_link = NO_LINK;
}

int main(void)
{
    scan();
    aid();
    join();
    maps();
    upload();
    keep();
    keep_task();
    way_back();
    install();
    puts("ov_radio: ok");
    return 0;
}
