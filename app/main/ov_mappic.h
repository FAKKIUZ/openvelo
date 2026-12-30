/* openvelo: a small drawing of the map, for its cell in the editor of the data pages: roads, a route and the rider, in the
 * colours of the map (mapview.c). Not a real place. SPDX-License-Identifier: GPL-3.0-or-later
 * LVGL lock held. */
#pragma once
#include "lvgl.h"

/* fills `box`, w x h: takes the place of its background, under its border and its outline (the frame of the chosen cell) */
void ov_mappic_fill(lv_obj_t *box, int w, int h);
