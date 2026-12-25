/* openvelo: time left to the end of the route, from the average speed of the ride. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OV_ETA_MIN_M     500.0f        /* a shorter ride has no average to trust yet: both are needed */
#define OV_ETA_MIN_MS    120000u
#define OV_ETA_OFF_M     50.0f         /* farther from the route its distance left means nothing; as the climbs and the turns */
#define OV_ETA_LOST_MS   30000u        /* no position for longer than this: the distance left is stale (a short tunnel is fine) */

/* `ridden_m` in `moving_ms` (without the pauses) give the speed. False when there is no estimate,
 * also when it would be 100 hours or more. */
bool ov_eta_left_s(float left_m, float off_m, float ridden_m, uint32_t moving_ms, uint32_t *left_s);

/* Text of the data page: time left as h:mm, or the time of day at the end of the route, which is the minute of the clock
 * plus the time left as shown. "--" without a ride, a route, a recent position or an estimate; the arrival also without a clock. */
void ov_eta_text(bool arrival, char *buf, size_t n);
