/* openvelo: see ov_netkeep_esp.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "ov_conn.h"
#include "ov_net.h"
#include "ov_netkeep.h"
#include "ov_netkeep_esp.h"
#include "ov_scan.h"

#define JOIN_MS 15000
#define LOOK_MS 250     /* between two looks at the link and at whether it is still wanted */

static const char *TAG = "ov_netkeep";
static atomic_bool s_alive, s_wanted, s_woken;
/* the task's while s_alive, else of ov_netkeep_tick() */
static ov_netkeep_t s_keep;
static unsigned s_changes;   /* ov_wifi_changes() when the last search was decided */
static unsigned s_good;      /* the same, up to where the network in use is known to be saved as it was joined */
static enum { SEARCH, TAKE_BACK, CLOSE } s_job;   /* the last two: the radio left on by another function */

/* passwords; not memset(), that the compiler drops when nothing reads the memory afterwards */
static void wipe(void *p, size_t n)
{
    for (volatile uint8_t *b = p; n; n--) *b++ = 0;
}

static uint32_t now_ms(void) { return xTaskGetTickCount() * portTICK_PERIOD_MS; }

static bool ours(void) { return atomic_load(&s_wanted) && ov_net_user() == OV_NET_KEEP; }

static bool go_on(void *arg)
{
    (void)arg;
    return ours() && ov_wifi_changes() == s_changes;
}

typedef struct {
    ov_wifi_set_t set;
    ov_wifi_seen_t seen[OV_SCAN_MAX];
} search_t;

/* joins the strongest saved network that lets us in; `net` = that one */
static bool search(search_t *w, ov_wifi_net_t *net)
{
    int n = 0;
    if (!go_on(NULL) || !ov_wifi_copy(&w->set)) return false;
    if (ov_net_keep_on() != ESP_OK || ov_net_scan(w->seen, &n, OV_SCAN_MAX) != ESP_OK) return false;
    unsigned tried = 0;
    while (go_on(NULL)) {
        int i = ov_netkeep_pick(&w->set, w->seen, n, &tried);
        if (i < 0) return false;
        *net = w->set.net[i];
        esp_err_t err = ov_net_sta_join(net->ssid, net->pass, JOIN_MS, go_on, NULL);
        if (err == ESP_OK) return true;
        if (err != ESP_ERR_TIMEOUT) return false;
    }
    return false;
}

/* the network another function was using; false: it dropped, or it is no longer saved */
static bool take_back(ov_wifi_set_t *set, ov_wifi_net_t *net)
{
    if (!ov_net_sta_linked() || !ov_wifi_copy(set) || !ours() || ov_wifi_changes() != s_good) return false;
    for (int i = 0; i < set->n; i++)
        if (!strcmp(set->net[i].ssid, ov_net_sta_ssid())) {
            *net = set->net[i];
            return true;
        }
    return false;
}

/* not inlined: the copy would stay on the stack as long as the link */
static __attribute__((noinline)) bool still_saved(const ov_wifi_net_t *net)
{
    ov_wifi_set_t set;
    if (!ov_wifi_copy(&set)) return true;
    for (int i = 0; i < set.n; i++)
        if (!strcmp(set.net[i].ssid, net->ssid)) return !strcmp(set.net[i].pass, net->pass);
    return false;
}

static void stay(const ov_wifi_net_t *net)
{
    if (s_job == SEARCH) ov_netkeep_linked(&s_keep, now_ms());   /* taken back: the link is as old as it was */
    ESP_LOGI(TAG, "linked, internal RAM free %u, lowest %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    while (ours()) {
        if (!ov_net_sta_linked()) {
            ov_netkeep_lost(&s_keep, now_ms());
            return;
        }
        unsigned changes = ov_wifi_changes();
        if (changes != s_good) {
            if (!still_saved(net)) return;   /* the tick sees the change too and searches again */
            s_good = changes;
        }
        ov_conn_sta_poll();
        vTaskDelay(pdMS_TO_TICKS(LOOK_MS));
    }
}

static void worker(void *arg)
{
    (void)arg;
    ov_wifi_net_t net;
    search_t *w = calloc(1, sizeof *w);
    bool linked = w && (s_job == SEARCH ? search(w, &net) : s_job == TAKE_BACK && take_back(&w->set, &net));
    if (w) wipe(w, sizeof *w);
    free(w);
    if (linked) {
        ov_net_lend();
        stay(&net);
        while (!ov_net_reclaim()) vTaskDelay(pdMS_TO_TICKS(LOOK_MS / 5));   /* ov_autosync_esp.c ends its step first */
    }
    else if (s_job == SEARCH) ov_netkeep_failed(&s_keep, now_ms());   /* also when interrupted: the next line, or the tick, starts it over */
    else ov_netkeep_taken(&s_keep);
    wipe(&net, sizeof net);
    if (ov_net_user() != OV_NET_KEEP) ov_netkeep_taken(&s_keep);
    ov_net_keep_end();
    /* after the radio is off: its stack counts too, and the time of this line says how long it took */
    ESP_LOGI(TAG, "%s, stack left %u", linked ? "link over" : "no link", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    atomic_store(&s_alive, false);   /* last: from here on the state is of the tick */
    vTaskDelete(NULL);
}

/* networks saved, 0 also when the card cannot be read */
static __attribute__((noinline)) int saved(void)
{
    ov_wifi_set_t set;
    return ov_wifi_copy(&set) ? set.n : 0;
}

/* the radio is ours: the task keeps it, or turns it off */
static void start(int job)
{
    s_job = job;
    atomic_store(&s_alive, true);
    if (xTaskCreate(worker, "netkeep", 4096, NULL, 3, NULL) == pdPASS) return;
    ov_netkeep_failed(&s_keep, now_ms());
    ov_net_keep_end();
    atomic_store(&s_alive, false);
}

void ov_netkeep_tick(bool ready, bool switch_on, bool riding)
{
    static bool was, again;
    ov_netkeep_in_t in = { .ready = ready, .switch_on = switch_on, .riding = riding, .saved = 1 };   /* counted below, if due */
    bool allowed = ov_netkeep_wanted(&in);
    bool woken = atomic_exchange(&s_woken, false);
    if (allowed && !was) again = true;   /* kept until the task is over */
    was = allowed;
    atomic_store(&s_wanted, allowed);
    if (atomic_load(&s_alive)) return;

    unsigned changes = ov_wifi_changes();
    if (ov_net_adopt()) {
        start(allowed && changes == s_good ? TAKE_BACK : CLOSE);   /* changed: perhaps an old password, search again */
        return;
    }
    if (!allowed) return;
    if (again || changes != s_changes) ov_netkeep_restart(&s_keep);
    else if (woken) ov_netkeep_wake(&s_keep, now_ms());
    again = false;
    s_changes = changes;
    if (!ov_netkeep_due(&s_keep, now_ms())) return;
    in.saved = saved();
    if (!ov_netkeep_wanted(&in)) {
        ov_netkeep_failed(&s_keep, now_ms());   /* a network saved later starts over */
        return;
    }
    if (!ov_net_claim(OV_NET_KEEP)) return;     /* in use: it stays due */
    s_good = changes;
    start(SEARCH);
}

void ov_netkeep_woken(void) { atomic_store(&s_woken, true); }
