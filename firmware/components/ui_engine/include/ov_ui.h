/* SPDX-License-Identifier: GPL-3.0-or-later
 * ui_engine, first prototype: the screens, drawn with LVGL. No ESP-IDF drivers (ADR 001).
 * Values come from the data-source registry; the route comes from an open `.ovroute`. Data pages (up to 10) come from
 * `openvelo.screen` JSON (ov_ui_set_screen); climb page and menu are fixed in code; profiles and themes are not read. Call everything from the LVGL task. Not in the firmware
 * build yet (no CMakeLists.txt); it has only run on the PC. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "ov_theme.h"
#include "ovroute.h"

/* The route behind the climb and map boxes of a data page: from an `.ovroute` (PC preview) or from a GPX (app/).
 * Coordinates in 1e-7 degrees, distances in cm from the start. */
typedef struct {
    void *ctx;
    uint32_t total_cm, climb_count;
    int32_t min_lat, min_lon, max_lat, max_lon;
    bool (*at)(void *ctx, uint32_t distance_cm, ov_point_t *out);
    bool (*climb)(void *ctx, uint32_t index, ovr_climb_t *out);
    /* optional: first named point after `distance_cm`; `*at_cm` is its distance from the start */
    bool (*next_point)(void *ctx, uint32_t distance_cm, const char **name, uint32_t *at_cm);
    int32_t max_elevation_cm;   /* optional, for the route profile: the highest point, OV_ELE_UNKNOWN without elevations */
} ov_track_t;

typedef enum { OV_UI_ACT_NONE, OV_UI_ACT_TOGGLE_PAUSE, OV_UI_ACT_RESTART, OV_UI_ACT_STOP } ov_ui_action_t;

#define OV_MAX_PAGES 10
/* Sets data page 0..9 from an `openvelo.screen` v1 document; pages are shown up to the first one not set. With none
 * set, three built-in pages are used. False: refused. Call before ov_ui_init, or followed by ov_ui_reload. */
bool ov_ui_set_screen(int index, const char *json, size_t length);
void ov_ui_clear_screens(void);
void ov_ui_reload(void);              /* after changing pages at run time */
void ov_ui_goto(int page);            /* data page; ignored if it does not exist */
/* Builds the screens on the default LVGL display and shows the first one. `route` may be NULL; else it must stay
 * open while the UI exists. */
void ov_ui_init(ovr_t *route);
/* Refreshes the visible screen. `route_distance_cm` is the position along the route. */
void ov_ui_update(uint32_t route_distance_cm, bool paused);
void ov_ui_key(uint8_t key);          /* short press: 0 top (power, ignored), 1 left, 2 right */
void ov_ui_step_page(int delta);      /* next/previous data screen; ignored in the menu */
void ov_ui_zoom(int delta);           /* pages with a map */
ov_ui_action_t ov_ui_take_action(void);
/* Wall clock for the status bar and the automatic theme (on the device: hal_utc_seconds). Position for the sun comes
 * from the registry; the last valid one is kept. */
void ov_ui_set_clock(bool known, int64_t unix_utc, int tz_offset_min);
/* Manual or automatic theme. The choice is NOT saved yet. */
void ov_ui_set_theme_mode(ov_theme_mode_t mode);
const char *ov_ui_screen_name(void);

/* Position, distance and interpolated elevation at a distance along the route. False on a read error. */
bool ov_route_at(ovr_t *route, uint32_t distance_cm, ov_point_t *out);
