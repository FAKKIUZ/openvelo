/* openvelo: which grid formats (ov_grid.h) each data field may take. One table, in ov_fieldfmt.c: a field that is
 * not in it is a plain value (number with name and unit). A new field needs a line there only when it is not a
 * plain value. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include "fields.h"
#include "ov_grid.h"

grid_mask_t field_formats(field_id_t id);   /* the formats it may take */
/* the formats the editor offers: some of those, without the ones where the text would be no larger. A widget already in
 * one of the others stays as it is. */
grid_mask_t field_offers(field_id_t id);
int field_pref_format(field_id_t id);       /* the one a new widget of it starts in, when it fits */
bool field_unique(field_id_t id);           /* at most one on a page (the map, the climb profile) */

/* true when every widget has a known field in an allowed format and no unique field is there twice */
bool ov_pagefmt_valid(const grid_page_t *p);

/* Brings a page saved by an older firmware to the formats of today; call it before ov_pagefmt_valid(), which refuses the
 * page otherwise. The map in 1x2 (too small to read) becomes 2x2 when the two cells beside it are free, else an empty
 * place. True when the page changed. */
bool ov_pagefmt_convert(grid_page_t *p);

/* Starts the page `p` from a model (ov_grid.h), keeping `vals` (data of the old page, in reading order): a value goes
 * in the first place whose format it may take. The places left take the usual data (speed, distance, ...; with the
 * climb profile, first those of the climb) that are not on the page yet. The map and the profile come with the models
 * that have a place for them. `enabled` stays. */
void ov_model_apply(int model, grid_page_t *p, const uint8_t *vals, int nvals);
