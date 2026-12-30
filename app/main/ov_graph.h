/* openvelo: the last 18 minutes of heart rate, power or speed, in a cell of a data page (FIELD_HR_GRAPH, FIELD_PWR_GRAPH,
 * FIELD_SPEED_GRAPH): name of the value, live value, a column of 2 px every 10 seconds. SPDX-License-Identifier: GPL-3.0-or-later
 * LVGL lock held. */
#pragma once
#include <stdint.h>
#include "lvgl.h"
#include "fields.h"

/* Values at the foot and at the top of the drawing: those of the columns, or `least` apart around them, never below 0.
 * False without a column that has a value. */
bool ov_graph_range(const uint16_t *cols, int n, int least, int *low, int *high);

/* `edit`: for the editor, without data it shows an example */
lv_obj_t *ov_graph_create(lv_obj_t *parent, field_id_t field, int w, int h, bool edit);
void ov_graph_update(lv_obj_t *obj);
