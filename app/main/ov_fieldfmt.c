/* openvelo: formats of the data fields, see ov_fieldfmt.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include "ov_fieldfmt.h"

#define B GRID_BIT

/* groups of formats: a plain value, a text that does not shrink, the map, the profiles and the graphs */
#define FMT_VALUE (B(GRID_1x1) | B(GRID_2x1) | B(GRID_1x2) | B(GRID_2x2) | B(GRID_2x3))
#define FMT_TEXT  (B(GRID_2x1) | B(GRID_2x2))
#define FMT_MAP   (B(GRID_2x2) | B(GRID_2x3) | B(GRID_2x4) | B(GRID_2x5))   /* saved pages may have 1x2: ov_pagefmt_convert() */
#define FMT_PROF  (B(GRID_2x2) | B(GRID_2x3))

/* Only the fields that are not plain values. `pref` = grid_fmt_t, `unique` = one per page. */
static const struct { field_id_t id; grid_mask_t mask; uint8_t pref; bool unique; } k_special[] = {
    { FIELD_NONE,          GRID_ALL,  GRID_1x1, false },   /* a placeholder, drawn as "+" */
    { FIELD_NEXT_POINT,    FMT_TEXT,  GRID_2x1, false },   /* the name of the point is the caption: long */
    { FIELD_MAP,           FMT_MAP,   GRID_2x3, true },
    { FIELD_CLIMB_PROFILE, FMT_PROF,  GRID_2x3, true },
    { FIELD_ROUTE_PROFILE, FMT_PROF,  GRID_2x2, true },
    { FIELD_HR_ZONE_BAR,   B(GRID_2x1), GRID_2x1, false },
    { FIELD_PWR_ZONE_BAR,  B(GRID_2x1), GRID_2x1, false },
    { FIELD_NEXT_TURN,     FMT_TEXT,  GRID_2x1, true },
    { FIELD_HR_GRAPH,      FMT_PROF,  GRID_2x2, false },
    { FIELD_PWR_GRAPH,     FMT_PROF,  GRID_2x2, false },
    { FIELD_SPEED_GRAPH,   FMT_PROF,  GRID_2x2, false },
};
#define N_SPECIAL ((int)(sizeof k_special / sizeof k_special[0]))

static int special(field_id_t id)
{
    for (int i = 0; i < N_SPECIAL; i++) if (k_special[i].id == id) return i;
    return -1;
}

grid_mask_t field_formats(field_id_t id)
{
    int i = special(id);
    return i >= 0 ? k_special[i].mask : FMT_VALUE;
}

grid_mask_t field_offers(field_id_t id)
{
    grid_mask_t m = field_formats(id);
    switch (id) {   /* a time fills the width in 2x2 already, words stop at the largest text font */
    case FIELD_TIME_OF_DAY: case FIELD_SESSION_TIME: case FIELD_TOTAL_TIME: case FIELD_LAP_TIME: case FIELD_PRELAP_TIME: case FIELD_ZONE_TIME:
    case FIELD_TIME_LEFT: case FIELD_ARRIVAL:
    case FIELD_HEADING: case FIELD_HR_ZONE: case FIELD_PWR_ZONE: case FIELD_CLIMB_CAT:
    case FIELD_GEAR: case FIELD_GEAR_FRONT: case FIELD_GEAR_COMBO:
        return m & (grid_mask_t)~B(GRID_2x3);
    default:
        return m;
    }
}

int field_pref_format(field_id_t id)
{
    int i = special(id);
    return i >= 0 ? k_special[i].pref : GRID_1x1;
}

bool field_unique(field_id_t id)
{
    int i = special(id);
    return i >= 0 && k_special[i].unique;
}

bool ov_pagefmt_valid(const grid_page_t *p)
{
    if (!grid_valid(p)) return false;
    for (int i = 0; i < p->n; i++) {
        if (p->w[i].field >= FIELD_COUNT || !(field_formats(p->w[i].field) & GRID_BIT(p->w[i].fmt))) return false;
        if (!field_unique(p->w[i].field)) continue;
        for (int k = 0; k < i; k++) if (p->w[k].field == p->w[i].field) return false;
    }
    return true;
}

bool ov_pagefmt_convert(grid_page_t *p)
{
    if (!grid_valid(p)) return false;
    bool changed = false;
    for (int i = 0; i < p->n; i++) {
        grid_widget_t *g = &p->w[i];
        if (g->field != FIELD_MAP || g->fmt != GRID_1x2) continue;
        if (grid_fit_mask(p, i, 0, g->row) & B(GRID_2x2)) {
            g->col = 0;
            g->fmt = GRID_2x2;
        } else {
            g->field = FIELD_NONE;
        }
        changed = true;
    }
    return changed;
}

/* what most riders look at, for the places of a model the old page has no data for; as many as a page holds */
static const field_id_t k_usual[] = {
    FIELD_STAT(STAT_SPEED, AGG_CUR), FIELD_DISTANCE, FIELD_SESSION_TIME, FIELD_STAT(STAT_SPEED, AGG_AVG),
    FIELD_STAT(STAT_ALTITUDE, AGG_CUR), FIELD_TIME_OF_DAY, FIELD_STAT(STAT_HR, AGG_CUR), FIELD_STAT(STAT_CADENCE, AGG_CUR),
    FIELD_STAT(STAT_SPEED, AGG_MAX), FIELD_BATTERY_PCT,
};
_Static_assert(sizeof k_usual / sizeof k_usual[0] >= GRID_MAX_WIDGETS, "a full page of small values");
static const field_id_t k_usual_climb[] = { FIELD_CLIMB_LEFT, FIELD_CLIMB_UP, FIELD_CLIMB_GRADE, FIELD_CLIMB_AVG };   /* also the factory climb page */

static bool page_has(const grid_page_t *p, field_id_t id)
{
    for (int i = 0; i < p->n; i++) if (p->w[i].field == id) return true;
    return false;
}

/* each empty place takes the first of `ids` that is not on the page and may have its format */
static void fill_empty(grid_page_t *p, const field_id_t *ids, int n)
{
    for (int i = 0; i < p->n; i++) {
        for (int k = 0; k < n && p->w[i].field == FIELD_NONE; k++) {
            if (!page_has(p, ids[k]) && (field_offers(ids[k]) & GRID_BIT(p->w[i].fmt))) p->w[i].field = ids[k];
        }
    }
}

void ov_model_apply(int model, grid_page_t *p, const uint8_t *vals, int nvals)
{
    if (!grid_model_apply(model, p, NULL, 0, FIELD_MAP, FIELD_CLIMB_PROFILE)) return;
    bool used[GRID_MAX_WIDGETS] = { false };
    if (nvals > GRID_MAX_WIDGETS) nvals = GRID_MAX_WIDGETS;
    for (int i = 0; i < p->n; i++) {
        if (p->w[i].field != FIELD_NONE) continue;   /* the map or the profile */
        for (int k = 0; k < nvals; k++) {
            if (used[k] || !(field_offers(vals[k]) & GRID_BIT(p->w[i].fmt))) continue;
            p->w[i].field = vals[k];
            used[k] = true;
            break;
        }
    }
    if (page_has(p, FIELD_CLIMB_PROFILE)) fill_empty(p, k_usual_climb, sizeof k_usual_climb / sizeof k_usual_climb[0]);
    fill_empty(p, k_usual, sizeof k_usual / sizeof k_usual[0]);
}
