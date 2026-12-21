/* openvelo: one simple goal for the ride. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include "units.h"
#include "ov_goal.h"
#include "config.h"
#include "health.h"
#include "stats.h"
#include "trip.h"
#include "ov_tr.h"

#define ZONE_WAIT_S   15   /* out of the zone this long before saying so */
#define ZONE_AGAIN_S  60   /* ... and not more often than this */

static float done(void)   /* km or seconds of this ride */
{
    return config_get()->goal_kind == GOAL_KM ? trip_distance_m() / 1000.0f : stats_session_ms() / 1000.0f;
}

static float target(void)
{
    const app_cfg_t *c = config_get();
    return c->goal_kind == GOAL_KM ? c->goal_km : c->goal_min * 60.0f;
}

int ov_goal_pct(void)
{
    int k = config_get()->goal_kind;
    if ((k != GOAL_KM && k != GOAL_TIME) || target() <= 0) return -1;
    float p = done() * 100.0f / target();
    return p >= 100 ? 100 : (int)p;
}

void ov_goal_label(char *buf, size_t n)
{
    const app_cfg_t *c = config_get();
    if (c->goal_kind == GOAL_KM) units_far(buf, n, c->goal_km * 1000.0f, 0);
    else if (c->goal_kind == GOAL_TIME && c->goal_min < 60) snprintf(buf, n, ov_tr("%u min"), c->goal_min);
    else if (c->goal_kind == GOAL_TIME) snprintf(buf, n, "%u:%02u h", c->goal_min / 60, c->goal_min % 60);
    else if (c->goal_kind == GOAL_ZONE) snprintf(buf, n, ov_tr("Zona %u"), c->goal_zone);
    else snprintf(buf, n, "%s", "");
}

void ov_goal_value(char *buf, size_t n)
{
    const app_cfg_t *c = config_get();
    int z = health_hr_zone_current();
    float left = target() - done();
    if (left < 0) left = 0;
    if (c->goal_kind == GOAL_KM) snprintf(buf, n, "%.1f", units_conv("km", left));
    else if (c->goal_kind == GOAL_TIME) {
        unsigned s = (unsigned)left;
        snprintf(buf, n, "%u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
    } else if (c->goal_kind == GOAL_ZONE && z >= 0) snprintf(buf, n, "%d/%u", z, c->goal_zone);
    else snprintf(buf, n, "--");
}

static bool s_done;
bool ov_goal_last_done(void) { return s_done; }

bool ov_goal_event(bool riding, bool idle, char *title, size_t nt, char *sub, size_t ns)
{
    static int told;          /* 50 or 100 once said */
    static int out_s, quiet_s;
    const app_cfg_t *c = config_get();
    if (idle) { told = 0; out_s = 0; quiet_s = 0; s_done = false; }
    if (!riding) return false;

    if (c->goal_kind == GOAL_ZONE) {
        int z = health_hr_zone_current();
        out_s = z >= 0 && z != c->goal_zone ? out_s + 1 : 0;
        if (quiet_s) quiet_s--;
        if (out_s < ZONE_WAIT_S || quiet_s) return false;
        quiet_s = ZONE_AGAIN_S;
        s_done = false;
        snprintf(title, nt, "%s", z < c->goal_zone ? "Aumenta il ritmo" : "Rallenta");
        snprintf(sub, ns, ov_tr("Zona %d, obiettivo zona %u"), z, c->goal_zone);
        return true;
    }

    int p = ov_goal_pct();
    int mark = p >= 100 ? 100 : p >= 50 ? 50 : 0;
    if (mark <= told) return false;
    told = mark;
    s_done = mark == 100;
    char want[16];
    ov_goal_label(want, sizeof want);
    snprintf(title, nt, "%s", mark == 100 ? "Obiettivo raggiunto" : "Metà obiettivo");
    snprintf(sub, ns, "%s", want);
    return true;
}
