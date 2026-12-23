/* openvelo: see ov_netkeep.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <string.h>
#include "ov_netkeep.h"

static const uint32_t k_pause_ms[] = { 30000, 60000, 120000, 300000, 600000 };
#define N_PAUSE (sizeof k_pause_ms / sizeof k_pause_ms[0])

bool ov_netkeep_ready(const ov_netkeep_unit_t *u, bool *before)
{
    bool now = u->lit && !u->charging && !u->logo && u->card, ready = now && *before;
    *before = now;
    return ready;
}

bool ov_netkeep_wanted(const ov_netkeep_in_t *in)
{
    return in->ready && in->switch_on && !in->riding && in->saved > 0;
}

int ov_netkeep_pick(const ov_wifi_set_t *set, const ov_wifi_seen_t *seen, int n, unsigned *tried)
{
    for (int i = 0; i < n; i++)
        for (int k = 0; k < set->n; k++) {
            if ((*tried & 1u << k) || strcmp(set->net[k].ssid, seen[i].ssid)) continue;
            if (seen[i].open != !set->net[k].pass[0]) continue;
            *tried |= 1u << k;
            return k;
        }
    return -1;
}

void ov_netkeep_restart(ov_netkeep_t *k)
{
    k->step = 0;
    k->now = true;
}

void ov_netkeep_wake(ov_netkeep_t *k, uint32_t now_ms)
{
    if (now_ms - k->last_ms >= OV_NETKEEP_WAKE_MS) k->now = true;
}

bool ov_netkeep_due(const ov_netkeep_t *k, uint32_t now_ms)
{
    return k->now || now_ms - k->last_ms >= k->wait_ms;
}

void ov_netkeep_failed(ov_netkeep_t *k, uint32_t now_ms)
{
    k->last_ms = now_ms;
    k->wait_ms = k_pause_ms[k->step];
    if (k->step + 1u < N_PAUSE) k->step++;
    k->now = false;
}

void ov_netkeep_linked(ov_netkeep_t *k, uint32_t now_ms)
{
    k->up_ms = now_ms;
    k->now = false;
}

void ov_netkeep_lost(ov_netkeep_t *k, uint32_t now_ms)
{
    if (now_ms - k->up_ms >= OV_NETKEEP_STEADY_MS) ov_netkeep_restart(k);
    else ov_netkeep_failed(k, now_ms);
}

void ov_netkeep_taken(ov_netkeep_t *k) { k->now = true; }
