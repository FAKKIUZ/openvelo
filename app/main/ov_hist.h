/* openvelo: the last seconds of the ride, one sample a second: average power; its last 18 minutes, for the
 * graphs. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define OV_HIST_POWER_S 30   /* the longest average */

/* Call about once a second, ride or not: takes the live values. A late call fills the seconds it missed with the same value,
 * so that the averages keep their length. Without a live sensor the samples of the average power are dropped. */
void ov_hist_tick(void);
void ov_hist_reset(void);   /* a new ride */

/* Average of the last `seconds` (1..OV_HIST_POWER_S), zeros included; of those there are, when they are fewer.
 * False without a sample. From any task. */
bool ov_hist_power(int seconds, int *watts);

/* The graphs: columns of 10 seconds, each the average of the values its seconds had. They stop in a pause and outside a ride.
 * A call more than OV_HIST_POWER_S late adds only that many seconds: the rest is left out, not drawn as a gap. */
#define OV_GRAPH_COLS 108
#define OV_GRAPH_COL_S 10
#define OV_GRAPH_NONE UINT16_MAX   /* no value in those 10 seconds: a gap, not a zero */

typedef enum {
    OV_GRAPH_HR,      /* bpm; the 0 of a strap without contact is no value */
    OV_GRAPH_POWER,   /* W, zeros included */
    OV_GRAPH_SPEED,   /* tenths of km/h, from the satellites as STAT_SPEED */
    OV_GRAPH_COUNT
} ov_graph_t;

/* The columns, the oldest first and the last one at the end; OV_GRAPH_NONE also where the ride had not started yet.
 * Returns a number that changes with every new column and at a reset. From any task. */
uint32_t ov_hist_graph(ov_graph_t graph, uint16_t out[OV_GRAPH_COLS]);
