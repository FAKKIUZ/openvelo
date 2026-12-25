/* openvelo: climbs and waypoints of the loaded route. Climbs are computed on the device from the elevations of its GPX (ovclimb.c).
 * Plain C (also built by the host tests); one thread only, except ov_climb_wpts(). SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "ov_ui.h"          /* ov_track_t */

/* Copies the route and finds its climbs. `x20`/`y20` are zoom-20 Web Mercator pixels, `cum_m` the metres from the
 * start, `ele_cm` the elevation (OV_ELE_UNKNOWN where the file has none). n == 0 forgets the route. */
bool ov_climb_load(const int32_t *x20, const int32_t *y20, const float *cum_m, const int32_t *ele_cm, size_t n);
const ov_track_t *ov_climb_track(void);   /* NULL when no route is loaded */
/* The route when a profile can be drawn: loaded, a position on it `known`, not more than OV_CLIMB_OFF_M away. Else NULL and
 * `*why`, the message to show (Italian). */
#define OV_CLIMB_OFF_M 50.0f
const ov_track_t *ov_climb_track_near(bool known, float off_m, const char **why);
void ov_climb_drop_climbs(void);          /* forgets the climbs found, keeps track and waypoints */
void ov_climb_keep_gain(uint32_t min_ascent_cm);   /* forgets the climbs that gain less than this (user filter, after ov_climb_load) */

/* Reads the <wpt> elements of the route's GPX and places on the loaded route those within OV_WPT_RADIUS_M of it,
 * once for every time the route passes there. Returns the number of places, -1 if the file cannot be read.
 * Call after ov_climb_load(). They are reached through ov_track_t.next_point. */
#define OV_WPT_RADIUS_M 75
int ov_climb_waypoints(const char *gpx_path);
/* The <wpt> read by the last ov_climb_waypoints() (first 16, file order), wherever they are on the route.
 * Copies the whole list out and returns how many: always one file's, safe from any task (the map draws them while the route changes). */
#define OV_WPT_MAX 16
#define OV_WPT_NAME_LEN 24   /* whole on the label (23 characters) */
typedef struct { int32_t lat, lon; char name[OV_WPT_NAME_LEN]; } ov_climb_wpt_t;   /* 1e-7 degrees */
int ov_climb_wpts(ov_climb_wpt_t out[OV_WPT_MAX]);

/* `along_m` = distance ridden along the route. Returns it in cm and publishes climb.active / distance_remaining /
 * ascent_remaining. on_route == false invalidates them and returns 0. */
uint32_t ov_climb_at(float along_m, bool on_route);

/* The first climb not yet finished at `along_m` that starts within `within_m` or is going on: its index, else -1.
 * *inside tells whether we are already in it. */
int ov_climb_near(float along_m, float within_m, bool *inside);

/* The first climb not yet finished at `along_m`, whatever its distance: what the climb page and its fields show. */
typedef struct {
    int index, count;           /* this climb (0-based) of `count` */
    uint8_t category;           /* 0 none, 1..5 = Cat. 4, 3, 2, 1, HC */
    bool before;                /* it has not started yet */
    float to_start_m;           /* before: metres to its foot, else 0 */
    float left_m;               /* metres to its top (its whole length before it starts) */
    float length_m;
    float avg_pct;              /* average gradient of the whole climb */
    bool have_up;
    float up_m;                 /* metres still to climb (from its foot before it starts) */
    bool have_grade;
    float grade_pct;            /* gradient of the next 100 m; not before the start, not in the last 20 m */
} ov_climb_info_t;
bool ov_climb_info(float along_m, ov_climb_info_t *out);   /* false: no climb ahead, no route or off it */
