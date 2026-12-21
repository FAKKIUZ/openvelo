/* "Rientro": while off the loaded route, the quickest way back along the roads.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OV_BACK_OFF_STRIP_S 10   /* seconds off the track (> 50 m) before the "Fuori percorso" strip shows; also tells ov_back_arrived() the rider was off */

#define OV_BACK_BEHIND_M 300.0f   /* the way back may aim this far behind where the route was last followed [provisional, HW] */
#define OV_BACK_SKIP_M   2000.0f  /* ... and this far ahead of it: a close stretch further on (the return leg) is not a target */

/* Part of the route the way back may aim at: from lo to hi metres. */
static inline void ov_back_window(float on_m, float *lo, float *hi)
{
    *lo = on_m > OV_BACK_BEHIND_M ? on_m - OV_BACK_BEHIND_M : 0;
    *hi = on_m + OV_BACK_SKIP_M;
}

void ov_back_start(void);              /* starts its task; roads: openvelo/maps/ *.ovroads */
bool ov_back_enabled(void);            /* setting "Rientro"; off: no way back, no strip, no toast, no tone */
bool ov_back_active(void);             /* a way back is shown */
/* Why there is no way back while off the route (the last attempt failed); OV_BACK_OK: nothing wrong or not tried yet. */
typedef enum { OV_BACK_OK, OV_BACK_NO_ROADS_FILE, OV_BACK_NO_ROAD, OV_BACK_OTHER } ov_back_fail_t;
ov_back_fail_t ov_back_fail(void);
const char *ov_back_fail_text(ov_back_fail_t why);   /* Italian text (a key of ov_tr.inc), "" for OV_BACK_OK */
uint32_t ov_back_generation(void);     /* bumps when the line changes */
uint32_t ov_back_arrived(void);        /* bumps when the rider is back on the track after being off it */
/* The line as Web Mercator pixels at zoom 20, valid while locked; 0 points when not active. */
void ov_back_lock(void);
void ov_back_unlock(void);
size_t ov_back_points(const int32_t **x20, const int32_t **y20);
/* What the card shows: metres still to the track, the arrow (degrees from the direction of travel,
 * + = right), the metres to the next turn (< 0: none before the track) and the street it leads into
 * (name has OV_TURN_NAME bytes, "" if unknown). */
bool ov_back_info(float *left_m, float *angle, float *turn_m, char *name);
