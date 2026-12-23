/* openvelo: see ov_autosync_esp.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdatomic.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "agnss.h"
#include "gps.h"
#include "ov_autosync.h"
#include "ov_autosync_esp.h"
#include "ov_net.h"
#include "utc.h"
#include "wifi_aid.h"

#define SERVER_MS 5000   /* shorter than by hand: who wants the radio meanwhile has to wait for it */
#define PRIORITY  3      /* below wifi_aid.c, see gps.h */

static const char *TAG = "ov_autosync";
static atomic_bool s_alive, s_go;
/* the task's while s_alive, else of ov_autosync_tick() */
static ov_autosync_t s_auto;
static unsigned s_jobs;

static uint32_t now_ms(void) { return xTaskGetTickCount() * portTICK_PERIOD_MS; }
static bool go_on(void *arg) { (void)arg; return atomic_load(&s_go); }
static bool on_net(void *arg) { return go_on(arg) && ov_net_borrow_ok(); }

/* what may be done now: `go` = ov_autosync_allowed(), already worked out */
static ov_autosync_in_t look(bool go, bool linked)
{
    gps_fix_t g;
    gps_get(&g);
    ov_autosync_in_t in = { .ready = go, .switch_on = go, .linked = linked, .fix = g.valid && (int32_t)(now_ms() - g.last_rx_ms) < 3000 };   /* another clock: it may be a little ahead */
    if (!utc_from_network(&in.utc)) in.utc = 0;
    return in;
}

static void result(ov_auto_job_t job, esp_err_t err, const char *name)
{
    ESP_LOGI(TAG, "%s: %s", name, esp_err_to_name(err));
    if (err == ESP_OK) ov_autosync_done(&s_auto, job, now_ms());
    else if (on_net(NULL)) ov_autosync_failed(&s_auto, job, now_ms());
    /* else it was stopped, or the link dropped under it: it stays due */
}

static void network(void)
{
    if (!ov_net_borrow()) return;   /* the link is gone meanwhile */
    if (s_jobs & OV_AUTO_BIT(OV_AUTO_TIME)) result(OV_AUTO_TIME, wifi_aid_ntp(on_net, NULL), "time");
    if (s_jobs & OV_AUTO_BIT(OV_AUTO_GPS) && on_net(NULL)) {
        uint32_t age_s;
        /* saved before this power-on, or by hand */
        if (agnss_copy_age(&age_s) && age_s < OV_AUTOSYNC_DAY_MS / 1000) ov_autosync_was_done(&s_auto, OV_AUTO_GPS, now_ms(), age_s);
        else result(OV_AUTO_GPS, agnss_download(SERVER_MS, on_net, NULL), "GPS data");
    }
    ov_net_give_back();
}

/* the saved copy to the receiver, if it needs it: the radio is free again by now */
static void apply(void)
{
    ov_autosync_in_t in = look(go_on(NULL), false);
    if (!(ov_autosync_due(&s_auto, &in, now_ms()) & OV_AUTO_BIT(OV_AUTO_APPLY))) return;
    unsigned accepted;
    uint32_t until;
    esp_err_t err = agnss_apply_cached(in.utc, &accepted, &until, go_on, NULL);
    ESP_LOGI(TAG, "to the receiver: %s, %u records", esp_err_to_name(err), accepted);
    if (err == ESP_ERR_NOT_FOUND) gps_assist_utc(in.utc);   /* no data for now: the time alone helps too */
    if (err == ESP_OK) ov_autosync_applied(&s_auto, until);
    else if (go_on(NULL)) ov_autosync_failed(&s_auto, OV_AUTO_APPLY, now_ms());
}

static void worker(void *arg)
{
    (void)arg;
    if (s_jobs & ~OV_AUTO_BIT(OV_AUTO_APPLY)) network();
    apply();
    ESP_LOGI(TAG, "over, stack left %u, internal RAM lowest %u", (unsigned)uxTaskGetStackHighWaterMark(NULL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    atomic_store(&s_alive, false);   /* last: from here on the state is of the tick */
    vTaskDelete(NULL);
}

void ov_autosync_tick(bool ready, bool switch_on, bool riding)
{
    const ov_autosync_in_t may = { .ready = ready, .switch_on = switch_on, .riding = riding, .in_use = ov_net_in_use() };
    bool go = ov_autosync_allowed(&may);
    atomic_store(&s_go, go);
    if (!go || atomic_load(&s_alive)) return;
    ov_autosync_in_t in = look(true, ov_net_lent());
    /* nobody looks for a new version yet */
    s_jobs = ov_autosync_due(&s_auto, &in, now_ms()) & ~OV_AUTO_BIT(OV_AUTO_VERSION);
    if (!s_jobs) return;
    atomic_store(&s_alive, true);
    if (xTaskCreate(worker, "autosync", 6144, NULL, PRIORITY, NULL) != pdPASS) atomic_store(&s_alive, false);   /* it stays due */
}
