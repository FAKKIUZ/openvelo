/* openvelo: our ride pages (ui_engine) inside the application. SPDX-License-Identifier: GPL-3.0-or-later
 * Pages come from openvelo/config/screens/page1.json .. page10.json (up to the first missing one), else one built-in
 * page.
 * All calls with the LVGL lock held. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"
#include "ov_climb.h"

int ov_ride_count(void);
/* openvelo: the next waypoint ahead on the route and how far it is; false without one or off the route. */
bool ov_ride_next_point(const char **name, float *metres);
/* `obj` is an empty 240x320 object for page `index`; menu_cb is the top right button. */
void ov_ride_build(int index, lv_obj_t *obj, lv_event_cb_t menu_cb);
/* The climb ahead of the rider (see ov_climb_info); false off the route, on it the other way (route_backwards), without climbs or with them switched off. */
bool ov_ride_climb_info(ov_climb_info_t *out);
lv_obj_t *ov_ride_climbprof_create(lv_obj_t *parent, int x, int y, int w, int h);   /* the climb profile (FIELD_CLIMB_PROFILE) */
void ov_ride_climbprof_update(lv_obj_t *obj);
lv_obj_t *ov_ride_routeprof_create(lv_obj_t *parent, int x, int y, int w, int h);   /* the whole route (FIELD_ROUTE_PROFILE) */
void ov_ride_routeprof_update(lv_obj_t *obj);
bool ov_ride_has_climbs(void);   /* the loaded route has climbs (and they are not switched off) */
int ov_ride_climb_near(float within_m);   /* the climb ahead or going on (see ov_climb_near), OV_CLIMBAUTO_NONE = none or on the route the other way, OV_CLIMBAUTO_OFF = off the route */
void ov_ride_refresh(int index);   /* publishes the application's values to the data sources and redraws */
