/* openvelo: who is using the Wi-Fi radio. One function at a time turns it on: it claims the radio first and releases it
 * when everything is off again. Plain atomic value, no lock: safe from any task. ov_net.c is pure C (tested on the PC).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "ov_wifi.h"

typedef enum {
    OV_NET_FREE,
    OV_NET_TIME,       /* wifi_aid: network time, GPS help */
    OV_NET_SCAN,       /* ov_scan: networks nearby */
    OV_NET_MAPS,       /* ov_mapnet: maps, update */
    OV_NET_PHONE,      /* ov_upload: our own network for the phone */
} ov_net_user_t;

bool ov_net_claim(ov_net_user_t who);      /* false: taken, also when `who` already has it */
/* The same, asking again up to `tries` times while the radio is taken. pause(arg) waits between two of them; false = give up. */
bool ov_net_claim_wait(ov_net_user_t who, int tries, bool (*pause)(void *arg), void *arg);
void ov_net_release(ov_net_user_t who);    /* no effect if `who` does not have it */
ov_net_user_t ov_net_user(void);

/* The radio itself, in ov_net_esp.c. Only between claim and release, all from the same task. */
esp_err_t ov_net_sta_on(void);             /* ready to search or join; on an error everything is off again */
/* ESP_ERR_TIMEOUT: refused, or no answer in time; the attempt is over and another network can be tried.
 * Any other error: the call itself failed. The radio stays on. `keep` (may be NULL) is asked about four times a second:
 * false gives up, as at the end of the time. */
esp_err_t ov_net_sta_join(const char *ssid, const char *pass, unsigned timeout_ms, bool (*keep)(void *arg), void *arg);
bool ov_net_sta_linked(void);              /* joined, and the link has not dropped since */
void ov_net_sta_fast(void);                /* no power saving, for downloads; until ov_net_off */
esp_err_t ov_net_scan(ov_wifi_seen_t *list, int *count, int max);   /* networks nearby, strongest first; takes seconds */
/* our own network, WPA2, for one phone at a time; `phone` is told when it joins and leaves, from the event task */
esp_err_t ov_net_ap_on(const char *ssid, const char *pass, void (*phone)(bool joined));
void ov_net_off(void);                     /* everything off, the icon too; no harm if it is off already */
