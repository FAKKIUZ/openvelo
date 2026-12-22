/* openvelo: signal of the joined network, see ov_conn.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ov_conn.h"

static TickType_t s_last;

void ov_conn_sta_up(void)
{
    int dbm;
    s_last = xTaskGetTickCount();
    ov_conn_wifi_up(esp_wifi_sta_get_rssi(&dbm) == ESP_OK ? dbm : 0);
}

void ov_conn_sta_poll(void)
{
    int dbm;
    if (xTaskGetTickCount() - s_last < pdMS_TO_TICKS(5000)) return;
    s_last = xTaskGetTickCount();
    if (esp_wifi_sta_get_rssi(&dbm) == ESP_OK) ov_conn_wifi_signal(dbm);
}
