/* openvelo: the training zones as a bar, in a cell of a data page (FIELD_HR_ZONE_BAR, FIELD_PWR_ZONE_BAR): number of the
 * zone, bar with a mark, live value. SPDX-License-Identifier: GPL-3.0-or-later
 * LVGL lock held. */
#pragma once
#include "lvgl.h"
#include "fields.h"

/* Place of `v` on a bar of `zones` equal parts, 0 to 1000. low(z) is the value where zone z (1..zones) starts; the last
 * zone, which has no end, is drawn as wide as the one before it. Below zone 1 the place is 0. */
int ov_zonebar_at(int zones, int (*low)(int z), int v);

/* `edit`: for the editor, without data it shows an example */
lv_obj_t *ov_zonebar_create(lv_obj_t *parent, field_id_t field, int w, int h, bool edit);
void ov_zonebar_update(lv_obj_t *obj);
