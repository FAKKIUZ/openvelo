/* "Rientro": while off the loaded route, the quickest way back along the roads.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <math.h>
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

#define OV_BACK_ARROW_M 200.0f    /* closer than this the arrow shows the turn, further the way ahead */
/* The arrow, and the words of the card, are for the turn. */
static inline bool ov_back_at_turn(float turn_m) { return turn_m >= 0 && turn_m <= OV_BACK_ARROW_M; }

/* The arrow of the way back, degrees from the course. line: where the line goes, against the course; turn_m, turn: metres
 * to its next turn (< 0: none) and the angle of that. A line that starts behind the rider asks to turn round first: the
 * angle of a turn that comes after that would point to the wrong side. Below 3 km/h the course means nothing: *behind and
 * the last arrow stay. */
#define OV_BACK_BEHIND  120.0f    /* degrees: more than this, the line starts behind */
#define OV_BACK_ROUND   100.0f    /* ... until it is less than this: around 120 the card does not change at every fix */
static inline float ov_back_arrow(float kmh, float line, float turn_m, float turn, float last, bool *behind)
{
    if (kmh > 3) *behind = fabsf(line) > (*behind ? OV_BACK_ROUND : OV_BACK_BEHIND);
    if (!*behind && ov_back_at_turn(turn_m)) return turn;
    return kmh > 3 ? line : last;
}

/* Where the rider is for the way back, from the route: off = metres from it, shown = a way back is shown. A stretch done
 * long ago (route_behind()) is not the route still to ride: crossed, the way back goes on; ridden the other way going
 * home, only the strip says so. */
#define OV_BACK_ON_M    25.0f     /* this close again: done */
#define OV_BACK_LEAVE_M 50.0f     /* further than this from the route for some seconds: compute */
typedef enum { OV_BACK_ON_ROUTE, OV_BACK_AWAY, OV_BACK_HOME } ov_back_where_t;
static inline ov_back_where_t ov_back_where(float off, bool behind, bool backwards, bool shown)
{
    if (behind) return backwards ? OV_BACK_HOME : OV_BACK_AWAY;
    return off <= OV_BACK_ON_M || (!shown && off <= OV_BACK_LEAVE_M) ? OV_BACK_ON_ROUTE : OV_BACK_AWAY;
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
bool ov_back_behind(void);             /* the line starts behind the rider: first turn round */
