/* openvelo: climbs, next point and profiles of the followed route, for the data pages. SPDX-License-Identifier: GPL-3.0-or-later
 * All calls with the LVGL lock held. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"
#include "ov_climb.h"

/* openvelo: the next waypoint ahead on the route and how far it is; false without one or off the route. */
bool ov_ride_next_point(const char **name, float *metres);
/* The climb ahead of the rider (see ov_climb_info); false off the route, on it the other way (route_backwards), without climbs or with them switched off. */
bool ov_ride_climb_info(ov_climb_info_t *out);
lv_obj_t *ov_ride_climbprof_create(lv_obj_t *parent, int x, int y, int w, int h);   /* the climb profile (FIELD_CLIMB_PROFILE) */
/* `edit`, here and for the route: for the editor, an invented route when there is nothing to draw */
void ov_ride_climbprof_update(lv_obj_t *obj, bool edit);
lv_obj_t *ov_ride_routeprof_create(lv_obj_t *parent, int x, int y, int w, int h);   /* the whole route (FIELD_ROUTE_PROFILE) */
void ov_ride_routeprof_update(lv_obj_t *obj, bool edit);
bool ov_ride_has_climbs(void);   /* the loaded route has climbs (and they are not switched off) */
int ov_ride_climb_near(float within_m);   /* the climb ahead or going on (see ov_climb_near), OV_CLIMBAUTO_NONE = none or on the route the other way, OV_CLIMBAUTO_OFF = off the route */
