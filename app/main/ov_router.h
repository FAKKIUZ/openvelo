/* Quickest way back to a track on the road graph of an .ovroads file (tools/gen_roads.py).
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Pure C, reads the file in tiles as the search spreads. Not reentrant on one ov_router_t. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct { int32_t lat, lon; } ov_pt_t;           /* microdegrees */

typedef struct ov_router ov_router_t;

extern const float ov_road_cost[4][7];                 /* factor of a metre by profile and road class; never below 1 */

ov_router_t *ov_router_open(const char *path);          /* NULL: no file or not a road graph */
void ov_router_close(ov_router_t *r);
bool ov_router_covers(const char *path, ov_pt_t p);     /* p is inside the rectangle of the file; reads the header only */

/* Calls try_file for the files (n paths, `stride` bytes apart) whose rectangle holds `here`, `first` before the others,
 * until one returns a route (>= 2). Returns that, or 0 if no file holds `here`, OV_ROUTER_NO_ROAD if every file said so,
 * else the last other failure. *tried: how many files were tried. */
typedef int (*ov_router_try_t)(const char *path, void *ctx);
int ov_router_each(const char *paths, size_t stride, int n, ov_pt_t here, const char *first,
                   ov_router_try_t try_file, void *ctx, int *tried);

#define OV_ROUTER_NO_ROAD  -1   /* no road within 100 m of the position */
#define OV_ROUTER_NO_WAY   -2   /* the track cannot be reached (too far, or outside the file) */
#define OV_ROUTER_ERROR    -3   /* memory or read error */

/* Path from `from` along the roads to the first place where they meet the track (track[0..n), only
 * the part still to ride). course: degrees of travel, < 0 unknown (a start behind the rider costs more).
 * profile: 0 road, 1 gravel, 2 mtb, 3 trekking. Fills out (max points, thinned if longer), sets
 * *len_m. Returns the number of points (>= 2) or a negative OV_ROUTER_*. */
int ov_router_back(ov_router_t *r, ov_pt_t from, float course, const ov_pt_t *track, size_t n,
                   int profile, ov_pt_t *out, int max, float *len_m);
