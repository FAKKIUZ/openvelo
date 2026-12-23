/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/agnss.h
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (download without the receiver, can be stopped); see UPSTREAM.md. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/* Called after fresh SNTP and with Wi-Fi connected. Downloads a vendor
 * archive over HTTPS, validates and saves it, then sends the current GPS Host EPO set.
 * All receiver writes are RAM assistance commands, never flash updates. */
esp_err_t agnss_update(unsigned *accepted, uint32_t *expires);
/* The two halves, for who may have to stop: `keep` (may be NULL) is asked between two steps, false = ESP_ERR_NOT_FINISHED.
 * One step can last as long as an answer of the server (`timeout_ms`, more while it connects) or of the receiver (6 s). */
/* Only downloads, validates and saves; the receiver is left alone. ESP_OK: the saved copy is the new one.
 * ESP_ERR_NOT_FOUND: what the server gave has no block for now. */
esp_err_t agnss_download(unsigned timeout_ms, bool (*keep)(void *arg), void *arg);
/* Seconds since the saved copy was written. false: no copy, or the clock is not set. */
bool agnss_copy_age(uint32_t *age_s);
/* Before the card is unmounted: waits for a copy being read or written (a moment) and lets nobody start; open = again. */
void agnss_card_close(void);
void agnss_card_open(void);
/* Saved copy to the receiver, no network; `utc` must be trustworthy. ESP_ERR_NOT_FOUND: no copy, or it has
 * no block for `utc`; ESP_ERR_INVALID_STATE: the receiver cannot be asked. */
esp_err_t agnss_apply_cached(uint32_t utc, unsigned *accepted, uint32_t *expires, bool (*keep)(void *arg), void *arg);
