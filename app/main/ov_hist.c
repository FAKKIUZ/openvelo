/* openvelo: the last seconds of the ride, see ov_hist.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdint.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "esp_timer.h"
#include "ov_hist.h"
#include "stats.h"

static uint16_t s_w[OV_HIST_POWER_S];
static int s_n, s_next;       /* samples in the ring, where the next one goes */
static uint32_t s_last_s;     /* second of the last sample */

static uint16_t s_col[OV_GRAPH_COUNT][OV_GRAPH_COLS];
static int s_cols, s_col_next;                /* columns in the rings, where the next one goes */
static uint32_t s_sum[OV_GRAPH_COUNT];        /* the column being filled */
static uint8_t s_vals[OV_GRAPH_COUNT], s_col_s;
static uint32_t s_graph_s;                    /* second of the last tick */
static uint32_t s_version;

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

void ov_hist_reset(void)
{
    portENTER_CRITICAL(&s_mux);
    s_n = s_next = 0;
    s_cols = s_col_next = 0;
    memset(s_sum, 0, sizeof s_sum);
    memset(s_vals, 0, sizeof s_vals);
    s_col_s = 0;
    s_version++;
    portEXIT_CRITICAL(&s_mux);
}

/* The lock is held. */
static void graph_tick(uint32_t now)
{
    static const struct { stat_id_t stat; float scale; bool skip_zero; } k_src[OV_GRAPH_COUNT] = {
        [OV_GRAPH_HR]    = { STAT_HR,    1,  true },
        [OV_GRAPH_POWER] = { STAT_POWER, 1,  false },
        [OV_GRAPH_SPEED] = { STAT_SPEED, 10, false },
    };
    uint32_t add = now - s_graph_s;
    s_graph_s = now;
    if (stats_paused()) return;
    if (add > OV_HIST_POWER_S) add = OV_HIST_POWER_S;
    int val[OV_GRAPH_COUNT];
    for (int g = 0; g < OV_GRAPH_COUNT; g++) {
        stat_values_t v;
        stats_get(k_src[g].stat, &v);
        val[g] = v.live ? (int)(v.cur * k_src[g].scale + 0.5f) : -1;
        if (val[g] >= OV_GRAPH_NONE) val[g] = OV_GRAPH_NONE - 1;
        if (k_src[g].skip_zero && val[g] == 0) val[g] = -1;
    }
    for (; add; add--) {
        for (int g = 0; g < OV_GRAPH_COUNT; g++) if (val[g] >= 0) { s_sum[g] += (uint32_t)val[g]; s_vals[g]++; }
        if (++s_col_s < OV_GRAPH_COL_S) continue;
        for (int g = 0; g < OV_GRAPH_COUNT; g++) {
            s_col[g][s_col_next] = s_vals[g] ? (uint16_t)((s_sum[g] + s_vals[g] / 2) / s_vals[g]) : OV_GRAPH_NONE;
            s_sum[g] = s_vals[g] = 0;
        }
        s_col_s = 0;
        s_col_next = (s_col_next + 1) % OV_GRAPH_COLS;
        if (s_cols < OV_GRAPH_COLS) s_cols++;
        s_version++;
    }
}

uint32_t ov_hist_graph(ov_graph_t graph, uint16_t out[OV_GRAPH_COLS])
{
    portENTER_CRITICAL(&s_mux);
    int n = s_cols, tail = OV_GRAPH_COLS - s_col_next;   /* the oldest column, or the first unused one, is at s_col_next */
    memcpy(out, s_col[graph] + s_col_next, (size_t)tail * sizeof *out);
    memcpy(out + tail, s_col[graph], (size_t)s_col_next * sizeof *out);
    uint32_t version = s_version;
    portEXIT_CRITICAL(&s_mux);
    for (int i = 0; i < OV_GRAPH_COLS - n; i++) out[i] = OV_GRAPH_NONE;
    return version;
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
    graph_tick(now);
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
