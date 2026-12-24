/* openvelo: the rider's activities, see ov_profile.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include "ov_profile.h"
#include "config.h"
#include "ov_store.h"
#include "ov_actpages.h"
#include "ov_climbpage.h"
#include "ov_tr.h"

typedef struct {
    uint8_t version, count;
    uint16_t next;                /* number of the next id */
    ov_profile_t p[OV_PROFILES_MAX];
} blob_t;

#define VERSION 2
_Static_assert(OV_TYPES == CFG_ACTIVITIES, "app_cfg_t seeds one activity per type");

static const char *const k_type_id[OV_TYPES] = { "road", "gravel", "mtb", "trekking" };
static const char *const k_type_name[OV_TYPES] = { "Strada", "Gravel", "MTB", "Trekking" };
static blob_t s_b;
static bool s_loaded, s_seeded;
static int s_current = -1;

const char *ov_type_name(int type) { return k_type_name[type >= 0 && type < OV_TYPES ? type : 0]; }

static void defaults(void)
{
    const app_cfg_t *c = config_get();
    memset(&s_b, 0, sizeof s_b);
    s_b.version = VERSION;
    s_b.count = OV_TYPES;
    s_b.next = 1;
    for (int i = 0; i < OV_TYPES; i++) {
        ov_profile_t *p = &s_b.p[i];
        snprintf(p->id, sizeof p->id, "%s", k_type_id[i]);
        snprintf(p->name, sizeof p->name, "%s", k_type_name[i]);
        p->type = p->icon = p->color = (uint8_t)i;
        p->pause_on = (c->act_pause_on >> i) & 1;
        p->pause10 = c->act_pause10[i];
        p->lap_m = c->act_lap_m[i];
    }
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
    size_t n = ov_store_load("activities", &t, sizeof t);
    if (!n && s_seeded) return;   /* the store was made after the start: whoever asks first, what is in memory stays */
    if (n != sizeof t || t.version != VERSION || t.count < 1 || t.count > OV_PROFILES_MAX) { defaults(); return; }
    s_b = t;
    for (int i = 0; i < s_b.count; i++) {
        ov_profile_t *p = &s_b.p[i];
        p->id[sizeof p->id - 1] = 0;
        p->name[sizeof p->name - 1] = 0;
        if (p->type >= OV_TYPES) p->type = 0;
        if (p->icon >= OV_TYPES) p->icon = p->type;
        if (p->color >= OV_COLORS) p->color = p->type;
        if (p->pause10 < CFG_AUTO_PAUSE_MIN || p->pause10 > CFG_AUTO_PAUSE_MAX) p->pause10 = config_get()->auto_pause_kmh10;
        if (p->lap_m > CFG_LAP_MAX_M) p->lap_m = 0;
    }
}

static void save(void) { ov_store_save("activities", &s_b, sizeof s_b); }

static void store_current(void)
{
    ov_store_save("activity", s_b.p[s_current].id, strlen(s_b.p[s_current].id));
}

void ov_profile_keep(void)
{
    load();
    if (s_current < 0 || s_current >= s_b.count) s_current = 0;
    save();
    store_current();
}

void ov_profile_reload(void)
{
    s_loaded = s_seeded = false;
    s_current = -1;
}

int ov_profile_count(void) { load(); return s_b.count; }
const ov_profile_t *ov_profile(int i) { load(); return i >= 0 && i < s_b.count ? &s_b.p[i] : NULL; }

int ov_profile_shown_count(void)
{
    load();
    int n = 0;
    for (int i = 0; i < s_b.count; i++) n += !s_b.p[i].hidden;
    return n;
}

int ov_profile_current(void)
{
    load();
    if (s_current >= 0 && s_current < s_b.count) return s_current;
    if (!ov_store_ready()) return 0;          /* card not there yet: ask again later */
    char id[16] = "";
    size_t n = ov_store_load("activity", id, sizeof id - 1);
    s_current = 0;
    for (int i = 0; n && i < s_b.count; i++) {
        if (strcmp(id, s_b.p[i].id) == 0) s_current = i;
    }
    return s_current;
}

void ov_profile_select(int index)
{
    if (!ov_profile(index)) return;
    config_activity_store(ov_profile_current());   /* leaving: keep its values */
    s_current = index;
    config_activity_apply(index);
    store_current();
}

int ov_profile_add(int type)
{
    load();
    if (s_b.count >= OV_PROFILES_MAX || type < 0 || type >= OV_TYPES) return -1;
    ov_profile_t *p = &s_b.p[s_b.count];
    memset(p, 0, sizeof *p);
    snprintf(p->id, sizeof p->id, "a%u", (unsigned)s_b.next++);
    snprintf(p->name, sizeof p->name, "%s", k_type_name[type]);
    for (int k = 2, i = 0; i < s_b.count; i++) {   /* "Strada 2" when "Strada" is taken */
        if (strcmp(s_b.p[i].name, p->name)) continue;
        snprintf(p->name, sizeof p->name, "%s %d", k_type_name[type], k++);
        i = -1;
    }
    p->type = p->icon = p->color = (uint8_t)type;
    p->pause_on = config_get()->auto_pause;
    p->pause10 = config_get()->auto_pause_kmh10;
    p->lap_m = config_get()->lap_len_m;
    s_b.count++;
    save();
    page_cfg_t pages[CFG_PAGES];
    ov_actpages_factory(pages);   /* a new activity starts with the factory pages */
    ov_actpages_save(p->id, pages);
    return s_b.count - 1;
}

bool ov_profile_remove(int index)
{
    if (!ov_profile(index) || s_b.count < 2) return false;
    int cur = ov_profile_current();
    ov_actpages_remove(s_b.p[index].id);
    ov_climbpage_remove(s_b.p[index].id);
    memmove(&s_b.p[index], &s_b.p[index + 1], (size_t)(s_b.count - index - 1) * sizeof s_b.p[0]);
    s_b.count--;
    if (!ov_profile_shown_count()) s_b.p[0].hidden = 0;
    s_current = cur > index || cur >= s_b.count ? cur - 1 : cur;
    if (cur == index) {   /* the one in use is gone: the first one on Home takes over */
        s_current = 0;
        while (s_b.p[s_current].hidden) s_current++;
        config_activity_apply(s_current);
    }
    store_current();
    save();
    return true;
}

void ov_profile_set_name(int index, const char *name)
{
    if (!ov_profile(index)) return;
    ov_profile_t *p = &s_b.p[index];
    snprintf(p->name, sizeof p->name, "%s", name && name[0] ? name : k_type_name[p->type]);
    save();
}

bool ov_profile_set_shown(int index, bool shown)
{
    if (!ov_profile(index)) return false;
    if (!shown && !s_b.p[index].hidden && ov_profile_shown_count() < 2) return false;
    s_b.p[index].hidden = !shown;
    save();
    if (!shown && ov_profile_current() == index) {
        int i = 0;
        while (s_b.p[i].hidden) i++;
        ov_profile_select(i);
    }
    return true;
}

void ov_profile_set_type(int index, int type)
{
    if (!ov_profile(index) || type < 0 || type >= OV_TYPES) return;
    s_b.p[index].type = (uint8_t)type;
    save();
}

void ov_profile_set_bike(int index, int bike_id)
{
    if (!ov_profile(index) || bike_id < 0 || bike_id > 255) return;
    s_b.p[index].bike = (uint8_t)bike_id;
    save();
}

void ov_profile_set_icon(int index, int icon)
{
    if (!ov_profile(index) || icon < 0 || icon >= OV_TYPES) return;
    s_b.p[index].icon = (uint8_t)icon;
    save();
}

void ov_profile_set_color(int index, int color)
{
    if (!ov_profile(index) || color < 0 || color >= OV_COLORS) return;
    s_b.p[index].color = (uint8_t)color;
    save();
}

void ov_profile_set_values(int index, bool pause_on, uint8_t pause10, uint16_t lap_m)
{
    if (!ov_profile(index)) return;
    ov_profile_t *p = &s_b.p[index];
    if (p->pause_on == pause_on && p->pause10 == pause10 && p->lap_m == lap_m) return;
    p->pause_on = pause_on;
    p->pause10 = pause10;
    p->lap_m = lap_m;
    save();
}
