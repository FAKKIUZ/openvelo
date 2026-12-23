/* openvelo: the idle Wi-Fi link to a saved network, what to do and when: no radio and no task here (netkeep-test).
 * The state belongs to one task; the events of the others must reach it through that task.
 * Times are a millisecond counter that may wrap. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "ov_wifi.h"

#define OV_NETKEEP_STEADY_MS 60000   /* a link that lasted this long was a good one (estimate) */
#define OV_NETKEEP_WAKE_MS   30000   /* the screen woken does not search again sooner than this (estimate) */

typedef struct {
    bool ready;       /* start-up over, card read */
    bool switch_on;
    bool riding;      /* a pause is still a ride */
    bool updating;    /* a firmware update has the radio to itself */
    int saved;        /* networks saved */
} ov_netkeep_in_t;
bool ov_netkeep_wanted(const ov_netkeep_in_t *in);

/* Index in `set` of the strongest network nearby still to try, -1 = none. `seen`: strongest first, as ov_net_scan().
 * `tried`: 0 at the start of a search, the function marks what it returns. A network saved with a password is left out
 * when it shows up open, and the other way round: it is another one with the same name. */
int ov_netkeep_pick(const ov_wifi_set_t *set, const ov_wifi_seen_t *seen, int n, unsigned *tried);

typedef struct {
    uint32_t last_ms, wait_ms, up_ms;
    uint8_t step;
    bool now;
} ov_netkeep_t;

/* Search at once and start the pauses over: at start-up, switch turned on, network saved, ride ended. */
void ov_netkeep_restart(ov_netkeep_t *k);
/* The screen was woken: search at once, unless the last search is recent. The pauses go on from where they were. */
void ov_netkeep_wake(ov_netkeep_t *k, uint32_t now_ms);
/* Not linked: is it time to search? A radio in use by others is not a failure: do nothing, it stays due. */
bool ov_netkeep_due(const ov_netkeep_t *k, uint32_t now_ms);
/* The search is over without a link: wait 30 s, then 1, 2, 5 and from there on 10 minutes. */
void ov_netkeep_failed(ov_netkeep_t *k, uint32_t now_ms);
void ov_netkeep_linked(ov_netkeep_t *k, uint32_t now_ms);
/* The link dropped by itself: search at once after a good link, else as a failed search, or it would never stop. */
void ov_netkeep_lost(ov_netkeep_t *k, uint32_t now_ms);
/* Another function took the radio over: search as soon as it is free again. */
void ov_netkeep_taken(ov_netkeep_t *k);
