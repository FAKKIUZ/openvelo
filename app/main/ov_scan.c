/* openvelo: see ov_scan.h. NVS is never used. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "ov_net.h"
#include "ov_scan.h"

static ov_wifi_seen_t s_list[OV_SCAN_MAX];
static int s_count;
static volatile bool s_busy, s_failed;

static void worker(void *arg)
{
    bool own_loop = false, initialized = false, started = false;
    esp_netif_t *netif = NULL;
    wifi_ap_record_t *rec = NULL;
    uint16_t n = 20;
    int count = 0;
    esp_err_t err;
#define TRY(expr) do { err = (expr); if (err != ESP_OK) goto done; } while (0)
    err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) goto done;
    err = esp_event_loop_create_default();
    if (err == ESP_OK) own_loop = true;
    else if (err != ESP_ERR_INVALID_STATE) goto done;
    netif = esp_netif_create_default_wifi_sta();
    rec = calloc(n, sizeof *rec);
    if (!netif || !rec) { err = ESP_ERR_NO_MEM; goto done; }
    ESP_LOGI("ov_scan", "internal RAM free %u, largest block %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    TRY(esp_wifi_init(&init));
    initialized = true;
    TRY(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    TRY(esp_wifi_set_mode(WIFI_MODE_STA));
    TRY(esp_wifi_start());
    started = true;
    TRY(esp_wifi_scan_start(NULL, true));
    TRY(esp_wifi_scan_get_ap_records(&n, rec));
    for (int i = 0; i < n; i++) {
        char ssid[33];
        memcpy(ssid, rec[i].ssid, 32);
        ssid[32] = 0;
        ov_wifi_seen_add(s_list, &count, OV_SCAN_MAX, ssid, rec[i].rssi, rec[i].authmode == WIFI_AUTH_OPEN);
    }
done:
    if (err != ESP_OK) ESP_LOGW("ov_scan", "scan failed: %s", esp_err_to_name(err));
    if (started) esp_wifi_stop();
    if (initialized) esp_wifi_deinit();
    if (netif) esp_netif_destroy_default_wifi(netif);
    if (own_loop) esp_event_loop_delete_default();
    free(rec);
    s_failed = err != ESP_OK;
    s_count = count;
    ov_net_release(OV_NET_SCAN);
    s_busy = false;   /* last: the screen reads the list only after this */
    vTaskDelete(NULL);
#undef TRY
}

esp_err_t ov_scan_start(void)
{
    if (s_busy || !ov_net_claim(OV_NET_SCAN)) return ESP_ERR_INVALID_STATE;
    s_busy = true;   /* hides the last list; the worker replaces it, so it is still there if there is no worker */
    if (xTaskCreate(worker, "ov_scan", 4096, NULL, 4, NULL) == pdPASS) return ESP_OK;
    ov_net_release(OV_NET_SCAN);
    s_busy = false;
    return ESP_ERR_NO_MEM;
}

bool ov_scan_busy(void) { return s_busy; }
bool ov_scan_failed(void) { return s_failed; }
int ov_scan_count(void) { return s_busy ? 0 : s_count; }
const ov_wifi_seen_t *ov_scan_get(int i) { return i >= 0 && i < ov_scan_count() ? &s_list[i] : NULL; }
