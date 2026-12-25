/* openvelo: the last seconds of the ride, see ov_hist.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "esp_timer.h"
#include "ov_hist.h"
#include "stats.h"

static uint16_t s_w[OV_HIST_POWER_S];
static int s_n, s_next;       /* samples in the ring, where the next one goes */
static uint32_t s_last_s;     /* second of the last sample */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

void ov_hist_reset(void)
{
    portENTER_CRITICAL(&s_mux);
    s_n = s_next = 0;
    portEXIT_CRITICAL(&s_mux);
}

void ov_hist_tick(void)
{
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000000);
    stat_values_t v;
    portENTER_CRITICAL(&s_mux);
    stats_get(STAT_POWER, &v);   /* in the lock: a ride that starts now must not find a value of before in the ring */
    uint32_t add = s_n ? now - s_last_s : 1;
    if (add > OV_HIST_POWER_S) add = OV_HIST_POWER_S;
    if (!v.live) { s_n = s_next = 0; add = 0; }
    for (; add; add--) {
        s_w[s_next] = (uint16_t)(v.cur + 0.5f);
        s_next = (s_next + 1) % OV_HIST_POWER_S;
        if (s_n < OV_HIST_POWER_S) s_n++;
        s_last_s = now;
    }
    portEXIT_CRITICAL(&s_mux);
}

bool ov_hist_power(int seconds, int *watts)
{
    uint32_t sum = 0;
    portENTER_CRITICAL(&s_mux);
    int n = seconds < s_n ? seconds : s_n;
    for (int i = 1; i <= n; i++) sum += s_w[(s_next - i + OV_HIST_POWER_S) % OV_HIST_POWER_S];
    portEXIT_CRITICAL(&s_mux);
    if (n <= 0) return false;
    *watts = (int)((sum + (uint32_t)n / 2) / (uint32_t)n);
    return true;
}
