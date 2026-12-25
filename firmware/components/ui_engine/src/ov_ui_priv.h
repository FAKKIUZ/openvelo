/* SPDX-License-Identifier: GPL-3.0-or-later
 * Shared between the files of ui_engine. */
#pragma once
#include "lvgl.h"
#include "ov_theme.h"
#include "ov_ui.h"

/* One shared style per colour role. Widgets add these and never set a colour themselves. */
typedef struct {
    lv_style_t screen, surface, line, text, muted, speed, nav, sensor, warn;
    lv_style_t fill_surface, fill_accent, fill_warn, on_accent, line_nav;
} ov_styles_t;
extern ov_styles_t ov_st;
void ov_style_init(void);                     /* once, before any screen is built */
void ov_style_set_night(bool night);          /* repaints when it changes */
const ov_palette_t *ov_palette(void);        /* the palette on screen, for custom drawing */
bool ov_ui_night(void);
ov_theme_mode_t ov_ui_theme_mode_now(void);
const lv_font_t *ov_ui_font(const lv_font_t *font);   /* the app swaps in its accented fonts */
const char *ov_ui_tr(const char *italian);   /* the text in the language of the app; unknown text comes back as it is */
bool ov_ui_imperial(void);   /* miles and feet on screen, from the app settings */
int ov_ui_hour(int hour);    /* 24 h to what the clock setting shows */

lv_obj_t *ov_box(lv_obj_t *parent, int x, int y, int w, int h);
lv_obj_t *ov_label(lv_obj_t *parent, const lv_font_t *font, lv_style_t *color, const char *text);

/* mini menu (ov_mini.c); the callback decides whether to close it */
typedef enum { OV_MINI_HOME, OV_MINI_ROUTES, OV_MINI_RESUME, OV_MINI_STOP, OV_MINI_COUNT } ov_mini_item_t;
typedef void (*ov_mini_cb_t)(ov_mini_item_t item);
void ov_mini_open(ov_mini_cb_t cb);           /* "Riprendi" selected */
void ov_mini_close(void);
bool ov_mini_is_open(void);
void ov_mini_next(void);
void ov_mini_select(void);
void ov_mini_note(const char *text);

int ov_screen_count(void);                    /* data pages; loads the built-in ones if none was set */
const char *ov_screen_name(int index);
/* the number or clock widget at (x, y) of the screen, as its position in the JSON "widgets" array; -1 if none */
int ov_screen_widget_at(int index, int x, int y);
bool ov_screen_zoom(int index, int delta);    /* false: the page has no map */
void ov_screen_build(int index, lv_obj_t *screen, lv_event_cb_t menu_cb, const ov_track_t *route);
void ov_screen_set_gps_band(bool on);
void ov_screen_update(int index, const ov_track_t *route, uint32_t progress_cm, bool paused, bool clock_known, int minutes_of_day);

/* The climb profile (ov_screen.c): header, elevation in colour by gradient, foot, in a w x h box of `parent`. Draw it again
 * with the distance ridden along the route, in cm. `route` NULL: nothing to draw, `why` (Italian) says it instead. `gen`
 * changes with the route or its climbs: the profile is read again. It frees itself with its parent. */
#define OV_CLIMBPROF_HEAD 23   /* height of the header; ov_ride.c checks that it is the caption line of a data page cell */
lv_obj_t *ov_climbprof_create(lv_obj_t *parent, int x, int y, int w, int h);
void ov_climbprof_update(lv_obj_t *obj, const ov_track_t *route, uint32_t gen, uint32_t progress, const char *why);

/* The profile of the whole route (ov_screen.c): `title`, the elevation (a climb in the colour of its average gradient, the
 * rest grey), length and highest point. As the climb profile, but it draws only when something on it changes. */
lv_obj_t *ov_routeprof_create(lv_obj_t *parent, int x, int y, int w, int h, const char *title);
void ov_routeprof_update(lv_obj_t *obj, const ov_track_t *route, uint32_t gen, uint32_t progress, const char *why);
