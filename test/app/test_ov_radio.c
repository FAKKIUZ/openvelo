/* Host test of app/main/ov_net_esp.c and of what uses it (ov_scan.c, wifi_aid.c, ov_mapnet.c, ov_upload.c) against a fake
 * Wi-Fi (fake_wifi.h): whatever call fails on the way up, everything that was turned on is turned off again, in the right
 * order, and the radio is free for the next one. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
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
#include "ov_recover.h"
#include "ov_scan.h"
#include "ov_townsign.h"
#include "ov_tr.h"
#include "ov_update_flash.h"
#include "ov_update_sig.h"
#include "ov_upload.h"
#include "ov_wifi.h"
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
    int joins, fetched;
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
void vTaskDelay(unsigned ticks) { late_event(); if (f.step) f.step(); }
EventBits_t xEventGroupGetBits(EventGroupHandle_t e) { return e->bits; }
EventBits_t xEventGroupWaitBits(EventGroupHandle_t e, EventBits_t b, int clear, int all, unsigned ticks)
{
    late_event();
    if (!(e->bits & b)) { f.waited += ticks; if (f.step) f.step(); }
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
esp_err_t esp_wifi_set_ps(int ps) { assert(f.started && ps == WIFI_PS_NONE); f.fast = true; return ESP_OK; }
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
esp_err_t esp_wifi_scan_start(const void *c, bool block) { assert(f.started && block); return up(); }
esp_err_t esp_wifi_scan_get_ap_records(uint16_t *n, wifi_ap_record_t *rec)
{
    if (up() != ESP_OK) return ESP_FAIL;
    assert(*n >= 2);
    *n = 2;
    strcpy((char *)rec[0].ssid, "far");  rec[0].rssi = -80; rec[0].authmode = WIFI_AUTH_WPA2_PSK;
    strcpy((char *)rec[1].ssid, "near"); rec[1].rssi = -40; rec[1].authmode = WIFI_AUTH_OPEN;
    return ESP_OK;
}

/* the rest of the firmware */
const char *esp_err_to_name(esp_err_t e) { return "error"; }
void ov_conn_sta_up(void) { f.icon = true; }
void ov_conn_sta_poll(void) {}
void ov_conn_wifi_up(int dbm) { assert(dbm == 0); f.icon = true; }
void ov_conn_wifi_down(void) { f.icon = false; }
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
bool ov_mapdl_parse_index(const char *json, size_t len, ov_mapdl_index_t *out) { out->n = 1; return true; }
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
ov_update_check_t ov_update_check(const ov_mapdl_net_t *net, ov_update_verify_t verify, const char *installed, ov_update_t *out)
{
    out->file.size = 16;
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
esp_err_t sdcard_unmount(void) { closing(); s_card_closed = true; return ESP_OK; }
const sdcard_info_t *sdcard_info(void) { abort(); }
esp_err_t esp_vfs_fat_info(const char *path, uint64_t *total, uint64_t *free_) { abort(); }

/* the phone page: the server only starts and stops, no request is made */
struct fake_server { int unused; };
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
    f.pages++;
    return ESP_OK;
}
uint32_t esp_random(void) { return 42; }
language_t l10n_current(void) { return LANG_IT; }
esp_err_t httpd_resp_sendstr(httpd_req_t *r, const char *s) { abort(); }
esp_err_t httpd_resp_sendstr_chunk(httpd_req_t *r, const char *s) { abort(); }
esp_err_t httpd_resp_send_chunk(httpd_req_t *r, const char *s, ssize_t n) { abort(); }
esp_err_t httpd_resp_set_type(httpd_req_t *r, const char *s) { abort(); }
esp_err_t httpd_resp_set_status(httpd_req_t *r, const char *s) { abort(); }
esp_err_t httpd_resp_set_hdr(httpd_req_t *r, const char *k, const char *v) { abort(); }
int httpd_req_recv(httpd_req_t *r, char *buf, size_t n) { abort(); }
esp_err_t httpd_req_get_url_query_str(httpd_req_t *r, char *buf, size_t n) { abort(); }
esp_err_t httpd_query_key_value(const char *q, const char *key, char *out, size_t n) { abort(); }
void ov_clock_from_phone(uint32_t t) { abort(); }
bool ov_recover_is_open(const char *path) { abort(); }
bool ov_store_dir(const char *dir) { abort(); }
bool ov_mapdl_stage(const char *part, const char *dest) { abort(); }
const char *ov_tr(const char *s) { abort(); }

static void reset(int fail_at)
{
    memset(&f, 0, sizeof f);
    f.fail_at = fail_at;
}
static void run(void) { assert(f.task); f.task(f.arg); f.task = NULL; }
static void all_off(void)
{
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

static void scan(void)
{
    reset(0);
    assert(ov_scan_start() == ESP_OK && ov_net_user() == OV_NET_SCAN && ov_scan_busy());
    assert(ov_scan_start() == ESP_ERR_INVALID_STATE);
    assert(wifi_aid_start("home", "password") == ESP_ERR_INVALID_STATE && !wifi_aid_busy());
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

static void aid(void)
{
    reset(0);
    assert(wifi_aid_start("", "password") == ESP_ERR_INVALID_ARG && ov_net_user() == OV_NET_FREE);
    assert(wifi_aid_start_epo("home", "password") == ESP_OK && wifi_aid_busy());
    assert(ov_scan_start() == ESP_ERR_INVALID_STATE);
    run();
    all_off();
    assert(!wifi_aid_busy() && f.utc == 1 && f.epo == 1);

    int k = 1;
    for (;; k++) {
        reset(k);
        esp_err_t e = wifi_aid_start("home", "password");
        if (e == ESP_OK) run();
        else assert(e == ESP_ERR_NO_MEM);
        all_off();
        if (f.calls < k) break;
        assert(f.utc == 0 && (e != ESP_OK || said("error")));
    }
    assert(k > 12 && f.utc == 1);

    static const enum link bad[] = { LINK_REFUSED, LINK_SILENT };
    for (int i = 0; i < 2; i++) {
        reset(0);
        f.link = bad[i];
        assert(wifi_aid_start("home", "password") == ESP_OK);
        run();
        all_off();
        assert(f.utc == 0 && said("Wi-Fi failed") && f.waited == (i ? 25000 : 0));
    }
    reset(0);
    f.no_time = true;
    assert(wifi_aid_start("home", "password") == ESP_OK);
    run();
    all_off();
    assert(f.utc == 0 && said("NTP timeout"));

    reset(0);                                       /* an event loop made by others is not deleted */
    f.loop = f.foreign_loop = true;
    assert(wifi_aid_start("home", "password") == ESP_OK);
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

static void save(int n, const char *a, const char *b, const char *c)
{
    const char *name[] = { a, b, c };
    s_n_saved = n;
    for (int i = 0; i < n; i++) {
        strcpy(s_saved[i].ssid, name[i]);
        strcpy(s_saved[i].pass, "password");
    }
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

    visit(0, visit_update);
    ov_mapnet_update_start();
    run();
    all_off();
    assert(s_end == OV_MAPNET_DONE && f.fetched == 1 && f.joins == 1);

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
        assert(ov_scan_start() == ESP_ERR_INVALID_STATE && wifi_aid_start("home", "password") == ESP_ERR_INVALID_STATE);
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

    kept("home");                                   /* the time: same network, no second join */
    assert(wifi_aid_start("home", "password") == ESP_OK);
    ov_net_keep_end();
    assert(f.linked && f.icon);
    run();
    all_off();
    assert(f.joins == 1 && f.utc == 1);
    kept("home");                                   /* another network: leaves this one */
    assert(wifi_aid_start("work", "password") == ESP_OK);
    ov_net_keep_end();
    run();
    all_off();
    assert(f.joins == 2 && f.utc == 1 && !strcmp(f.ssid, "work"));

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
            if (leaves && (!user || user == 3)) continue;   /* a search and the time have no way out */
            kept("home");
            s_delays = s_steps = 0;
            f.step = !leaves ? count : user == 1 ? leave_phone : leave_soon;
            if (user == 0) assert(ov_scan_start() == ESP_OK);
            else if (user == 1) ov_upload_start();
            else if (user == 2) ov_mapnet_start();
            else assert(wifi_aid_start("home", "password") == ESP_OK);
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
        else if (user == 1) assert(wifi_aid_start("home", "password") == ESP_ERR_NO_MEM);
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
                if (user == 0) wifi_aid_start("home", "password");
                else if (user == 1) ov_scan_start();
                else if (user == 2) { f.step = visit_maps; s_end = OV_MAPNET_OFF; ov_mapnet_start(); }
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
        if (!s_page_alive && s_link != NO_LINK) assert(ov_net_claim(OV_NET_KEEP) && ov_net_keep_on() == ESP_OK);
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
    install();
    puts("ov_radio: ok");
    return 0;
}
