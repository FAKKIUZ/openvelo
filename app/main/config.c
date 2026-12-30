/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/config.c
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (settings in openvelo/, no NVS); see UPSTREAM.md. */
/*
 * Page / settings persistence in openvelo/config/ on the eMMC (two slots, ov_store.h).
 * The internal flash is never read or written for settings.
 */
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include "esp_log.h"
#include "ov_store.h"
#include "ov_profile.h"
#include "ov_bikes.h"
#include "ov_actpages.h"
#include "ov_fieldfmt.h"
#include "ov_autobl.h"
#include "ant.h"

#include "config.h"
#include "fields.h"
#include "l10n.h"
#include "ov_keys.h"
#include "ov_remind.h"

static const char *TAG = "config";
#define CFG_MAGIC   0xC606
#define CFG_VERSION 46
/* keep k_len_by_version in config_load() in sync when appending fields */
_Static_assert(sizeof(app_cfg_t) == 492, "app_cfg_t layout changed: add its size to k_len_by_version");
_Static_assert(sizeof(((app_cfg_t *)0)->remind_min) == OV_REMIND_COUNT, "a setting for every reminder");
#define STORE_NAME  "settings"

static app_cfg_t s_cfg;

app_cfg_t *config_get(void) { return &s_cfg; }

static void profile_defaults(app_cfg_t *c);

void config_defaults(app_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->magic = CFG_MAGIC;
    c->version = CFG_VERSION;
    c->tz_min = 60;   /* Italy; summer time on top */
    c->dst_eu = 1;
    c->lap_len_m = 1000;
    c->backlight = 70;
    c->auto_pause = 1;
    c->language = LANG_IT;
    c->auto_pause_kmh10 = CFG_AUTO_PAUSE_DEF;
    c->climb_len_100m = CFG_CLIMB_LEN_DEF;
    c->climb_grad10 = CFG_CLIMB_GRAD_DEF;
    c->climb_page = 1;
    c->wifi_on = 1;
    c->auto_update = 1;
    c->goal_zone = 2;
    c->goal_km = 40;
    c->goal_min = 60;
    c->climb_warn_100m = CFG_CLIMB_WARN_DEF;
    for (int i = 0; i < CFG_ACTIVITIES; i++) {
        c->act_lap_m[i] = c->lap_len_m;
        c->act_pause10[i] = c->auto_pause_kmh10;
    }
    c->act_pause_on = (1u << CFG_ACTIVITIES) - 1;
    c->screen_off_5s = 12;   /* 60 s */
    c->autooff_min = 30;
    c->sound_keys = 1;
    c->sound_system = 1;
    c->sound_touch = 0;
    c->wheel_mm = 2105;
    c->key_act[0] = KEYACT_PAGE;
    c->key_act[1] = KEYACT_PAUSE;
    c->key_act[2] = KEYACT_LAP;
    ov_keys_from_ride(c->key_act, c->key_home, c->key_menu);
    c->map_auto_zoom = 1;
    profile_defaults(c);

    ov_actpages_factory(c->page);
    c->map_layers = 0xFFFFFFFF;
}

/* a plausible rider until the profile is filled in (as the vendor's app does) */
static void profile_defaults(app_cfg_t *c)
{
    c->weight_kg = 75;
    c->height_cm = 175;
    c->birth_year = 1990;
    c->sex = 0;
    c->max_hr = 0;
    c->lthr = 0;
    c->hr_zone_mode = 0;
    c->ftp_w = 0;
    c->bike_kg10 = 100;
}

static bool valid(const app_cfg_t *c)
{
    if (c->magic != CFG_MAGIC || c->version != CFG_VERSION) return false;
    if (c->theme > 1) return false;
    if (c->language >= LANG_COUNT) return false;
    if (c->map_auto_zoom > 1) return false;
    if (c->climb_page > 1 || c->climb_warn_100m < CFG_CLIMB_WARN_MIN || c->climb_warn_100m > CFG_CLIMB_WARN_MAX) return false;
    if (c->lap_len_m > CFG_LAP_MAX_M) return false;
    if (c->backlight < OV_AUTOBL_MIN || c->backlight > 100) return false;
    if (c->backlight_auto > 1 || c->backlight_bias < -CFG_BL_BIAS_MAX || c->backlight_bias > CFG_BL_BIAS_MAX) return false;
    if (c->auto_pause > 1) return false;
    for (int i = 0; i < 3; i++) if (c->key_act[i] >= KEYACT_COUNT || c->key_home[i] >= KEYHOME_COUNT || c->key_menu[i] >= KEYMENU_COUNT) return false;
    if (memchr(c->name, 0, sizeof c->name) == NULL) return false;
    if (c->auto_pause_kmh10 < CFG_AUTO_PAUSE_MIN || c->auto_pause_kmh10 > CFG_AUTO_PAUSE_MAX) return false;
    if (c->climb_len_100m < CFG_CLIMB_LEN_MIN || c->climb_len_100m > CFG_CLIMB_LEN_MAX) return false;
    if (c->climb_grad10 < CFG_CLIMB_GRAD_MIN || c->climb_grad10 > CFG_CLIMB_GRAD_MAX) return false;
    if (c->climb_gain_10m > CFG_CLIMB_GAIN_MAX) return false;
    for (int i = 0; i < OV_REMIND_COUNT; i++) if (c->remind_min[i] > CFG_REMIND_MAX_MIN) return false;
    for (int i = 0; i < CFG_ACTIVITIES; i++) {
        if (c->act_lap_m[i] > CFG_LAP_MAX_M) return false;
        if (c->act_pause10[i] < CFG_AUTO_PAUSE_MIN || c->act_pause10[i] > CFG_AUTO_PAUSE_MAX) return false;
    }
    if (c->theme_auto > 1) return false;
    if (c->route_reverse > 1) return false;
    if (c->weight_kg < CFG_WEIGHT_MIN_KG || c->weight_kg > CFG_WEIGHT_MAX_KG) return false;
    if (c->height_cm < CFG_HEIGHT_MIN_CM || c->height_cm > CFG_HEIGHT_MAX_CM) return false;
    if (c->birth_year < CFG_BIRTH_MIN || c->birth_year > CFG_BIRTH_MAX) return false;
    if (c->sex > 1 || c->hr_zone_mode > 1) return false;
    if (c->max_hr && (c->max_hr < CFG_HR_MIN || c->max_hr > CFG_HR_MAX)) return false;
    if (c->lthr && (c->lthr < CFG_HR_MIN || c->lthr > CFG_HR_MAX)) return false;
    if (c->ftp_w > CFG_FTP_MAX_W) return false;
    if (c->bike_kg10 > CFG_BIKE_MAX_KG10) return false;
    if (c->wheel_mm < CFG_WHEEL_MIN_MM || c->wheel_mm > CFG_WHEEL_MAX_MM) return false;
    if (c->nsensors > CFG_MAX_SENSORS) return false;
    if (c->route[sizeof c->route - 1] != 0) return false;
    for (int p = 0; p < CFG_PAGES; p++) if (!ov_pagefmt_valid(&c->page[p])) return false;
    return c->tz_min >= -12 * 60 && c->tz_min <= 14 * 60;
}

/* Last Sunday of the month at 01:00 UTC, the instant European summer time starts (March) and ends (October). */
static int64_t last_sunday_utc(int year, int month)
{
    int y = year - (month <= 2);   /* days since 1970 of the 31st (both months have 31 days) */
    int64_t era = y / 400, yoe = y - era * 400;
    int64_t doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + 30;
    int64_t days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    return (days - (days + 4) % 7) * 86400 + 3600;
}

int32_t config_tz_s(uint32_t utc)
{
    const app_cfg_t *c = config_get();
    int32_t s = c->tz_min * 60;
    if (!c->dst_eu) return s;
    int year = 1970 + (int)(utc / 31556952u);   /* may be one off only within hours of New Year: winter either way */
    if ((int64_t)utc >= last_sunday_utc(year, 3) && (int64_t)utc < last_sunday_utc(year, 10)) s += 3600;
    return s;
}

static bool s_first_boot;
bool config_first_boot(void) { return s_first_boot; }

/* The data pages are kept per activity (ov_actpages). s_pages_of is the activity whose pages are in s_cfg.page now:
 * only those are ever stored under its id, so pages can never land in another activity's file. */
static char s_pages_of[12];

static void pages_migrate(const page_cfg_t *pages)
{
    const char *ids[OV_PROFILES_MAX];
    int n = pages ? ov_profile_count() : 0;
    for (int i = 0; i < n; i++) ids[i] = ov_profile(i)->id;
    ov_actpages_migrate(pages, ids, n);
}

static void pages_apply(const ov_profile_t *p)
{
    if (!ov_store_ready() || !strcmp(p->id, s_pages_of)) return;
    if (!ov_actpages_load(p->id, s_cfg.page)) ov_actpages_factory(s_cfg.page);
    snprintf(s_pages_of, sizeof s_pages_of, "%s", p->id);
}

static void pages_store(const ov_profile_t *p)
{
    static char saved_of[12];
    static page_cfg_t saved[CFG_PAGES];
    if (!ov_store_ready() || strcmp(p->id, s_pages_of)) return;
    if (!strcmp(saved_of, p->id) && !memcmp(saved, s_cfg.page, sizeof saved)) return;
    if (!ov_actpages_save(p->id, s_cfg.page)) return;
    snprintf(saved_of, sizeof saved_of, "%s", p->id);
    memcpy(saved, s_cfg.page, sizeof saved);
}

void config_load(void)
{
    config_defaults(&s_cfg);
    s_first_boot = false;
    s_pages_of[0] = 0;   /* s_cfg.page are the factory pages until an activity's own are loaded */
    app_cfg_t tmp;
    memset(&tmp, 0, sizeof tmp);
    size_t len = ov_store_load(STORE_NAME, &tmp, sizeof tmp);
    if (!len) {
        ESP_LOGI(TAG, "no saved config, using defaults");
        s_first_boot = ov_store_ready() || ov_store_can_create();   /* no card, nothing to remember: do not ask at every boot */
        pages_migrate(NULL);
        pages_apply(ov_profile(ov_profile_current()));
        return;
    }
    /* Older blobs are prefixes of the current struct (fields are only ever
     * appended) but their length includes the tail padding of that version,
     * so the sizes are listed explicitly. The struct was zeroed before the
     * read; fill in the defaults of the fields the blob does not have. */
    static const size_t k_len_by_version[] = { 0, 76, 78, 80, 82, 82, 118, 132, 136, 176, 180, 180, 188, 192, 192, 192, 196, 196, 196, 212, 212, 216, 220, 244, 244, 244, 244, 248, 248, 248, 256, 256, 256, 260, 260, 264, 472, 472, 476, 476, 476, 476, 480, 484, 484, 488 };
    if (tmp.magic == CFG_MAGIC && tmp.version >= 1 && tmp.version < CFG_VERSION
        && len == k_len_by_version[tmp.version]) {
        if (tmp.version < 2) tmp.theme = 0;
        if (tmp.version < 3) tmp.lap_len_m = 1000;
        if (tmp.version < 4) tmp.backlight = 70;
        if (tmp.version < 5) tmp.auto_pause = 1;
        if (tmp.version < 6) { tmp.wheel_mm = 2105; tmp.nsensors = 0; tmp.sensors_imported = 0; }
        if (tmp.version < 8) tmp.map_layers = 0xFFFFFFFF;
        if (tmp.version < 9) tmp.route[0] = 0;
        if (tmp.version < 10) tmp.theme_auto = 0;
        if (tmp.version < 11) tmp.route_reverse = 0;
        if (tmp.version < 12) profile_defaults(&tmp);
        if (tmp.version < 13) tmp.bike_kg10 = 100;
        if (tmp.version < 14) tmp.debug_log = 0;
        if (tmp.version < 15) tmp.language = LANG_EN;
        if (tmp.version < 16) tmp.map_auto_zoom = 1;
        if (tmp.version < 17) tmp.auto_pause_kmh10 = CFG_AUTO_PAUSE_DEF;
        if (tmp.version < 18) { tmp.climb_len_100m = CFG_CLIMB_LEN_DEF; tmp.climb_grad10 = CFG_CLIMB_GRAD_DEF; }
        if (tmp.version < 19) {   /* every activity starts from the values in use */
            for (int i = 0; i < CFG_ACTIVITIES; i++) {
                tmp.act_lap_m[i] = tmp.lap_len_m;
                tmp.act_pause10[i] = tmp.auto_pause_kmh10;
            }
            tmp.act_pause_on = tmp.auto_pause ? (1u << CFG_ACTIVITIES) - 1 : 0;
        }
        if (tmp.version < 22) { tmp.screen_off_5s = 12; tmp.autooff_min = 30; }
        if (tmp.version < 23) { tmp.rest_hr = 0; tmp.climb_off = 0; }
        if (tmp.version < 24) tmp.name[0] = 0;
        if (tmp.version < 25) { tmp.key_act[0] = KEYACT_PAGE; tmp.key_act[1] = KEYACT_PAUSE; tmp.key_act[2] = KEYACT_LAP; }
        if (tmp.version < 20) { tmp.sound_keys = 1; tmp.sound_system = 1; }
        if (tmp.version < 27) { tmp.climb_page = 1; tmp.climb_warn_100m = CFG_CLIMB_WARN_DEF; }
        if (tmp.version < 28) {   /* UTC was only the old starting value */
            if (!tmp.tz_min) tmp.tz_min = 60;
            tmp.dst_eu = 1;
        }
        if (tmp.version < 29) tmp.bar_hide = 0;
        if (tmp.version < 30) { tmp.goal_kind = 0; tmp.goal_zone = 2; tmp.goal_km = 40; tmp.goal_min = 60; }
        if (tmp.version < 31) tmp.turn_mute = 0;
        if (tmp.version < 32) tmp.progress_off = 0;
        if (tmp.version < 33) { tmp.imperial = 0; tmp.clock12 = 0; }
        if (tmp.version < 34) tmp.sound_touch = 0;   /* the touch tone is off unless asked for */
        if (tmp.version < 35) { tmp.backlight_auto = 0; tmp.backlight_bias = 0; }   /* manual brightness unless asked for */
        if (tmp.version < 36) ov_actpages_factory(tmp.page);   /* the pages of layouts.c are not kept: factory pages */
        if (tmp.version < 37) tmp.rejoin_off = 0;   /* the way back stays on */
        if (tmp.version < 38) tmp.climb_gain_10m = 0;   /* no filter on the height gained */
        if (tmp.version < 39) tmp.map_no_place_names = 0;   /* place names on */
        if (tmp.version < 40) tmp.sound_muted = 0;   /* tones as set */
        if (tmp.version < 41) tmp.map_poi_hidden = 0;   /* points of interest as chosen per layer */
        if (tmp.version < 42) { tmp.notif_off = 0; tmp.notif_mute = 0; tmp.notif_title_only = 0; tmp.bt_on = 0; }   /* notifications as they are shown now; Bluetooth off */
        if (tmp.version < 43) tmp.wifi_on = 1;   /* Wi-Fi as it always was: allowed */
        if (tmp.version < 44) tmp.auto_update = 1;   /* on unless switched off */
        if (tmp.version < 45) ov_keys_from_ride(tmp.key_act, tmp.key_home, tmp.key_menu);   /* after the line of version 25 */
        if (tmp.version < 46) memset(tmp.remind_min, 0, sizeof tmp.remind_min);   /* no reminders unless asked for */
        ESP_LOGI(TAG, "config upgraded from version %u", tmp.version);
        tmp.version = CFG_VERSION;
        len = sizeof tmp;
    }
    if (tmp.language >= LANG_COUNT) tmp.language = LANG_EN;   /* a newer firmware's language: keep the other settings */
    if (len == sizeof tmp) {   /* before valid(): one page it refuses would cost all the settings */
        int lost = ov_actpages_repair(tmp.page);
        if (lost) ESP_LOGW(TAG, "%d saved pages unusable, factory ones instead", lost);
    }
    if (len == sizeof tmp && valid(&tmp)) {
        s_cfg = tmp;
        ov_profile_reload();
        pages_migrate(s_cfg.page);
        config_activity_apply(ov_profile_current());
        ESP_LOGI(TAG, "config loaded");
    } else {
        ESP_LOGW(TAG, "saved config unusable (%u bytes), using defaults", (unsigned)len);
        pages_migrate(NULL);
        pages_apply(ov_profile(ov_profile_current()));
    }
}

void config_activity_apply(int a)
{
    const ov_profile_t *p = ov_profile(a);
    if (!p) return;
    s_cfg.lap_len_m = p->lap_m;
    s_cfg.auto_pause_kmh10 = p->pause10;
    s_cfg.auto_pause = p->pause_on;
    pages_apply(p);
    config_bike_apply();
}

void config_bike_apply(void)
{
    const ov_profile_t *p = ov_profile(ov_profile_current());
    const ov_bike_t *b = ov_bike(ov_bikes_find(p ? p->bike : 0));
    if (!b || b->wheel_mm < CFG_WHEEL_MIN_MM || b->wheel_mm > CFG_WHEEL_MAX_MM || b->kg10 > CFG_BIKE_MAX_KG10) return;
    s_cfg.wheel_mm = b->wheel_mm;
    s_cfg.bike_kg10 = b->kg10;
    ant_set_wheel_mm(b->wheel_mm);
}

void config_activity_store(int a)
{
    ov_profile_set_values(a, s_cfg.auto_pause, s_cfg.auto_pause_kmh10, s_cfg.lap_len_m);
    if (ov_profile(a)) pages_store(ov_profile(a));
}

esp_err_t config_save(void)
{
    config_activity_store(ov_profile_current());
    if (!ov_store_save(STORE_NAME, &s_cfg, sizeof s_cfg)) {
        ESP_LOGW(TAG, "save failed");
        return ESP_FAIL;
    }
    return ESP_OK;
}

/* Until now nothing was read or written: the values in memory are the rider's, and s_cfg.page the pages of the activity
 * in use. Without naming it in s_pages_of they would not be stored before the next start. */
esp_err_t config_store_created(void)
{
    ov_profile_keep();
    ov_bikes_keep();
    const ov_profile_t *p = ov_profile(ov_profile_current());
    if (p && !s_pages_of[0]) snprintf(s_pages_of, sizeof s_pages_of, "%s", p->id);
    pages_migrate(NULL);   /* nothing older to move: without the mark the next start gives these pages to every activity */
    return config_save();
}

bool config_sensor_add(uint8_t dev_type, uint16_t dev_num, uint8_t trans_type)
{
    for (int i = 0; i < s_cfg.nsensors; i++) {
        if (s_cfg.sensors[i].dev_type == dev_type && s_cfg.sensors[i].dev_num == dev_num) return true;
    }
    if (s_cfg.nsensors >= CFG_MAX_SENSORS) return false;
    cfg_sensor_t *e = &s_cfg.sensors[s_cfg.nsensors++];
    e->dev_type = dev_type;
    e->dev_num = dev_num;
    e->trans_type = trans_type;
    config_save();
    return true;
}

void config_sensor_remove(int idx)
{
    if (idx < 0 || idx >= s_cfg.nsensors) return;
    memmove(&s_cfg.sensors[idx], &s_cfg.sensors[idx + 1], (s_cfg.nsensors - idx - 1) * sizeof s_cfg.sensors[0]);
    s_cfg.nsensors--;
    config_save();
}
