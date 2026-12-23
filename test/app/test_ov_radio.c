/* Host test of app/main/ov_net_esp.c, ov_scan.c and wifi_aid.c against a fake Wi-Fi (fake_wifi.h): whatever call fails on the
 * way up, everything that was turned on is turned off again, in the right order, and the radio is free for the next one.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fake_wifi.h"
#include "agnss.h"
#include "gps.h"
#include "l10n.h"
#include "ov_conn.h"
#include "ov_net.h"
#include "ov_scan.h"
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
    void (*task)(void *);
    void *arg;
} f;
static struct fake_handler s_h[4];

static bool fails(void) { return ++f.calls == f.fail_at; }

int xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg, unsigned prio, void *out)
{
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
        if (s_h[i].used && s_h[i].base == base && s_h[i].id == id) s_h[i].fn(s_h[i].arg, base, id, NULL);
}
static void late_event(void)
{
    if (f.lost_later) { f.lost_later = false; send(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED); }
}
void vTaskDelay(unsigned ticks) { late_event(); }
EventBits_t xEventGroupWaitBits(EventGroupHandle_t e, EventBits_t b, int clear, int all, unsigned ticks) { late_event(); return e->bits & b; }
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
esp_err_t esp_wifi_set_mode(int m) { return up(); }
esp_err_t esp_wifi_set_config(int ifx, wifi_config_t *c) { return f.trying ? ESP_FAIL : up(); }
esp_err_t esp_wifi_start(void)
{
    esp_err_t e = up();
    if (e == ESP_OK) f.started = true;
    return e;
}
esp_err_t esp_wifi_stop(void)
{
    assert(f.started && !f.sntp);
    f.started = false;
    f.trying = f.lost_later = false;
    f.linked = false;   /* its event may come after the handler is gone: the code must not count on it */
    return ESP_OK;
}
esp_err_t esp_wifi_connect(void)
{
    assert(f.started && !f.trying);
    if (fails()) return ESP_FAIL;
    if (f.link == LINK_OK) { f.linked = true; send(IP_EVENT, IP_EVENT_STA_GOT_IP); }
    else if (f.link == LINK_REFUSED) send(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED);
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

static void reset(int fail_at)
{
    memset(&f, 0, sizeof f);
    f.fail_at = fail_at;
}
static void run(void) { assert(f.task); f.task(f.arg); f.task = NULL; }
static void all_off(void)
{
    assert(!f.netif && !f.init && !f.started && !f.sntp && !f.linked && !f.icon && !f.groups && !f.handlers);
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
        assert(f.utc == 0 && said("Wi-Fi failed"));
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
    assert(ov_net_claim(OV_NET_MAPS) && ov_net_sta_on() == ESP_OK);
    f.link = LINK_REFUSED;
    assert(ov_net_sta_join("one", "password", 1000) == ESP_ERR_TIMEOUT && !f.icon && f.started);
    f.link = LINK_SILENT;
    assert(ov_net_sta_join("lost", "password", 1000) == ESP_ERR_TIMEOUT && !f.icon && f.started);
    f.link = LINK_OK;
    assert(ov_net_sta_join("two", "password", 1000) == ESP_OK && f.icon);
    ov_net_off();
    ov_net_off();
    ov_net_release(OV_NET_MAPS);
    all_off();

    int k = 1;
    for (;; k++) {                                  /* an error on the way up leaves nothing on, without ov_net_off */
        reset(k);
        esp_err_t e = ov_net_sta_on();
        if (f.calls < k) { assert(e == ESP_OK); break; }
        assert(e != ESP_OK);
        all_off();
    }
    assert(k > 8);
    ov_net_off();
    all_off();
}

int main(void)
{
    scan();
    aid();
    join();
    puts("ov_radio: ok");
    return 0;
}
