/* openvelo: the climb page, see ov_climbpage.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "ov_climbpage.h"
#include "fields.h"
#include "ov_fieldfmt.h"
#include "ov_profile.h"
#include "ov_store.h"

static const char *TAG = "climbpage";

#define VERSION 2   /* 1 = a layout of layouts.c: not read any more */

typedef struct {
    uint8_t version;
    page_cfg_t page;
} blob_t;

_Static_assert(sizeof(blob_t) <= 512, "one slot holds at most OV_SLOT_MAX bytes");

void ov_climbpage_factory(page_cfg_t *out)
{
    static const uint8_t vals[4] = { FIELD_CLIMB_LEFT, FIELD_CLIMB_UP, FIELD_CLIMB_GRADE, FIELD_CLIMB_AVG };
    memset(out, 0, sizeof *out);
    out->enabled = 1;
    grid_model_apply(grid_model_index("Salita"), out, vals, 4, 0, FIELD_CLIMB_PROFILE);
}

bool ov_climbpage_valid(const page_cfg_t *in)
{
    return ov_pagefmt_valid(in);
}

static bool name_of(const char *id, char *name, size_t size)
{
    return id && id[0] && snprintf(name, size, "climb-%s", id) < (int)size;
}

bool ov_climbpage_load(const char *id, page_cfg_t *out)
{
    char name[32];
    blob_t b;
    if (!name_of(id, name, sizeof name)) return false;
    if (ov_store_load(name, &b, sizeof b) != sizeof b || b.version != VERSION) return false;
    ov_pagefmt_convert(&b.page);   /* before the check: an older format would cost the page */
    if (!ov_climbpage_valid(&b.page)) {
        ESP_LOGW(TAG, "%s unusable, the factory page instead", name);
        return false;
    }
    *out = b.page;
    return true;
}

/* the page in use, kept here so that the screen can ask for it every half second */
static page_cfg_t s_page;
static char s_of[12];
static bool s_have;
static uint32_t s_gen;

static void sync(void)
{
    const ov_profile_t *p = ov_profile(ov_profile_current());
    if (!p || (s_have && !strcmp(p->id, s_of))) return;
    if (!ov_climbpage_load(p->id, &s_page)) ov_climbpage_factory(&s_page);
    snprintf(s_of, sizeof s_of, "%s", p->id);
    s_have = true;
    s_gen++;
}

bool ov_climbpage_save(const char *id, const page_cfg_t *in)
{
    char name[32];
    blob_t b;
    if (!name_of(id, name, sizeof name) || !ov_climbpage_valid(in)) return false;
    memset(&b, 0, sizeof b);
    b.version = VERSION;
    b.page = *in;
    if (!ov_store_save(name, &b, sizeof b)) return false;
    if (s_have && !strcmp(id, s_of)) {
        s_page = *in;
        s_gen++;
    }
    return true;
}

void ov_climbpage_remove(const char *id)
{
    char name[32];
    if (!name_of(id, name, sizeof name)) return;
    ov_store_remove(name);
    if (s_have && !strcmp(id, s_of)) s_have = false;   /* the next call takes the factory page */
}

const page_cfg_t *ov_climbpage_get(void)
{
    sync();
    return &s_page;
}

uint32_t ov_climbpage_generation(void)
{
    sync();
    return s_gen;
}
