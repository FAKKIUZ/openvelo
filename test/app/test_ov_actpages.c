/* Host test of app/main/ov_actpages.c: every activity has its own data pages. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ov_actpages.h"
#include "fields.h"
#include "ov_fieldfmt.h"
#include "ov_store.h"

/* a store in memory: a name to its bytes */
#define SLOTS 8
static struct { char name[32]; unsigned char data[512]; size_t len; } s_f[SLOTS];
static bool s_ready = true;

static int find(const char *name)
{
    for (int i = 0; i < SLOTS; i++) if (s_f[i].len && !strcmp(s_f[i].name, name)) return i;
    return -1;
}
bool ov_store_ready(void) { return s_ready; }
size_t ov_store_load(const char *name, void *data, size_t size)
{
    int i = s_ready ? find(name) : -1;
    if (i < 0 || s_f[i].len > size) return 0;
    memcpy(data, s_f[i].data, s_f[i].len);
    return s_f[i].len;
}
bool ov_store_save(const char *name, const void *data, size_t len)
{
    int i = find(name);
    for (int k = 0; i < 0 && k < SLOTS; k++) if (!s_f[k].len) i = k;
    if (!s_ready || i < 0 || len > sizeof s_f[i].data) return false;
    snprintf(s_f[i].name, sizeof s_f[i].name, "%s", name);
    memcpy(s_f[i].data, data, len);
    s_f[i].len = len;
    return true;
}
void ov_store_remove(const char *name) { int i = find(name); if (i >= 0) s_f[i].len = 0; }

static bool all_valid(const page_cfg_t in[CFG_PAGES])
{
    for (int p = 0; p < CFG_PAGES; p++) if (!ov_pagefmt_valid(&in[p])) return false;
    return true;
}

int main(void)
{
    page_cfg_t fac[CFG_PAGES], a[CFG_PAGES], b[CFG_PAGES], got[CFG_PAGES];
    ov_actpages_factory(fac);
    assert(all_valid(fac));
    assert(fac[0].enabled && !fac[3].enabled && fac[4].w[0].field == FIELD_MAP);   /* five pages, the map one last */
    assert(fac[0].n == 6 && fac[0].w[0].fmt == GRID_2x2 && fac[2].n == 10 && fac[3].n == 5 && fac[4].w[0].fmt == GRID_2x4);

    /* nothing stored: not loaded, buffer untouched */
    memset(got, 0x5A, sizeof got);
    assert(!ov_actpages_load("gravel", got) && ((unsigned char *)got)[0] == 0x5A);

    /* each activity keeps its own */
    memcpy(a, fac, sizeof a);
    memcpy(b, fac, sizeof b);
    a[1].enabled = 0;
    b[0].w[0].field = FIELD_DISTANCE;
    assert(ov_actpages_save("gravel", a) && ov_actpages_save("road", b));
    assert(ov_actpages_load("gravel", got) && !memcmp(got, a, sizeof got));
    assert(ov_actpages_load("road", got) && !memcmp(got, b, sizeof got));
    assert(memcmp(a, b, sizeof a));

    /* deleting one leaves the other */
    ov_actpages_remove("gravel");
    assert(!ov_actpages_load("gravel", got));
    assert(ov_actpages_load("road", got) && !memcmp(got, b, sizeof got));

    /* a page that is not valid comes back as the factory one, alone: the others stay as the rider made them */
    page_cfg_t bad[CFG_PAGES];
    memcpy(bad, fac, sizeof bad);
    bad[2].w[1].col = 1; bad[2].w[1].row = 1; bad[2].w[1].fmt = GRID_2x1;   /* leaves the grid */
    bad[0].w[0].field = FIELD_DISTANCE;
    assert(!all_valid(bad) && ov_actpages_save("bad", bad) && ov_actpages_load("bad", got) && all_valid(got));
    assert(!memcmp(&got[2], &fac[2], sizeof got[2]) && got[0].w[0].field == FIELD_DISTANCE && !memcmp(&got[4], &fac[4], sizeof got[4]));
    memcpy(bad, fac, sizeof bad);                                            /* the map in 1x2 of older pages */
    bad[4].n = 2;
    bad[4].w[0] = (grid_widget_t){ FIELD_MAP, 0, 0, GRID_1x2 };
    bad[4].w[1] = (grid_widget_t){ FIELD_DISTANCE, 0, 2, GRID_2x1 };
    assert(ov_actpages_save("bad", bad) && ov_actpages_load("bad", got));
    assert(got[4].n == 2 && got[4].w[0].field == FIELD_MAP && got[4].w[0].fmt == GRID_2x2 && got[4].w[1].field == FIELD_DISTANCE);
    ov_actpages_remove("bad");
    memcpy(bad, fac, sizeof bad);
    bad[0].w[3].field = FIELD_COUNT;
    assert(!all_valid(bad));
    memcpy(bad, fac, sizeof bad);
    bad[1].w[1].fmt = GRID_2x4;                                              /* a plain value is not that big */
    assert(!all_valid(bad));
    memcpy(bad, fac, sizeof bad);
    bad[4].w[1].field = FIELD_MAP;                                           /* two maps */
    assert(!all_valid(bad));

    /* pages saved before version 2 (a layout of layouts.c) are not read: the factory ones are used */
    {
        unsigned char old[1 + 5 * 14];
        memset(old, 0, sizeof old);
        old[0] = 1;
        assert(ov_store_save("pages-gravel", old, sizeof old));
        assert(!ov_actpages_load("gravel", got));
    }

    /* migration: every activity without pages gets the old ones, the ones with pages keep theirs, once */
    memset(s_f, 0, sizeof s_f);
    static const char *const ids[] = { "a", "b", "c" };
    page_cfg_t old_pages[CFG_PAGES], own[CFG_PAGES];
    memcpy(old_pages, fac, sizeof old_pages);
    old_pages[0].w[0].field = FIELD_HEADING;
    memcpy(own, fac, sizeof own);
    own[1].enabled = 0;
    assert(ov_actpages_save("b", own));
    ov_actpages_migrate(old_pages, ids, 3);
    assert(ov_actpages_load("a", got) && !memcmp(got, old_pages, sizeof got));
    assert(ov_actpages_load("b", got) && !memcmp(got, own, sizeof got));
    assert(ov_actpages_load("c", got) && !memcmp(got, old_pages, sizeof got));
    char mark[4];
    assert(ov_store_load("pages-mig", mark, sizeof mark) == 1);
    ov_actpages_remove("a");                 /* a second run changes nothing */
    ov_actpages_migrate(old_pages, ids, 3);
    assert(!ov_actpages_load("a", got));

    /* a failed save: no marker, the next start finishes the job without touching what exists */
    memset(s_f, 0, sizeof s_f);
    for (int i = 0; i < SLOTS - 1; i++) { char n[16]; snprintf(n, sizeof n, "x%d", i); ov_store_save(n, "1", 1); }
    ov_actpages_migrate(old_pages, ids, 3);          /* room for one file only */
    assert(ov_store_load("pages-mig", mark, sizeof mark) == 0);
    for (int i = 0; i < SLOTS - 1; i++) { char n[16]; snprintf(n, sizeof n, "x%d", i); ov_store_remove(n); }
    ov_actpages_migrate(old_pages, ids, 3);
    assert(ov_actpages_load("c", got) && ov_store_load("pages-mig", mark, sizeof mark) == 1);

    /* no card */
    memset(s_f, 0, sizeof s_f);
    s_ready = false;
    ov_actpages_migrate(old_pages, ids, 3);
    s_ready = true;
    assert(ov_store_load("pages-mig", mark, sizeof mark) == 0);

    /* no id, no card */
    assert(!ov_actpages_save("", fac) && !ov_actpages_load(NULL, got));
    s_ready = false;
    assert(!ov_actpages_save("x", fac) && !ov_actpages_load("road", got));
    puts("actpages ok");
    return 0;
}
