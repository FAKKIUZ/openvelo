/* openvelo: the data pages of each activity, see ov_actpages.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "ov_actpages.h"
#include "fields.h"
#include "ov_fieldfmt.h"
#include "ov_store.h"

static const char *TAG = "actpages";

#define VERSION 2   /* 1 = the layouts of layouts.c: not read any more, those pages start again from the factory ones */

typedef struct {
    uint8_t version;
    page_cfg_t page[CFG_PAGES];
} blob_t;

_Static_assert(sizeof(blob_t) <= 512, "one slot holds at most OV_SLOT_MAX bytes");

/* the first page of a ride: one big figure, then one wide and two pairs (the shape the old "6C" had) */
static void big_and_pairs(grid_page_t *p, const field_id_t f[6])
{
    memset(p, 0, sizeof *p);
    p->enabled = 1;
    const grid_widget_t w[6] = { { f[0], 0, 0, GRID_2x2 }, { f[1], 0, 2, GRID_2x1 }, { f[2], 0, 3, GRID_1x1 },
                                 { f[3], 1, 3, GRID_1x1 }, { f[4], 0, 4, GRID_1x1 }, { f[5], 1, 4, GRID_1x1 } };
    memcpy(p->w, w, sizeof w);
    p->n = 6;
}

static void from_model(grid_page_t *p, bool enabled, const char *model, const field_id_t *vals, int n, field_id_t map)
{
    memset(p, 0, sizeof *p);
    p->enabled = enabled;
    grid_model_apply(grid_model_index(model), p, vals, n, map, 0);
}

void ov_actpages_factory(page_cfg_t out[CFG_PAGES])
{
    static const field_id_t p1[] = {
        FIELD_STAT(STAT_SPEED, AGG_CUR), FIELD_ROUTE_LEFT, FIELD_DISTANCE, FIELD_SESSION_TIME,
        FIELD_STAT(STAT_ALTITUDE, AGG_CUR), FIELD_STAT(STAT_HR, AGG_CUR),
    };
    static const field_id_t p2[] = {
        FIELD_TIME_OF_DAY, FIELD_STAT(STAT_ALTITUDE, AGG_CUR),
        FIELD_STAT(STAT_TEMP, AGG_CUR), FIELD_STAT(STAT_PRESSURE, AGG_CUR),
        FIELD_STAT(STAT_SPEED, AGG_MAX), FIELD_STAT(STAT_HR, AGG_MAX),
    };
    static const field_id_t p3[] = {
        FIELD_STAT(STAT_SPEED, AGG_CUR), FIELD_STAT(STAT_SPEED, AGG_MAX),
        FIELD_STAT(STAT_SPEED, AGG_AVG), FIELD_STAT(STAT_HR, AGG_CUR),
        FIELD_STAT(STAT_HR, AGG_MAX), FIELD_STAT(STAT_HR, AGG_AVG),
        FIELD_STAT(STAT_CADENCE, AGG_CUR), FIELD_STAT(STAT_CADENCE, AGG_AVG),
        FIELD_STAT(STAT_POWER, AGG_CUR), FIELD_STAT(STAT_POWER, AGG_AVG),
        FIELD_STAT(STAT_ANT_SPEED, AGG_CUR), FIELD_SATS,
    };
    static const field_id_t p4[] = {
        FIELD_LAPS, FIELD_LAP_DIST, FIELD_LAP_TIME, FIELD_LAP_SPEED, FIELD_PRELAP_TIME, FIELD_DISTANCE,
    };
    static const field_id_t pm[] = { FIELD_MAP, FIELD_STAT(STAT_SPEED, AGG_CUR), FIELD_HEADING };
    big_and_pairs(&out[0], p1);
    big_and_pairs(&out[1], p2);
    from_model(&out[2], true, "Tutto piccolo", p3, 10, 0);   /* the first ten of the twelve of before */
    from_model(&out[3], false, "Righe larghe", p4, 5, 0);
    from_model(&out[4], true, "Mappa + 2", pm + 1, 2, FIELD_MAP);
}

int ov_actpages_repair(page_cfg_t io[CFG_PAGES])
{
    int lost = 0;
    for (int p = 0; p < CFG_PAGES; p++) {
        ov_pagefmt_convert(&io[p]);
        if (ov_pagefmt_valid(&io[p])) continue;
        page_cfg_t fac[CFG_PAGES];
        ov_actpages_factory(fac);
        io[p] = fac[p];
        lost++;
    }
    return lost;
}

static bool name_of(const char *id, char *name, size_t size)
{
    return id && id[0] && snprintf(name, size, "pages-%s", id) < (int)size;
}

bool ov_actpages_load(const char *id, page_cfg_t out[CFG_PAGES])
{
    char name[32];
    blob_t b;
    if (!name_of(id, name, sizeof name)) return false;
    if (ov_store_load(name, &b, sizeof b) != sizeof b || b.version != VERSION) return false;
    int lost = ov_actpages_repair(b.page);
    if (lost) ESP_LOGW(TAG, "%s: %d pages unusable, factory ones instead", name, lost);
    memcpy(out, b.page, sizeof b.page);
    return true;
}

bool ov_actpages_save(const char *id, const page_cfg_t in[CFG_PAGES])
{
    char name[32];
    blob_t b;
    if (!name_of(id, name, sizeof name)) return false;
    memset(&b, 0, sizeof b);
    b.version = VERSION;
    memcpy(b.page, in, sizeof b.page);
    return ov_store_save(name, &b, sizeof b);
}

void ov_actpages_remove(const char *id)
{
    char name[32];
    if (name_of(id, name, sizeof name)) ov_store_remove(name);
}

void ov_actpages_migrate(const page_cfg_t *pages, const char *const *ids, int n)
{
    char mark[4];
    if (!ov_store_ready() || ov_store_load("pages-mig", mark, sizeof mark)) return;
    for (int i = 0; pages && i < n; i++) {
        page_cfg_t have[CFG_PAGES];
        if (ov_actpages_load(ids[i], have)) continue;   /* made by an earlier, unfinished try */
        if (!ov_actpages_save(ids[i], pages)) return;   /* no marker: the next start tries again */
    }
    ov_store_save("pages-mig", "1", 1);
}
