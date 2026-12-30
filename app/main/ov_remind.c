/* openvelo: see ov_remind.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <string.h>
#include "ov_remind.h"

unsigned ov_remind_step(ov_remind_t *r, bool ride, uint32_t moving_ms, const uint8_t every_min[OV_REMIND_COUNT], bool can_show)
{
    if (!ride) {
        memset(r, 0, sizeof *r);
        return 0;
    }
    bool fresh = !r->on || moving_ms + OV_REMIND_BACK_MS < r->last_ms;   /* the time went back: another ride */
    if (!fresh && moving_ms < r->last_ms) moving_ms = r->last_ms;
    if (fresh) r->due = 0;
    r->on = true;
    r->last_ms = moving_ms;
    for (int k = 0; k < OV_REMIND_COUNT; k++) {
        if (fresh || every_min[k] != r->every_min[k]) {
            r->every_min[k] = every_min[k];
            r->since_ms[k] = moving_ms;
            r->due &= (uint8_t)~OV_REMIND_BIT(k);
        }
        uint32_t every_ms = every_min[k] * 60000u, gone = moving_ms - r->since_ms[k];
        if (!every_ms || gone < every_ms) continue;
        r->since_ms[k] += gone - gone % every_ms;    /* more than one over: still one reminder */
        r->due |= OV_REMIND_BIT(k);
    }
    if (!can_show) return 0;
    unsigned now = r->due;
    r->due = 0;
    return now;
}

bool ov_remind_clear(float turn_m, bool way_back, bool waited)
{
    if (way_back && !waited) return false;
    return turn_m < 0 || turn_m > (waited ? OV_REMIND_NEAR_M : OV_REMIND_TURN_M);
}
