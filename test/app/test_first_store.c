/* Host test of the first start on a card not prepared yet (config.c, ov_profile.c, ov_bikes.c, ov_actpages.c): what the rider sets
 * before openvelo/ is made is kept when it is made, and is there at the next start.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ant.h"
#include "config.h"
#include "l10n.h"
#include "ov_actpages.h"
#include "ov_bikes.h"
#include "ov_climbpage.h"
#include "ov_profile.h"
#include "ov_store.h"
#include "ov_tr.h"

/* a store in memory */
static bool s_ready, s_can;
static struct { char name[32]; unsigned char data[2048]; size_t len; } s_f[24];

bool ov_store_ready(void) { return s_ready; }
bool ov_store_can_create(void) { return !s_ready && s_can; }
size_t ov_store_load(const char *name, void *data, size_t size)
{
    for (int i = 0; s_ready && i < 24; i++) {
        if (!s_f[i].len || strcmp(s_f[i].name, name) || s_f[i].len > size) continue;
        memcpy(data, s_f[i].data, s_f[i].len);
        return s_f[i].len;
    }
    return 0;
}
bool ov_store_save(const char *name, const void *data, size_t len)
{
    if (!s_ready) return false;
    int i = 0;
    while (s_f[i].len && strcmp(s_f[i].name, name)) assert(++i < 24);
    assert(len <= sizeof s_f[i].data);
    snprintf(s_f[i].name, sizeof s_f[i].name, "%s", name);
    memcpy(s_f[i].data, data, len);
    s_f[i].len = len;
    return true;
}
void ov_store_remove(const char *name) { (void)name; }
const char *ov_tr(const char *italian) { return italian; }
void ov_climbpage_remove(const char *id) { (void)id; }
void ant_set_wheel_mm(uint16_t mm) { (void)mm; }

static void blob_kept(const char *name, const char *text)   /* stored, not only in memory */
{
    unsigned char b[2048];
    size_t n = ov_store_load(name, b, sizeof b);
    assert(n && memmem(b, n, text, strlen(text)));
}

static void restart(void)
{
    ov_profile_reload();
    config_load();
}

int main(void)
{
    app_cfg_t *c = config_get();

    restart();                                  /* a card that cannot be prepared: no first pages */
    assert(!config_first_boot());

    s_can = true;                               /* not prepared yet: the first pages come */
    restart();
    assert(config_first_boot());

    c->language = LANG_DE;                      /* set before the store is there */
    ov_profile_set_name(2, "Bosco");
    ov_profile_select(1);
    ov_bikes_set_name(0, "Rossa");
    ov_bikes_set_size(0, 2200, 85);
    assert(!strcmp(ov_bike(0)->name, "Rossa"));
    c->lap_len_m = 3000;
    page_cfg_t factory[CFG_PAGES], mine[CFG_PAGES], got[CFG_PAGES];
    ov_actpages_factory(factory);
    memcpy(mine, factory, sizeof mine);
    mine[0] = factory[1];
    assert(memcmp(mine, factory, sizeof mine));
    memcpy(c->page, mine, sizeof mine);
    assert(config_save() != ESP_OK);

    s_ready = true;                             /* prepared; another task may ask before the settings are stored */
    assert(ov_profile_count() == OV_TYPES && !strcmp(ov_profile(2)->name, "Bosco"));
    assert(ov_bikes_count() == 1 && !strcmp(ov_bike(0)->name, "Rossa"));
    assert(config_store_created() == ESP_OK);

    mine[2] = factory[0];                       /* a page changed later, before any restart */
    memcpy(c->page, mine, sizeof mine);
    assert(config_save() == ESP_OK);

    blob_kept("activities", "Bosco");
    blob_kept("bikes", "Rossa");
    restart();
    assert(!config_first_boot());
    assert(c->language == LANG_DE && c->lap_len_m == 3000);
    assert(ov_profile_current() == 1 && !strcmp(ov_profile(2)->name, "Bosco"));
    assert(!memcmp(c->page, mine, sizeof mine));
    assert(!ov_actpages_load(ov_profile(0)->id, got));   /* the others keep the factory pages */
    ov_profile_select(0);
    assert(!memcmp(c->page, factory, sizeof factory));

    memset(s_f, 0, sizeof s_f);                 /* prepared from a computer, no settings yet: as before */
    restart();
    assert(config_first_boot());

    puts("test_first_store: ok");
    return 0;
}
