/* openvelo: see ov_eta.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include "config.h"
#include "ride.h"
#include "route.h"
#include "stats.h"
#include "trip.h"
#include "units.h"
#include "utc.h"
#include "ov_eta.h"

bool ov_eta_left_s(float left_m, float off_m, float ridden_m, uint32_t moving_ms, uint32_t *left_s)
{
    if (!(ridden_m >= OV_ETA_MIN_M) || moving_ms < OV_ETA_MIN_MS || !(off_m <= OV_ETA_OFF_M) || !(left_m >= 0)) return false;
    float s = left_m / ridden_m * ((float)moving_ms / 1000.0f);
    if (!(s < 100 * 3600.0f - 30)) return false;   /* 99:59 once rounded to the minute */
    *left_s = (uint32_t)s;
    return true;
}

void ov_eta_text(bool arrival, char *buf, size_t n)
{
    float left_m, off_m;
    uint32_t left_s, now;
    snprintf(buf, n, "--");
    if (ride_mode() == RIDE_IDLE || !route_remaining(&left_m, &off_m) || !route_tracked_within(OV_ETA_LOST_MS) ||
        !ov_eta_left_s(left_m, off_m, trip_distance_m(), stats_session_ms(), &left_s)) return;
    uint32_t min = (left_s + 30) / 60;
    if (!arrival) {
        snprintf(buf, n, "%lu:%02lu", (unsigned long)(min / 60), (unsigned long)(min % 60));
        return;
    }
    if (!utc_now(&now)) return;
    uint32_t at = now + min * 60;
    int32_t local = (int32_t)(at % 86400) + config_tz_s(at);
    local = (local % 86400 + 86400) % 86400;
    units_clock(buf, n, (int)(local / 3600), (int)(local / 60 % 60));
}
