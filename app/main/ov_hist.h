/* openvelo: the last seconds of the ride, one sample a second: average power. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>

#define OV_HIST_POWER_S 30   /* the longest average */

/* Call about once a second, ride or not: takes the live power. A late call fills the seconds it missed with the same value,
 * so that the averages keep their length. Without a live sensor the samples are dropped. */
void ov_hist_tick(void);
void ov_hist_reset(void);   /* a new ride */

/* Average of the last `seconds` (1..OV_HIST_POWER_S), zeros included; of those there are, when they are fewer.
 * False without a sample. From any task. */
bool ov_hist_power(int seconds, int *watts);
