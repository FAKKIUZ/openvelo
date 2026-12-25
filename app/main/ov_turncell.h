/* openvelo: the next turn in a cell of a data page (FIELD_NEXT_TURN): arrow, distance, street. The turn comes from ov_nav.c.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * LVGL lock held. */
#pragma once
#include "lvgl.h"

/* `alone`: it updates itself, for the editor, which draws its page only once. */
lv_obj_t *ov_turncell_create(lv_obj_t *parent, int w, int h, bool alone);
void ov_turncell_update(lv_obj_t *obj);
