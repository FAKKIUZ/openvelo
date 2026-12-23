/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/wifi_aid.h
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (credentials not stored); see UPSTREAM.md. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

/* One-shot Wi-Fi station connection -> SNTP -> GPS UTC assistance.
 * Radio is stopped afterwards; no network activity on boot. */
esp_err_t wifi_aid_start(const char *ssid, const char *password);
esp_err_t wifi_aid_start_epo(const char *ssid, const char *password);
void wifi_aid_status(char *out, size_t size);
bool wifi_aid_busy(void);            /* a sync is using the radio */
