/* openvelo: turning the Wi-Fi radio on and off, see ov_net.h. NVS is never used. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "ov_conn.h"
#include "ov_net.h"

#define GOT_IP    BIT0
#define LOST_LINK BIT1
#define JOIN_STEP 250   /* ms between two looks at `keep` */
#define KEEP_WAIT 8000  /* ms for the idle link to let go: it may be in the middle of a search, which cannot be stopped */

/* what is on now; only the task that has claimed the radio touches it */
static struct {
    EventGroupHandle_t events;
    esp_netif_t *netif;
    esp_event_handler_instance_t ip_h, lost_h, ap_h;
    void (*phone)(bool joined);
    char ssid[33];
    bool own_loop, initialized, started;
} s;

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

/* a phone joins or leaves our own network */
static void ap_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base; (void)data;
    if (id != WIFI_EVENT_AP_STACONNECTED && id != WIFI_EVENT_AP_STADISCONNECTED) return;
    bool joined = id == WIFI_EVENT_AP_STACONNECTED;
    if (joined) ov_conn_wifi_up(0);
    else ov_conn_wifi_down();
    s.phone(joined);
}

#define TRY(expr) do { err = (expr); if (err != ESP_OK) goto fail; } while (0)
/* the driver ready in one of the two modes, not started; on an error the caller turns everything off */
static esp_err_t driver_on(bool ap)
{
    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) goto fail;
    err = esp_event_loop_create_default();
    if (err == ESP_OK) s.own_loop = true;
    else if (err != ESP_ERR_INVALID_STATE) goto fail;
    s.netif = ap ? esp_netif_create_default_wifi_ap() : esp_netif_create_default_wifi_sta();
    if (!s.netif) { err = ESP_ERR_NO_MEM; goto fail; }
    ESP_LOGI("ov_net", "internal RAM free %u, largest block %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    TRY(esp_wifi_init(&init));
    s.initialized = true;
    /* Wi-Fi driver must not modify the vendor's saved Wi-Fi settings. */
    TRY(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    TRY(esp_wifi_set_mode(ap ? WIFI_MODE_AP : WIFI_MODE_STA));
fail:
    return err;
}

static void turn_off(void);

/* the task of the idle link may still be using the radio */
static esp_err_t wait_keeper(bool (*keep)(void *arg), void *arg)
{
    for (int t = 0; ov_net_keeping(); t += 50) {
        if (t >= KEEP_WAIT || (keep && !keep(arg))) return ESP_ERR_TIMEOUT;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    return ESP_OK;
}

esp_err_t ov_net_sta_on(bool (*keep)(void *arg), void *arg)
{
    esp_err_t err = wait_keeper(keep, arg);
    return err != ESP_OK ? err : ov_net_keep_on();
}

bool ov_net_quiet(void)
{
    if (wait_keeper(NULL, NULL) != ESP_OK) return false;
    turn_off();
    return true;
}

esp_err_t ov_net_keep_on(void)
{
    if (s.started) return ESP_OK;   /* left on by the idle link */
    esp_err_t err = ESP_ERR_NO_MEM;
    s.events = xEventGroupCreate();
    if (!s.events) goto fail;
    TRY(driver_on(false));
    TRY(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, net_event, s.events, &s.ip_h));
    TRY(esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, net_event, s.events, &s.lost_h));
    TRY(esp_wifi_start());
    s.started = true;
    return ESP_OK;
fail:
    turn_off();
    return err;
}

esp_err_t ov_net_ap_on(const char *ssid, const char *pass, void (*phone)(bool joined), bool (*keep)(void *arg), void *arg)
{
    esp_err_t err = wait_keeper(keep, arg);
    if (err != ESP_OK) return err;
    turn_off();                     /* the idle link leaves it on, in the other mode */
    s.phone = phone;
    TRY(driver_on(true));
    wifi_config_t cfg = {0};
    cfg.ap.ssid_len = (uint8_t)strnlen(ssid, sizeof cfg.ap.ssid);
    memcpy(cfg.ap.ssid, ssid, cfg.ap.ssid_len);
    memcpy(cfg.ap.password, pass, strnlen(pass, sizeof cfg.ap.password));
    cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    cfg.ap.max_connection = 1;
    cfg.ap.channel = 6;
    TRY(esp_wifi_set_config(WIFI_IF_AP, &cfg));
    TRY(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, ap_event, NULL, &s.ap_h));
    TRY(esp_wifi_start());
    s.started = true;
    return ESP_OK;
fail:
    turn_off();
    return err;
}
#undef TRY

esp_err_t ov_net_sta_join(const char *ssid, const char *pass, unsigned timeout_ms, bool (*keep)(void *arg), void *arg)
{
    if (ov_net_sta_linked()) {
        if (!strncmp(s.ssid, ssid, sizeof s.ssid)) return ESP_OK;
        esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(300));   /* its event comes now, not during the attempt */
    }
    s.ssid[0] = 0;
    wifi_config_t cfg = {0};
    memcpy(cfg.sta.ssid, ssid, strnlen(ssid, sizeof cfg.sta.ssid));
    memcpy(cfg.sta.password, pass, strnlen(pass, sizeof cfg.sta.password));
    cfg.sta.pmf_cfg.capable = true;
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    if (err != ESP_OK) return err;
    xEventGroupClearBits(s.events, GOT_IP | LOST_LINK);
    err = esp_wifi_connect();
    if (err != ESP_OK) return err;
    for (unsigned t = 0; t < timeout_ms && (!keep || keep(arg)); t += JOIN_STEP) {
        EventBits_t bits = xEventGroupWaitBits(s.events, GOT_IP | LOST_LINK, pdFALSE, pdFALSE, pdMS_TO_TICKS(JOIN_STEP));
        if (bits & LOST_LINK) break;
        if (bits & GOT_IP) {
            snprintf(s.ssid, sizeof s.ssid, "%s", ssid);
            return ESP_OK;
        }
    }
    esp_wifi_disconnect();            /* it may still be trying: the next network would be refused */
    vTaskDelay(pdMS_TO_TICKS(300));   /* its event comes now, not during the next attempt */
    return ESP_ERR_TIMEOUT;
}

bool ov_net_sta_linked(void) { return s.events && (xEventGroupGetBits(s.events) & GOT_IP); }

const char *ov_net_sta_ssid(void) { return s.ssid; }

void ov_net_sta_fast(void) { esp_wifi_set_ps(WIFI_PS_NONE); }

esp_err_t ov_net_scan(ov_wifi_seen_t *list, int *count, int max)
{
    uint16_t n = 20;
    *count = 0;
    wifi_ap_record_t *rec = calloc(n, sizeof *rec);
    if (!rec) return ESP_ERR_NO_MEM;
    esp_err_t err = esp_wifi_scan_start(NULL, true);
    if (err == ESP_OK) err = esp_wifi_scan_get_ap_records(&n, rec);
    for (int i = 0; err == ESP_OK && i < n; i++) {
        char ssid[33];
        memcpy(ssid, rec[i].ssid, 32);
        ssid[32] = 0;
        ov_wifi_seen_add(list, count, max, ssid, rec[i].rssi, rec[i].authmode == WIFI_AUTH_OPEN);
    }
    free(rec);
    return err;
}

/* These two may run at the same moment, when the new user gives up before the idle link has let go: exactly one of them
 * turns the radio off. */
void ov_net_end(ov_net_user_t who)
{
    while (ov_net_keeping())
        if (ov_net_decline(who)) return;
    if (ov_net_user() == who && ov_net_sta_linked()) {
        esp_wifi_set_ps(WIFI_PS_MIN_MODEM);   /* the default: ov_net_sta_fast() is over */
        if (ov_net_park(who)) return;         /* from here on `s` is of who adopts or claims it */
    }
    turn_off();
    ov_net_release(who);
}

void ov_net_keep_end(void)
{
    for (;;) {
        ov_net_user_t next = ov_net_user();
        if (next == OV_NET_KEEP || next == OV_NET_FREE) break;
        if (ov_net_hand_over(next)) return;
    }
    turn_off();
    ov_net_release(OV_NET_KEEP);
}

static void turn_off(void)
{
    if (s.started) esp_wifi_stop();
    if (s.ip_h) esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, s.ip_h);
    if (s.lost_h) esp_event_handler_instance_unregister(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, s.lost_h);
    if (s.ap_h) esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, s.ap_h);
    ov_conn_wifi_down();   /* after the handlers: a late event cannot light the icon again */
    if (s.initialized) esp_wifi_deinit();
    if (s.netif) esp_netif_destroy_default_wifi(s.netif);
    if (s.own_loop) esp_event_loop_delete_default();
    if (s.events) vEventGroupDelete(s.events);
    memset(&s, 0, sizeof s);
}
