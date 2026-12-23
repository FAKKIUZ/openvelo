/* openvelo: looks for the Wi-Fi networks nearby. The radio is on only while looking. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "ov_wifi.h"

#define OV_SCAN_MAX 12

esp_err_t ov_scan_start(void);   /* ESP_ERR_INVALID_STATE: the radio is in use; ESP_ERR_NO_MEM */
bool ov_scan_busy(void);
bool ov_scan_failed(void);       /* the last search did not run to its end */
int  ov_scan_count(void);        /* of the last search, strongest first; 0 while busy */
const ov_wifi_seen_t *ov_scan_get(int i);
