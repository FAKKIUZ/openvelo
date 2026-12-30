/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/route.h
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (routes in openvelo/routes, elevation kept per point); see UPSTREAM.md. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "ov_store.h"
#include "fitread.h"

/* GPX routes / tracks for the map page.
 *
 * Files live in openvelo/routes/ (copy them there in USB storage
 * mode). The parser is a small scanner for <trkpt>/<rtept> lat/lon
 * attributes plus the <ele> child (time and everything else is ignored),
 * so any GPX 1.0/1.1 track or route works. Points are stored in PSRAM as Web
 * Mercator pixel coordinates at zoom 20 (int32, world = 2^28 px), which
 * lets the renderer place them with one multiply per point; very long
 * tracks are decimated to ROUTE_MAX_POINTS.
 *
 * route_load() runs in the calling task (menu, boot). The renderer reads
 * the arrays between route_lock() / route_unlock(). */

#define ROUTE_DIR        OV_ROUTES_DIR
#define ROUTE_NAME_MAX   40
#define ROUTE_PATH_MAX   (sizeof ROUTE_DIR + ROUTE_NAME_MAX + 1)
#define ROUTE_MAX_POINTS 16384

/* A route name is a .gpx file in ROUTE_DIR, a route of the original firmware
 * ("NAVIGATION/route_<n>.bin", read only, ov_vroute.c), a recorded ride (.fit in the
 * ride directory, loaded through fitread.c), or "dir/file" relative to the
 * card (the vendor's FITS/FIT/<epoch>.fit rides); route_path() resolves
 * it. NULL or "" clears. `reverse` loads the points end to start (ride the
 * track backwards). */
esp_err_t route_load(const char *name, bool reverse);
void route_path(const char *name, char *path, size_t n);
bool route_is_fit(const char *name);
void route_clear(void);
bool route_loaded(void);
const char *route_name(void);
float route_length_m(void);
uint32_t route_generation(void);          /* bumps on every load / clear */

/* Points of the loaded route (valid while locked). */
void route_lock(void);
void route_unlock(void);
size_t route_points(const int32_t **x20, const int32_t **y20);
/* Metres from the start and elevation in cm (INT32_MIN = none) of the same points (valid while locked). */
size_t route_profile(const float **cum_m, const int32_t **ele_cm);
/* Bounding box in microdegrees (valid when loaded). */
void route_bbox(int32_t *min_lat, int32_t *min_lon, int32_t *max_lat, int32_t *max_lon);

/* Position on the loaded route. route_track() (every valid GPS fix) finds
 * the rider on the track and route_remaining() gives the track distance
 * from there to the end, plus how far off the track the rider is. False
 * until a route is loaded and a fix has been seen.
 * openvelo: where the track uses a road twice, the stretch is the one that
 * goes the way of the rider, then the one that goes on from the last place;
 * it changes only after some fixes against it. course_deg counts above
 * 3 km/h, < 0 = unknown. */
void route_track(double lat, double lon, float course_deg, float speed_kmh);
/* openvelo: a ride starts. Close to the start of the route the rider is not at the end of a loop that finishes
 * there; anywhere else the place stays as it is. A route just loaded starts the same way. */
void route_ride_start(void);
bool route_remaining(float *remaining_m, float *off_track_m);
/* openvelo: the rider goes along the route the other way: what comes next on it is behind. True after 10 fixes against it
 * within 25 m (one on a stretch done long ago), with no other stretch that goes the right way; false again after 3 fixes
 * along it (within 50 m), more than 50 m away from it, and with a new ride or route. */
bool route_backwards(void);
/* openvelo: the rider is on a stretch done long ago (300 m or more before the last place ridden the right way): crossed,
 * or ridden the other way going home. False again after 150 m along it: then that part is ridden again. Off the route
 * such a stretch is never the place, so the end of the route is still ahead. */
bool route_behind(void);
/* openvelo: what is left to ride, for the rider: as route_remaining(), but on a stretch done long ago, or off the
 * route with the nearest stretch further on than the rider can have gone, it is counted from where the route was last followed. */
bool route_left(float *left_m, float *off_track_m);
/* openvelo: false when the last fix put on the route is older than `ms`: route_remaining() keeps the last value */
bool route_tracked_within(uint32_t ms);

/* Summary of a file for the preview screen, without touching the loaded
 * route: length, climb / descent (when the points carry <ele>, with a
 * 5 m hysteresis so GPS noise does not add up), bounding box and a thinned
 * copy of the points for a thumbnail. */
typedef struct {
    uint32_t npoints;                 /* points in the file */
    float len_m;
    bool has_ele;
    float climb_m, descent_m, min_ele_m, max_ele_m;
    int32_t min_lat, min_lon, max_lat, max_lon;   /* microdegrees */
    int32_t *x20, *y20;               /* thinned points, zoom-20 pixels (PSRAM) */
    int32_t *ele;                    /* elevation in cm of the same points, INT32_MIN = none */
    float *dist_m;                   /* distance of the same points from the start */
    size_t n;
    bool is_fit;
    fit_summary_t fit;                /* ride summary when the file is a FIT activity */
} route_info_t;

esp_err_t route_scan(const char *name, size_t max_points, route_info_t *info);
void route_info_free(route_info_t *info);

/* The same summary of a GPX file, in slices (a FIT file is not supported: route_scan_begin returns NULL, use route_scan).
 * route_scan_step reads about `max_bytes` and returns ROUTE_SCAN_MORE (call again), ESP_OK (done: `info` is filled, free it
 * with route_info_free) or an error. After ESP_OK or an error the scan is released and the pointer is dead. Stop early
 * with route_scan_cancel. */
#define ROUTE_SCAN_MORE 1
typedef struct route_scan route_scan_t;
route_scan_t *route_scan_begin(const char *name, size_t max_points);
int route_scan_step(route_scan_t *s, size_t max_bytes, route_info_t *info);
void route_scan_cancel(route_scan_t *s);

/* The name to show: the one written inside an original route, else `name` as it is. */
void route_title(const char *name, char *out, size_t n);

/* Lists the .gpx files in ROUTE_DIR and the original routes, newest first; returns the count (<= max).
 * `total` (may be NULL): how many there are, the oldest ones past `max` included. */
int route_list(char names[][ROUTE_NAME_MAX], int max, int *total);
