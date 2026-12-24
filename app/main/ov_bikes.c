/* openvelo: the rider's bikes. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include "ov_bikes.h"
#include "config.h"
#include "ov_store.h"
#include "ov_tr.h"

typedef struct {
    uint8_t version, count, pad[2];
    ov_bike_t bike[OV_BIKES_MAX];
} blob_t;

#define VERSION 2
#define WHEEL_DEFAULT 2105
#define KG10_DEFAULT  100

static blob_t s_b;
static bool s_loaded, s_seeded;
static bool s_draft;   /* the last bike is new and not saved yet: kept in RAM only */

static uint8_t free_id(void)
{
    for (int id = 1;; id++) {
        bool taken = false;
        for (int i = 0; i < s_b.count; i++) taken |= s_b.bike[i].id == id;
        if (!taken) return (uint8_t)id;
    }
}

static void defaults(void)
{
    memset(&s_b, 0, sizeof s_b);
    s_draft = false;
    s_b.version = VERSION;
    s_b.count = 1;
    s_b.bike[0].id = 1;
    s_b.bike[0].wheel_mm = WHEEL_DEFAULT;
    s_b.bike[0].kg10 = KG10_DEFAULT;
    snprintf(s_b.bike[0].name, OV_BIKE_NAME, "La mia bici");
}

static void load(void)
{
    if (s_loaded) return;
    if (!ov_store_ready()) {   /* card not there yet: ask again later, keep what is in memory */
        if (!s_seeded) defaults();
        s_seeded = true;
        return;
    }
    s_loaded = true;
    blob_t t;
    size_t n = ov_store_load("bikes", &t, sizeof t);
    if (!n && s_seeded) return;   /* the store was made after the start: whoever asks first, what is in memory stays */
    if (n == sizeof t && t.version == VERSION && t.count >= 1 && t.count <= OV_BIKES_MAX) {
        s_b = t;
        for (int i = 0; i < s_b.count; i++) {
            s_b.bike[i].name[OV_BIKE_NAME - 1] = 0;
        }
        for (int i = 0; i < s_b.count; i++) {   /* a list saved before bikes had an id: make them differ */
            bool bad = !s_b.bike[i].id;
            for (int k = 0; k < i; k++) bad |= s_b.bike[k].id == s_b.bike[i].id;
            if (bad) { s_b.bike[i].id = 0; s_b.bike[i].id = free_id(); }
        }
    } else {
        defaults();
    }
}

static bool save(void)
{
    if (!s_draft) return ov_store_save("bikes", &s_b, sizeof s_b);
    blob_t t = s_b;   /* a draft never reaches the card */
    memset(&t.bike[--t.count], 0, sizeof t.bike[0]);
    return ov_store_save("bikes", &t, sizeof t);
}

void ov_bikes_keep(void) { load(); save(); }

int ov_bikes_count(void) { load(); return s_b.count; }
const ov_bike_t *ov_bike(int i) { load(); return i >= 0 && i < s_b.count ? &s_b.bike[i] : NULL; }
int ov_bikes_find(int id)
{
    load();
    for (int i = 0; i < s_b.count; i++) if (s_b.bike[i].id == id) return i;
    return 0;
}

int ov_bikes_add(void)
{
    load();
    ov_bikes_discard();   /* one draft at a time */
    if (!ov_store_ready()) return -1;   /* without the card a new bike would be gone at the next start */
    if (s_b.count >= OV_BIKES_MAX) return -1;
    ov_bike_t b = { .id = free_id(), .wheel_mm = WHEEL_DEFAULT, .kg10 = KG10_DEFAULT };
    for (int k = s_b.count + 1; ; k++) {
        snprintf(b.name, sizeof b.name, ov_tr("Bici %d"), k);
        bool taken = false;
        for (int i = 0; i < s_b.count; i++) taken |= !strcmp(s_b.bike[i].name, b.name);
        if (!taken) break;
    }
    s_b.bike[s_b.count++] = b;
    s_draft = true;   /* saved by ov_bikes_commit() only */
    return s_b.count - 1;
}

bool ov_bikes_is_draft(int i) { load(); return s_draft && i == s_b.count - 1; }

bool ov_bikes_commit(void)
{
    if (!s_draft) return true;
    s_draft = false;
    if (save()) return true;
    s_draft = true;   /* not saved: still a draft, the caller may try again */
    return false;
}

void ov_bikes_discard(void)
{
    if (!s_draft) return;
    s_draft = false;
    memset(&s_b.bike[--s_b.count], 0, sizeof s_b.bike[0]);
}

void ov_bikes_set_size(int i, int wheel_mm, int kg10)
{
    load();
    if (i < 0 || i >= s_b.count) return;
    s_b.bike[i].wheel_mm = wheel_mm < CFG_WHEEL_MIN_MM ? CFG_WHEEL_MIN_MM : wheel_mm > CFG_WHEEL_MAX_MM ? CFG_WHEEL_MAX_MM : wheel_mm;
    s_b.bike[i].kg10 = kg10 < 10 ? 10 : kg10 > CFG_BIKE_MAX_KG10 ? CFG_BIKE_MAX_KG10 : kg10;
    if (!ov_bikes_is_draft(i)) save();   /* a draft is saved by ov_bikes_commit() */
}

void ov_bikes_set_name(int i, const char *name)
{
    load();
    if (i < 0 || i >= s_b.count || !name || !name[0]) return;
    snprintf(s_b.bike[i].name, OV_BIKE_NAME, "%s", name);
    if (!ov_bikes_is_draft(i)) save();
}

bool ov_bikes_remove(int i)
{
    load();
    if (s_b.count <= 1 || i < 0 || i >= s_b.count) return false;
    if (ov_bikes_is_draft(i)) { ov_bikes_discard(); return true; }
    for (int k = i; k < s_b.count - 1; k++) s_b.bike[k] = s_b.bike[k + 1];
    memset(&s_b.bike[--s_b.count], 0, sizeof s_b.bike[0]);
    save();
    return true;
}
