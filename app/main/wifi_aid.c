/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/wifi_aid.c
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (no NVS, credentials not stored); see UPSTREAM.md. */
/* One-shot network time assistance. NVS is never used: the network name and
 * password live in RAM only. All network work runs outside the LVGL task. */
#include "wifi_aid.h"
#include "gps.h"
#include "utc.h"
#include "l10n.h"
#include "agnss.h"
#include "ov_conn.h"
#include "ov_net.h"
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
typedef struct { char ssid[33], password[65]; bool epo; } job_t;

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

static void worker(void *arg)
{
    job_t *j = arg;
    bool sntp = false;
    esp_err_t err;
    status("Connecting to Wi-Fi...");
#define TRY(expr) do { err = (expr); if (err != ESP_OK) goto fail; } while (0)
    err = ov_net_sta_on(NULL, NULL);
    if (err == ESP_ERR_TIMEOUT) {   /* the idle link has not let go */
        status("Wi-Fi busy, retry shortly");
        goto done;
    }
    if (err != ESP_OK) goto fail;
    err = ov_net_sta_join(j->ssid, j->password, 25000, NULL, NULL);
    if (err == ESP_ERR_TIMEOUT) {
        status("Wi-Fi failed. Check 2.4 GHz SSID/password and signal.");
        goto done;
    }
    if (err != ESP_OK) goto fail;
    status("Wi-Fi connected. Getting UTC from NTP...");
    esp_sntp_config_t ntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    TRY(esp_netif_sntp_init(&ntp));
    sntp = true;
    err = ESP_ERR_TIMEOUT;
    for (int i = 0; i < 30 && err != ESP_OK; i++) {   /* 30 s, the signal icon follows meanwhile */
        err = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(1000));
        ov_conn_sta_poll();
    }
    if (err != ESP_OK) {
        status("NTP timeout. Check Internet / UDP 123. GPS time not sent.");
        goto done;
    }
    time_t now = time(NULL);
    if (now < 1704067200 || now > UINT32_MAX) {
        status("Invalid network time. GPS time not sent.");
        goto done;
    }
    utc_set_network((uint32_t)now);
    status("UTC synchronized. Waiting for GPS acknowledgement...");
    err = gps_assist_utc((uint32_t)time(NULL));
    if (err == ESP_OK && j->epo) {
        unsigned accepted;
        uint32_t expires;
        status("Downloading A-GPS and sending GPS EPO...");
        err = agnss_update(&accepted, &expires);
        if (err == ESP_OK) status("GPS accepted 32 EPO records. Wi-Fi off. Wait outdoors for a fix.");
        else status("A-GPS failed. Time was synced. See debug log for details.");
    } else if (err == ESP_OK) status("GPS accepted UTC. Wi-Fi off. Wait outdoors for a fix.");
    else status("UTC synced, GPS did not confirm time assistance. Wi-Fi off.");
    goto done;
fail: {
    char message[120];
    snprintf(message, sizeof message, "Wi-Fi/time error: %s", esp_err_to_name(err));
    status(message);
}
done:
    if (sntp) esp_netif_sntp_deinit();
    memset(j, 0, sizeof *j);
    free(j);
    ov_net_end(OV_NET_TIME);
    vTaskDelete(NULL);
#undef TRY
}

static esp_err_t start(const char *ssid, const char *password, bool epo)
{
    size_t sn = strlen(ssid), pn = strlen(password);
    if (!sn || sn > 32 || pn > 64 || (pn && pn < 8)) return ESP_ERR_INVALID_ARG;
    if (pn == 64 && strspn(password, "0123456789abcdefABCDEF") != 64) return ESP_ERR_INVALID_ARG;
    if (!ov_net_claim(OV_NET_TIME)) return ESP_ERR_INVALID_STATE;
    job_t *j = calloc(1, sizeof *j);
    if (j) {
        strcpy(j->ssid, ssid);
        strcpy(j->password, password);
        j->epo = epo;
        if (xTaskCreate(worker, "wifi_aid", 6144, j, 5, NULL) == pdPASS) return ESP_OK;
        memset(j, 0, sizeof *j);
        free(j);
    }
    ov_net_end(OV_NET_TIME);
    return ESP_ERR_NO_MEM;
}

esp_err_t wifi_aid_start(const char *ssid, const char *password) { return start(ssid, password, false); }
esp_err_t wifi_aid_start_epo(const char *ssid, const char *password) { return start(ssid, password, true); }
