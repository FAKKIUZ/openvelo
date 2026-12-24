/* Host test of app/main/ov_climbpage.c: every activity has its own climb page. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ov_climbpage.h"
#include "fields.h"
#include "ov_profile.h"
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

/* two activities; the one in use is chosen by the test */
static int s_cur;
static const ov_profile_t k_prof[2] = { { .id = "road" }, { .id = "mtb" } };
const ov_profile_t *ov_profile(int index) { return index >= 0 && index < 2 ? &k_prof[index] : NULL; }
int ov_profile_current(void) { return s_cur; }

int main(void)
{
    page_cfg_t fac, a, got;
    ov_climbpage_factory(&fac);
    assert(ov_climbpage_valid(&fac) && fac.enabled && fac.n == 5 && fac.w[4].field == FIELD_CLIMB_PROFILE && fac.w[4].fmt == GRID_2x3 && fac.w[0].field == FIELD_CLIMB_LEFT);

    /* nothing stored: not loaded, buffer untouched; the page in use is the factory one */
    memset(&got, 0x5A, sizeof got);
    assert(!ov_climbpage_load("mtb", &got) && ((unsigned char *)&got)[0] == 0x5A);
    assert(!memcmp(ov_climbpage_get(), &fac, sizeof fac));
    uint32_t g0 = ov_climbpage_generation();
    assert(ov_climbpage_generation() == g0);   /* asking again changes nothing */

    /* saving the page in use changes it at once and bumps the generation */
    a = fac;
    a.w[0].field = FIELD_CLIMB_NUM;
    a.w[4].field = FIELD_MAP;
    assert(ov_climbpage_save("road", &a) && ov_climbpage_load("road", &got) && !memcmp(&got, &a, sizeof got));
    assert(!memcmp(ov_climbpage_get(), &a, sizeof a) && ov_climbpage_generation() != g0);

    /* the other activity has its own: saving it leaves the page in use alone */
    uint32_t g1 = ov_climbpage_generation();
    page_cfg_t b = fac;
    b.w[1].field = FIELD_CLIMB_CAT;
    assert(ov_climbpage_save("mtb", &b));
    assert(!memcmp(ov_climbpage_get(), &a, sizeof a) && ov_climbpage_generation() == g1);

    /* switching activity brings the other page in */
    s_cur = 1;
    assert(!memcmp(ov_climbpage_get(), &b, sizeof b) && ov_climbpage_generation() != g1);
    s_cur = 0;
    assert(!memcmp(ov_climbpage_get(), &a, sizeof a));

    /* deleting one leaves the other; the one in use falls back to the factory page */
    ov_climbpage_remove("mtb");
    assert(!ov_climbpage_load("mtb", &got) && ov_climbpage_load("road", &got));
    ov_climbpage_remove("road");
    assert(!memcmp(ov_climbpage_get(), &fac, sizeof fac));

    /* a page that is not valid is refused */
    page_cfg_t bad = fac;
    bad.w[4].row = 3;                                  /* the profile leaves the grid */
    assert(!ov_climbpage_valid(&bad) && !ov_climbpage_save("road", &bad) && !ov_climbpage_load("road", &got));
    bad = fac;
    bad.w[3].field = FIELD_COUNT;
    assert(!ov_climbpage_valid(&bad));
    bad = fac;
    bad.w[4].fmt = GRID_2x5;                           /* the profile is not that big */
    assert(!ov_climbpage_valid(&bad));

    /* the map in 1x2 of older pages is widened, the page stays */
    {
        struct { uint8_t version; page_cfg_t page; } v2 = { 2, { .enabled = 1, .n = 2, .w = { { FIELD_MAP, 1, 0, GRID_1x2 }, { FIELD_CLIMB_UP, 0, 2, GRID_1x1 } } } };
        assert(ov_store_save("climb-road", &v2, sizeof v2) && ov_climbpage_load("road", &got));
        assert(got.w[0].field == FIELD_MAP && got.w[0].fmt == GRID_2x2 && got.w[0].col == 0 && got.w[1].field == FIELD_CLIMB_UP);
    }

    /* a page saved before version 2 is not read: the factory page stays */
    {
        unsigned char old[1 + 14] = { 1 };
        assert(ov_store_save("climb-road", old, sizeof old) && !ov_climbpage_load("road", &got));
    }

    /* no card: nothing is saved */
    s_ready = false;
    assert(!ov_climbpage_save("road", &a));
    puts("climbpage ok");
    return 0;
}
