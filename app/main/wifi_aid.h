/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/wifi_aid.h
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (network picked among the saved ones, network time on its own); see UPSTREAM.md. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

/* One-shot Wi-Fi station connection -> SNTP -> GPS UTC assistance.
 * Radio is stopped afterwards; this job runs only when asked (the idle link is ov_netkeep_esp.c).
 * The network: the one the idle link is joined to, else the strongest saved one nearby that lets us in, else the saved
 * ones the search did not show (hidden, crowded out, or behind another one with the same name).
 * ESP_ERR_NOT_FOUND: none saved, or the card cannot be read. Already running: ESP_OK, that one goes on, as it was started. */
esp_err_t wifi_aid_start(void);
esp_err_t wifi_aid_start_epo(void);
void wifi_aid_stop(void);            /* gives up while it looks for a network; once joined it finishes */
void wifi_aid_status(char *out, size_t size);
/* Only the network time, with the network already there; up to 30 s, not from two tasks at once. `keep` is asked four times a
 * second: false = ESP_ERR_NOT_FINISHED. ESP_ERR_TIMEOUT: no answer; ESP_ERR_INVALID_RESPONSE: a date that cannot be. */
esp_err_t wifi_aid_ntp(bool (*keep)(void *arg), void *arg);
bool wifi_aid_busy(void);            /* a sync is using the radio */
