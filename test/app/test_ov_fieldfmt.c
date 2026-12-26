/* Host test of app/main/ov_fieldfmt.c: the formats each data field may take. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ov_fieldfmt.h"

/* the ids that exist: the first few, the statistics, then the others up to FIELD_COUNT */
static bool known(int id) { return id < FIELD_STAT_BASE || (id >= FIELD_STAT_BASE && id < FIELD_STAT_END) || (id >= FIELD_DISTANCE && id < FIELD_COUNT); }

int main(void)
{
    int nknown = 0;
    for (int id = 0; id < FIELD_COUNT; id++) {
        if (!known(id)) continue;
        nknown++;
        grid_mask_t m = field_formats((field_id_t)id);
        assert(m != 0 && (m & ~GRID_ALL) == 0);                 /* something is allowed, nothing unknown */
        int pref = field_pref_format((field_id_t)id);
        assert(pref >= 0 && pref < GRID_FMT_COUNT && (m & GRID_BIT(pref)));   /* the start format is one of them */
        for (int f = 0; f < GRID_FMT_COUNT; f++)
            if (m & GRID_BIT(f)) assert(grid_fmt_cols(f) <= GRID_COLS && grid_fmt_rows(f) <= GRID_ROWS);
    }
    assert(nknown > 60);

    /* a plain value takes the small formats, the map and the profile do not */
    assert(field_formats(FIELD_STAT(STAT_SPEED, AGG_CUR)) & GRID_BIT(GRID_1x1));
    assert(!(field_formats(FIELD_STAT(STAT_SPEED, AGG_CUR)) & GRID_BIT(GRID_2x4)));
    assert(!(field_formats(FIELD_MAP) & GRID_BIT(GRID_1x1)) && !(field_formats(FIELD_MAP) & GRID_BIT(GRID_1x2)));
    assert(!(field_formats(FIELD_MAP) & GRID_BIT(GRID_2x1)) && (field_formats(FIELD_MAP) & GRID_BIT(GRID_2x5)));
    assert(field_formats(FIELD_CLIMB_PROFILE) == (GRID_BIT(GRID_2x2) | GRID_BIT(GRID_2x3)));
    assert(field_formats(FIELD_ROUTE_PROFILE) == (GRID_BIT(GRID_2x2) | GRID_BIT(GRID_2x3)) && field_pref_format(FIELD_ROUTE_PROFILE) == GRID_2x2);
    assert(field_formats(FIELD_HR_ZONE_BAR) == GRID_BIT(GRID_2x1) && field_pref_format(FIELD_HR_ZONE_BAR) == GRID_2x1);
    assert(field_offers(FIELD_PWR_ZONE_BAR) == GRID_BIT(GRID_2x1) && field_pref_format(FIELD_PWR_ZONE_BAR) == GRID_2x1);
    assert(field_offers(FIELD_NEXT_TURN) == (GRID_BIT(GRID_2x1) | GRID_BIT(GRID_2x2)) && field_pref_format(FIELD_NEXT_TURN) == GRID_2x1 && field_unique(FIELD_NEXT_TURN));
    for (int f = FIELD_HR_GRAPH; f <= FIELD_SPEED_GRAPH; f++)
        assert(field_offers((field_id_t)f) == (GRID_BIT(GRID_2x2) | GRID_BIT(GRID_2x3)) && field_pref_format((field_id_t)f) == GRID_2x2 && !field_unique((field_id_t)f));
    assert(field_formats(FIELD_NONE) == GRID_ALL);
    assert(field_unique(FIELD_MAP) && field_unique(FIELD_CLIMB_PROFILE) && field_unique(FIELD_ROUTE_PROFILE) && !field_unique(FIELD_DISTANCE));

    /* validity: format, unknown field, a unique field twice */
    grid_page_t p = { .enabled = 1 };
    assert(grid_add(&p, FIELD_MAP, 0, 0, field_formats(FIELD_MAP), field_pref_format(FIELD_MAP)) == 0 && p.w[0].fmt == GRID_2x3);
    assert(grid_add(&p, FIELD_DISTANCE, 0, 3, field_formats(FIELD_DISTANCE), field_pref_format(FIELD_DISTANCE)) == 1 && p.w[1].fmt == GRID_1x1);
    assert(ov_pagefmt_valid(&p));
    p.w[1].fmt = GRID_2x4; assert(!ov_pagefmt_valid(&p));
    p.w[1].fmt = GRID_1x1; p.w[1].field = FIELD_COUNT; assert(!ov_pagefmt_valid(&p));
    p.w[0].fmt = GRID_2x2; p.w[1].row = 2; p.w[1].field = FIELD_MAP; p.w[1].fmt = GRID_2x2; assert(!ov_pagefmt_valid(&p));   /* two maps */

    /* the editor offers a part of what a page may hold: times and texts are no larger in 2x3 than in 2x2 */
    for (int id = 0; id < FIELD_COUNT; id++) {
        if (!known(id)) continue;
        grid_mask_t o = field_offers((field_id_t)id);
        assert(o && !(o & ~field_formats((field_id_t)id)) && (o & GRID_BIT(field_pref_format((field_id_t)id))));
    }
    assert(field_offers(FIELD_DISTANCE) & GRID_BIT(GRID_2x3));
    assert(!(field_offers(FIELD_SESSION_TIME) & GRID_BIT(GRID_2x3)) && !(field_offers(FIELD_HEADING) & GRID_BIT(GRID_2x3)));
    assert(field_formats(FIELD_SESSION_TIME) & GRID_BIT(GRID_2x3));   /* one already there stays valid */

    /* the map in 1x2 of older pages: 2x2 when the cells beside it are free, on either side; else an empty place */
    for (int col = 0; col < 2; col++) {
        grid_page_t q = { .enabled = 1, .n = 2, .w = { { FIELD_MAP, (uint8_t)col, 0, GRID_1x2 }, { FIELD_DISTANCE, 0, 2, GRID_2x1 } } };
        assert(!ov_pagefmt_valid(&q) && ov_pagefmt_convert(&q) && ov_pagefmt_valid(&q));
        assert(q.n == 2 && q.w[0].field == FIELD_MAP && q.w[0].fmt == GRID_2x2 && q.w[0].col == 0 && q.w[1].field == FIELD_DISTANCE);
        assert(!ov_pagefmt_convert(&q));   /* once */
    }
    grid_page_t full = { .enabled = 1, .n = 2, .w = { { FIELD_MAP, 0, 0, GRID_1x2 }, { FIELD_DISTANCE, 1, 1, GRID_1x1 } } };
    assert(ov_pagefmt_convert(&full) && ov_pagefmt_valid(&full));
    assert(full.n == 2 && full.w[0].field == FIELD_NONE && full.w[0].fmt == GRID_1x2 && full.w[1].field == FIELD_DISTANCE);
    grid_page_t junk;
    memset(&junk, 0xFF, sizeof junk);
    assert(!ov_pagefmt_convert(&junk));   /* bytes that are not a page are left alone */

    /* a model keeps the data that may take its places; the long text goes where a wide place is */
    uint8_t vals[10] = { FIELD_NEXT_POINT, FIELD_DISTANCE, FIELD_SESSION_TIME, FIELD_STAT(STAT_SPEED, AGG_CUR), FIELD_HEADING, FIELD_SATS, FIELD_BATTERY_PCT, FIELD_LAPS, FIELD_CALORIES, FIELD_GOAL };
    for (int m = 0; m < grid_model_count(); m++) {
        grid_page_t pg = { .enabled = 1 };
        ov_model_apply(m, &pg, vals, 10);
        assert(ov_pagefmt_valid(&pg) && pg.enabled == 1 && pg.n == grid_model_widgets(m));
        for (int i = 0; i < grid_model_widgets(m); i++) {   /* every place can hold a number, or already has the map or the climb */
            field_id_t f = pg.w[i].field == FIELD_MAP || pg.w[i].field == FIELD_CLIMB_PROFILE ? pg.w[i].field : FIELD_DISTANCE;
            assert(field_formats(f) & GRID_BIT(pg.w[i].fmt));
        }
    }
    grid_page_t tb = { .enabled = 0 };
    static const uint8_t time_first[2] = { FIELD_SESSION_TIME, FIELD_DISTANCE };
    ov_model_apply(grid_model_index("Tre blocchi"), &tb, time_first, 2);
    assert(tb.w[0].field == FIELD_DISTANCE && tb.w[1].field == FIELD_SESSION_TIME);   /* the 2x3 place is for the number */
    ov_model_apply(grid_model_index("Righe larghe"), &tb, vals, 10);
    assert(tb.w[0].field == FIELD_NEXT_POINT && tb.w[1].field == FIELD_DISTANCE && tb.w[4].field == FIELD_HEADING);
    ov_model_apply(grid_model_index("Tutto piccolo"), &tb, vals, 10);
    assert(tb.w[0].field == FIELD_DISTANCE && tb.w[7].field == FIELD_CALORIES && tb.w[8].field == FIELD_GOAL
           && tb.w[9].field == FIELD_STAT(STAT_SPEED, AGG_AVG));   /* the long text has no place: left out; the first usual value not there yet */
    ov_model_apply(grid_model_index("Salita"), &tb, vals, 2);
    assert(tb.w[4].field == FIELD_CLIMB_PROFILE && tb.w[0].field == FIELD_DISTANCE && tb.w[1].field == FIELD_CLIMB_LEFT && tb.w[3].field == FIELD_CLIMB_GRADE);

    /* from an empty page: no place left empty, nothing twice */
    for (int m = 0; m < grid_model_count(); m++) {
        grid_page_t pg = { .enabled = 1 };
        ov_model_apply(m, &pg, NULL, 0);
        assert(ov_pagefmt_valid(&pg) && pg.n == grid_model_widgets(m));
        for (int i = 0; i < pg.n; i++) {
            assert(pg.w[i].field != FIELD_NONE);
            for (int k = 0; k < i; k++) assert(pg.w[i].field != pg.w[k].field);
        }
    }
    ov_model_apply(grid_model_index("Tre blocchi"), &tb, NULL, 0);
    assert(tb.w[0].field == FIELD_STAT(STAT_SPEED, AGG_CUR) && tb.w[1].field == FIELD_DISTANCE && tb.w[2].field == FIELD_SESSION_TIME);
    ov_model_apply(grid_model_index("Salita"), &tb, NULL, 0);
    assert(tb.w[0].field == FIELD_CLIMB_LEFT && tb.w[1].field == FIELD_CLIMB_UP && tb.w[2].field == FIELD_CLIMB_GRADE && tb.w[3].field == FIELD_CLIMB_AVG);
    printf("ov_fieldfmt ok\n");
    return 0;
}
