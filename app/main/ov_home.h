/* openvelo: Home page and status bar, drawn after the screens in the design canvas (09/12/2026).
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Call from the LVGL task or with the LVGL lock held. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

typedef struct {
    void (*on_activity)(int profile);   /* a profile card was tapped */
    void (*on_row)(int row);            /* 0 Sensori, 1 Percorsi, 2 Allenamento, 3 Storico, 4 Impostazioni */
} ov_home_cb_t;

/* Builds the status bar and the scrolling Home inside page (240x320). */
void ov_home_build(lv_obj_t *page, const ov_home_cb_t *cb);

/* Status bar: kept up to date by ui.c. gps: 0 no data, 1 searching, 2 fix. */
/* The bar lives on the top layer; shown on Home and on the pages of ov_pages, hidden on ride pages. */
void ov_bar_show(bool on);
/* A ride is being recorded: red dot and ride time next to the clock. */
void ov_bar_set_lock(bool on);   /* padlock in the bar */
void ov_bar_set_rec(int state);   /* 0 off, 1 recording, 2 paused */
void ov_bar_set_battery(uint8_t pct);
void ov_bar_set_charging(bool on);   /* bolt on the battery icon */
void ov_bar_set_temp(int16_t temp_c100);
void ov_bar_set_gps(int state);
void ov_bar_set_sensors(int live);
void ov_bar_apply(void);   /* after config bar_hide changes */

/* Home content. Totals come from the ride history once it keeps them (0 until then). */
void ov_home_set_totals(uint32_t km, uint32_t minutes);
void ov_home_units(void);   /* openvelo: redraws the totals in the units now chosen */
void ov_home_set_sensors(int live, int paired);
void ov_home_set_route(const char *name, uint32_t length_m);   /* name NULL: no route */
void ov_home_set_history(int rides);
/* Card colour (0xRRGGBB, index 0 .. OV_COLORS-1; dark_text: text on it is dark) and bike icon (0 .. OV_TYPES-1). */
uint32_t ov_home_profile_color(int i, bool *dark_text);
const lv_image_dsc_t *ov_home_profile_icon(int i);
const lv_image_dsc_t *ov_home_profile_icon_small(int i);   /* 17 px, for the tile in the lists */
/* The bike in use changed: name, icon and km. */
void ov_home_refresh(void);
/* Theme changed: refresh colours that are not themed styles. */
void ov_home_theme(void);
/* Scrolls back to the top and to the current profile card (when Home is shown again). */
void ov_home_reset(void);
