/* Host test of config_load() in app/main/config.c: settings saved by an older version keep their values and get the
 * defaults of the newer fields. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "ant.h"
#include "config.h"
#include "ov_keys.h"
#include "fields.h"
#include "l10n.h"
#include "ov_bikes.h"
#include "ov_profile.h"
#include "ov_remind.h"
#include "ov_store.h"

/* the stored settings and the pages of the activity; nothing else is ever found */
static unsigned char s_blob[1024], s_pages[512];
static size_t s_len, s_pages_len;

bool ov_store_ready(void) { return true; }
bool ov_store_can_create(void) { return false; }
size_t ov_store_load(const char *name, void *data, size_t size)
{
    if (!strcmp(name, "pages-road") && s_pages_len && s_pages_len <= size) {
        memcpy(data, s_pages, s_pages_len);
        return s_pages_len;
    }
    if (strcmp(name, "settings") || !s_len || s_len > size) return 0;
    memcpy(data, s_blob, s_len);
    return s_len;
}
bool ov_store_save(const char *name, const void *data, size_t len)
{
    if (!strcmp(name, "pages-road")) {
        assert(len <= sizeof s_pages);
        memcpy(s_pages, data, len);
        s_pages_len = len;
    }
    if (strcmp(name, "settings")) return true;
    assert(len <= sizeof s_blob);
    memcpy(s_blob, data, len);
    s_len = len;
    return true;
}
void ov_store_remove(const char *name) { (void)name; }

static const ov_profile_t k_profile = { .id = "road", .pause_on = 1, .pause10 = 30, .lap_m = 1000 };
int ov_profile_count(void) { return 1; }
const ov_profile_t *ov_profile(int i) { return i ? NULL : &k_profile; }
int ov_profile_current(void) { return 0; }
void ov_profile_reload(void) {}
void ov_profile_keep(void) {}
void ov_profile_set_values(int i, bool on, uint8_t pause10, uint16_t lap_m) { (void)i; (void)on; (void)pause10; (void)lap_m; }
const ov_bike_t *ov_bike(int i) { (void)i; return NULL; }
int ov_bikes_find(int id) { (void)id; return 0; }
void ov_bikes_keep(void) {}
void ant_set_wheel_mm(uint16_t mm) { (void)mm; }

/* what a rider changed, as version `version` stored it in `len` bytes: the bytes of the newer fields are 0 */
static void stored(unsigned version, size_t len, size_t fields_end)
{
    app_cfg_t c;
    config_defaults(&c);
    strcpy(c.name, "Test");
    c.language = LANG_DE;
    c.weight_kg = 61;
    c.sound_muted = 1;
    c.notif_mute = 1;
    c.bt_on = 1;
    c.wifi_on = 0;
    c.auto_update = 0;
    c.remind_min[OV_REMIND_DRINK] = 15;
    c.remind_min[OV_REMIND_EAT] = 45;
    c.version = version;
    memset(s_blob, 0, sizeof s_blob);
    memcpy(s_blob, &c, fields_end);
    s_len = len;
    s_pages_len = 0;   /* the activity has no pages of its own yet: it takes those of the settings */
}

static void kept(void)
{
    const app_cfg_t *c = config_get();
    assert(!strcmp(c->name, "Test") && c->language == LANG_DE && c->weight_kg == 61);
    assert(c->sound_muted == 1 && c->notif_mute == 1 && c->bt_on == 1);
}

int main(void)
{
    app_cfg_t *c = config_get();

    config_load();   /* nothing stored */
    assert(c->wifi_on == 1 && c->auto_update == 1 && c->name[0] == 0);
    assert(!c->remind_min[OV_REMIND_DRINK] && !c->remind_min[OV_REMIND_EAT]);
    unsigned now = c->version;

    stored(42, 480, offsetof(app_cfg_t, wifi_on));   /* no Wi-Fi switch yet */
    config_load();
    kept();
    assert(c->version == now && c->wifi_on == 1 && c->auto_update == 1);

    stored(43, 484, offsetof(app_cfg_t, auto_update));   /* as on the device: Wi-Fi switch, no automatic updates */
    config_load();
    kept();
    assert(c->version == now && c->wifi_on == 0 && c->auto_update == 1);

    stored(44, 484, offsetof(app_cfg_t, key_home));   /* one action for each key: Home and the other pages as they worked */
    config_load();
    kept();
    assert(c->version == now && c->key_home[OV_KEY_RIGHT] == KEYHOME_START && c->key_home[OV_KEY_POWER] == KEYHOME_SCREEN_OFF);
    assert(c->key_menu[OV_KEY_LEFT] == KEYMENU_BACK && c->key_menu[OV_KEY_RIGHT] == KEYMENU_START && c->key_menu[OV_KEY_POWER] == KEYMENU_SCREEN_OFF);

    stored(45, 488, offsetof(app_cfg_t, remind_min));   /* no reminders yet: off, also with rubbish after the last field */
    s_blob[offsetof(app_cfg_t, remind_min)] = 200;
    config_load();
    kept();
    assert(c->version == now && c->wifi_on == 0 && !c->remind_min[OV_REMIND_DRINK] && !c->remind_min[OV_REMIND_EAT]);

    stored(now, sizeof(app_cfg_t), sizeof(app_cfg_t));   /* the two reminders as they were set */
    config_load();
    kept();
    assert(c->remind_min[OV_REMIND_DRINK] == 15 && c->remind_min[OV_REMIND_EAT] == 45);

    c->auto_update = 0;   /* switched off: still off at the next start */
    assert(config_save() == ESP_OK);
    config_defaults(c);
    config_load();
    kept();
    assert(c->wifi_on == 0 && c->auto_update == 0);

    /* a page this firmware cannot show costs that page only, not the settings */
    for (int k = 0; k < 2; k++) {
        stored(43, 484, offsetof(app_cfg_t, auto_update));
        page_cfg_t pg[CFG_PAGES];
        memcpy(pg, s_blob + offsetof(app_cfg_t, page), sizeof pg);
        pg[0].w[0].field = FIELD_HEADING;   /* the rider's own */
        pg[1].w[0].field = k ? FIELD_COUNT : FIELD_MAP;   /* a field of a newer firmware; the map in 1x2, once allowed */
        pg[1].w[0].fmt = GRID_1x2;
        memcpy(s_blob + offsetof(app_cfg_t, page), pg, sizeof pg);
        config_load();
        kept();
        assert(c->version == now && c->wifi_on == 0);
        assert(!memcmp(&c->page[0], &pg[0], sizeof pg[0]) && !memcmp(&c->page[2], &pg[2], 3 * sizeof pg[0]));
        if (k) assert(c->page[1].w[0].field == FIELD_TIME_OF_DAY);   /* the factory page */
        else assert(c->page[1].w[0].field == FIELD_MAP && c->page[1].w[0].fmt == GRID_2x2);
    }

    stored(43, 480, offsetof(app_cfg_t, auto_update));   /* not the size of its version: defaults, never half of it */
    config_load();
    assert(c->name[0] == 0 && c->wifi_on == 1 && c->auto_update == 1);

    puts("test_config_load: ok");
    return 0;
}
