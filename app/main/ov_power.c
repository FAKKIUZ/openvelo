/* openvelo: power saving, screen off and automatic power off. SPDX-License-Identifier: GPL-3.0-or-later */
#include "ov_mapnet.h"
#include "lvgl.h"
#include "board.h"
#include "config.h"
#include "ov_power.h"
#include "ride.h"

static void (*s_screen)(bool on);
static void (*s_off)(void);
static bool (*s_busy)(void);
static lv_obj_t *s_cover;

bool ov_power_asleep(void) { return s_cover != NULL; }

void ov_power_wake(void)
{
    if (!s_cover) return;
    lv_obj_delete(s_cover);
    s_cover = NULL;
    lv_display_trigger_activity(NULL);
    if (s_screen) s_screen(true);
}

static void wake_async(void *u) { (void)u; ov_power_wake(); }
static void cover_cb(lv_event_t *e) { (void)e; lv_async_call(wake_async, NULL); }

static void sleep_now(void)
{
    s_cover = lv_obj_create(lv_layer_sys());   /* also above "In carica", which a touch must wake */
    lv_obj_remove_style_all(s_cover);
    lv_obj_set_size(s_cover, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_cover, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_cover, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_cover, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_cover, cover_cb, LV_EVENT_PRESSED, NULL);
    if (s_screen) s_screen(false);
}

void ov_power_sleep(void)
{
    if (s_cover || ride_mode() == RIDE_RIDING || (s_busy && s_busy())) return;
    sleep_now();
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    const app_cfg_t *c = config_get();
    ride_mode_t mode = ride_mode();
    uint32_t idle = lv_display_get_inactive_time(NULL);
    if (s_busy && s_busy()) return;
    if (s_cover && mode == RIDE_RIDING) { ov_power_wake(); return; }   /* the ride started by itself */
    if (c->autooff_min && mode == RIDE_IDLE && idle >= (uint32_t)c->autooff_min * 60000u &&
        ov_mapnet_state() != OV_MAPNET_DOWNLOADING) {   /* a region takes longer than the auto power-off */
        if (s_off) s_off();
        return;
    }
    if (!s_cover && c->screen_off_5s && mode != RIDE_RIDING && idle >= (uint32_t)c->screen_off_5s * 5000u) sleep_now();
}

void ov_power_init(void (*screen)(bool on), void (*off)(void), bool (*busy)(void))
{
    s_screen = screen;
    s_off = off;
    s_busy = busy;
    lv_timer_create(tick_cb, 1000, NULL);
}
