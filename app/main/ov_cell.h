/* openvelo: where the name, the value and the unit of a data page cell go, and with which font. Only measures text: no
 * LVGL objects, so it runs in a host test (test/app/test_ov_cell.c). SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include "lvgl.h"
#include "l10n.h"

#define CELL_PAD_H 6    /* free space at the two sides */
#define CELL_PAD_V 4    /* above the name and under the value */
#define CELL_NAME_H 23  /* CELL_PAD_V, the 12 px name (15 high) and 4 px of air before the value */

/* x is the offset of the centre from the centre of the cell, y the top */
typedef struct {
    char name[132];             /* the caption, shortened when the whole one does not fit; holds a whole point name (OV_TEXT_MAX) */
    int name_w, name_x;
    const lv_font_t *font;      /* of the value */
    int val_x, val_y;
    bool unit_on;               /* false without a unit or without data */
    int unit_x, unit_y;
} ov_cell_t;

/* "--", "--:--": nothing to show yet */
bool ov_cell_no_data(const char *text);
/* A cell `w` x `h`. `may_shorten`: the name is one of fields.c, not a text of the user. `keep`: the font in use, kept while there is no data (NULL: none yet). */
void ov_cell_layout(ov_cell_t *c, language_t lang, int w, int h, const char *name, bool may_shorten, const char *unit,
                    const char *text, const lv_font_t *keep);
