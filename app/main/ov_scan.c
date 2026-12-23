/* openvelo: see ov_scan.h. NVS is never used. SPDX-License-Identifier: GPL-3.0-or-later */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "ov_net.h"
#include "ov_scan.h"

static ov_wifi_seen_t s_list[OV_SCAN_MAX];
static int s_count;
static volatile bool s_busy, s_failed;

static void worker(void *arg)
{
    int count = 0;
    esp_err_t err = ov_net_sta_on();
    if (err == ESP_OK) err = ov_net_scan(s_list, &count, OV_SCAN_MAX);
    if (err != ESP_OK) ESP_LOGW("ov_scan", "scan failed: %s", esp_err_to_name(err));
    ov_net_off();
    s_failed = err != ESP_OK;
    s_count = count;
    ov_net_release(OV_NET_SCAN);
    s_busy = false;   /* last: the screen reads the list only after this */
    vTaskDelete(NULL);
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
