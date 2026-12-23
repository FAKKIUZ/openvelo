/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/wifi_aid.c
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (no NVS, network picked among the saved ones); see UPSTREAM.md. */
/* One-shot network time assistance. NVS is never used: the saved networks are
 * copied for the time of the job. All network work runs outside the LVGL task. */
#include "wifi_aid.h"
#include "gps.h"
#include "utc.h"
#include "l10n.h"
#include "agnss.h"
#include "ov_conn.h"
#include "ov_net.h"
#include "ov_netkeep.h"
#include "ov_scan.h"
#include "ov_wifi.h"
#include <stdatomic.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_netif_sntp.h"
#include "esp_log.h"

static const char *TAG = "wifi_aid";
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static char s_status[160] = "2.4 GHz Wi-Fi. Sync UTC or update A-GPS (GPS EPO).";
typedef struct {
    ov_wifi_set_t set;
    ov_wifi_seen_t seen[OV_SCAN_MAX];
    bool epo, stopped;
} job_t;
static atomic_bool s_stop;
#define JOIN_MS 15000   /* as the idle link */

static void status(const char *text)
{
    taskENTER_CRITICAL(&s_mux);
    snprintf(s_status, sizeof s_status, "%s", text);
    taskEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG, "%s", text);
}

bool wifi_aid_busy(void) { return ov_net_user() == OV_NET_TIME; }

void wifi_aid_status(char *out, size_t size)
{
    char snapshot[sizeof s_status];
    taskENTER_CRITICAL(&s_mux);
    memcpy(snapshot, s_status, sizeof snapshot);
    taskEXIT_CRITICAL(&s_mux);
    const char *prefix = "Wi-Fi/time error: ";
    if (!strncmp(snapshot, prefix, strlen(prefix)))
        l10n_format(out, size, "Wi-Fi/time error: %s", snapshot + strlen(prefix));
    else l10n_format(out, size, "%s", tr(snapshot));
}

/* it holds passwords; not memset(), that the compiler drops when nothing reads the memory afterwards */
static void discard(job_t *j)
{
    volatile uint8_t *b = (volatile uint8_t *)j;
    for (size_t n = sizeof *j; n; n--) *b++ = 0;
    free(j);
}

/* false from the moment a stop is seen: a wifi_aid_start() after that cannot call it back */
static bool go_on(void *arg)
{
    job_t *j = arg;
    if (atomic_load(&s_stop)) j->stopped = true;
    return !j->stopped;
}

/* ESP_ERR_NOT_FOUND: no saved network nearby, or a hidden one refused; ESP_ERR_TIMEOUT: nearby, but none let us in, or stopped */
static esp_err_t join_saved(job_t *j)
{
    if (ov_net_sta_linked()) return ESP_OK;   /* the idle link was up */
    int n = 0;
    esp_err_t err = ov_net_scan(j->seen, &n, OV_SCAN_MAX);
    if (err != ESP_OK) return err;
    unsigned tried = 0;
    for (int i; (i = ov_netkeep_pick(&j->set, j->seen, n, &tried)) >= 0 && go_on(j);) {
        err = ov_net_sta_join(j->set.net[i].ssid, j->set.net[i].pass, JOIN_MS, go_on, j);
        if (err != ESP_ERR_TIMEOUT) return err;
    }
    for (int i = 0; i < j->set.n && go_on(j); i++) {
        /* hidden, crowded out, or behind a stronger one with the same name: the search keeps one entry per name */
        if (tried & 1u << i) continue;
        err = ov_net_sta_join(j->set.net[i].ssid, j->set.net[i].pass, JOIN_MS, go_on, j);
        if (err != ESP_ERR_TIMEOUT) return err;
    }
    return tried ? ESP_ERR_TIMEOUT : ESP_ERR_NOT_FOUND;
}

esp_err_t wifi_aid_ntp(bool (*keep)(void *arg), void *arg)
{
    esp_sntp_config_t ntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    esp_err_t err = esp_netif_sntp_init(&ntp);
    if (err != ESP_OK) return err;
    err = ESP_ERR_TIMEOUT;
    for (int i = 0; i < 120 && err != ESP_OK; i++) {
        if (!keep(arg)) { err = ESP_ERR_NOT_FINISHED; break; }
        err = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(250)) == ESP_OK ? ESP_OK : ESP_ERR_TIMEOUT;
    }
    time_t now = time(NULL);
    esp_netif_sntp_deinit();
    if (err != ESP_OK) return err;
    if (now < 1704067200 || now > UINT32_MAX) return ESP_ERR_INVALID_RESPONSE;
    utc_set_network((uint32_t)now);
    return ESP_OK;
}

/* the signal icon follows meanwhile; once joined the job is not stopped */
static bool poll_signal(void *arg)
{
    (void)arg;
    ov_conn_sta_poll();
    return true;
}

static void worker(void *arg)
{
    job_t *j = arg;
    esp_err_t err;
    status("Connecting to Wi-Fi...");
    err = ov_net_sta_on(go_on, j);
    if (err == ESP_ERR_TIMEOUT) {   /* the idle link has not let go, or stopped */
        status("Wi-Fi busy, retry shortly");
        goto done;
    }
    if (err != ESP_OK) goto fail;
    err = join_saved(j);
    if (err != ESP_OK && j->stopped) {
        status("Wi-Fi busy, retry shortly");   /* seen only by who comes back to the page while it stops */
        goto done;
    }
    if (err == ESP_ERR_NOT_FOUND) {
        status("No saved network nearby, or wrong password.");
        goto done;
    }
    if (err == ESP_ERR_TIMEOUT) {
        status("Wi-Fi failed. Check 2.4 GHz SSID/password and signal.");
        goto done;
    }
    if (err != ESP_OK) goto fail;
    status("Wi-Fi connected. Getting UTC from NTP...");
    err = wifi_aid_ntp(poll_signal, NULL);
    if (err == ESP_ERR_TIMEOUT) {
        status("NTP timeout. Check Internet / UDP 123. GPS time not sent.");
        goto done;
    }
    if (err == ESP_ERR_INVALID_RESPONSE) {
        status("Invalid network time. GPS time not sent.");
        goto done;
    }
    if (err != ESP_OK) goto fail;
    status("UTC synchronized. Waiting for GPS acknowledgement...");
    err = gps_assist_utc((uint32_t)time(NULL));
    if (err == ESP_OK && j->epo) {
        unsigned accepted;
        uint32_t expires;
        status("Downloading A-GPS and sending GPS EPO...");
        err = agnss_update(&accepted, &expires);
        if (err == ESP_OK) status("GPS accepted 32 EPO records. Wait outdoors for a fix.");
        else status("A-GPS failed. Time was synced. See debug log for details.");
    } else if (err == ESP_OK) status("GPS accepted UTC. Wait outdoors for a fix.");
    else status("UTC synced, GPS did not confirm time assistance.");
    goto done;
fail: {
    char message[120];
    snprintf(message, sizeof message, "Wi-Fi/time error: %s", esp_err_to_name(err));
    status(message);
}
done:
    discard(j);
    ov_net_end(OV_NET_TIME);
    vTaskDelete(NULL);
}

static esp_err_t start(bool epo)
{
    atomic_store(&s_stop, false);
    if (wifi_aid_busy()) return ESP_OK;
    job_t *j = calloc(1, sizeof *j);
    if (!j) return ESP_ERR_NO_MEM;
    j->epo = epo;
    esp_err_t err = ESP_ERR_NOT_FOUND;
    if (ov_wifi_copy(&j->set) && j->set.n) {
        err = ESP_ERR_INVALID_STATE;
        if (ov_net_claim(OV_NET_TIME)) {
            if (xTaskCreate(worker, "wifi_aid", 6144, j, 5, NULL) == pdPASS) return ESP_OK;
            ov_net_end(OV_NET_TIME);
            err = ESP_ERR_NO_MEM;
        }
    }
    discard(j);
    return err;
}

void wifi_aid_stop(void) { atomic_store(&s_stop, true); }
esp_err_t wifi_aid_start(void) { return start(false); }
esp_err_t wifi_aid_start_epo(void) { return start(true); }
