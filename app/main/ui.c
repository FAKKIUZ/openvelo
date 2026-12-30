/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/ui.c
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (Unscii font replaced, our ride screen first, mini menu); see UPSTREAM.md. */
/* UI: an idle page (clock, GPS / sensor state, START), a status page
 * (battery arc, environment, key indicators, event log, heap stats) and the
 * user-configurable data pages (config.c: layout + field per cell, edited
 * in the settings menu). Idle mode cycles idle <-> status with KEY_NEXT_PAGE;
 * a ride (ride.c) cycles the enabled data pages. The gear icon opens the menu. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "units.h"
#include "ov_beep.h"
#include "ov_notify.h"
#include "ov_notify_wire.h"
#include "ov_bt.h"
#include "ov_goal.h"
#include "ov_remind.h"
#include "lvgl_compat.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "lvgl.h"

#include "board.h"
#include "ui_port.h"
#include "ui.h"
#include "ov_profile.h"
#include "ov_townsign.h"
#include "ov_nav.h"
#include "stats.h"
#include "fields.h"
#include "sun.h"
#include "config.h"
#include "datapage.h"
#include "theme.h"
#include "mapview.h"
#include "l10n.h"
#include "ui_fonts.h"
#include "ov_ride.h"
#include "ov_home.h"
#include "ov_icons.h"
#include "ov_lock.h"
#include "ov_pages.h"
#include "ov_back.h"
#include "ov_power.h"
#include "ov_season.h"
#include "ov_climbauto.h"
#include "utc.h"
#include "route.h"
#include "ride.h"
#include "trip.h"
#include "tracklog.h"
#include "ov_totals.h"
#include "ov_tr.h"
#include "ov_button.h"
#include "ov_style.h"
#include "ov_climbpage.h"

#define MAX_PAGES (2 + CFG_PAGES + 1)   /* idle, status, data pages, the climb page */
#define HDR_H 28
#define PAGE_IDLE 0
#define PAGE_STATUS 1
#define PAGE_FIRST_DATA 2

static lv_obj_t *s_page_idle, *s_page_status;
static lv_obj_t *s_pages[MAX_PAGES];
static int s_npages, s_page_idx;
static int s_ring[MAX_PAGES], s_ring_n;  /* pages reachable with KEY_NEXT_PAGE in the current mode */
static ride_mode_t s_mode = RIDE_IDLE;
static datapage_t s_dp[CFG_PAGES + 1];      /* one per configured page, then the climb page */
static int s_dp_of_page[MAX_PAGES];         /* page index -> config page */
static lv_obj_t *s_data_bat[MAX_PAGES], *s_mode_lbl[MAX_PAGES];
static uint8_t s_bat_pct;
static void charge_paint(void);
static ui_diag_t s_diag;   /* what the diagnostics page shows, kept up to date by the ui_set_* calls */
static ui_action_cb_t s_on_discard_ride;
#define PROG_H 4                   /* route progress bar on the bottom edge; the data pages end above it */
static lv_obj_t *s_prog, *s_prog_fill;
static bool s_prog_on;             /* the data pages were built with room for it */
static ov_climbauto_t s_climbauto = OV_CLIMBAUTO_INIT;
static int s_climb_page = -1;      /* index of the climb page, -1 while the route has no climbs */
/* the climb page is in the ring when the route has climbs and the activity keeps it on */
static bool climb_wanted(void) { return ov_ride_has_climbs() && ov_climbpage_get()->enabled; }
static uint32_t s_climb_gen;       /* ov_climbpage_generation() the climb page was built with */
static lv_obj_t *s_gps_lost;   /* warning strip while riding without a fix */
static bool s_bat_warned;
static ui_action_cb_t s_on_start, s_on_usb, s_on_usb_reboot, s_on_power_off, s_on_end_ride;
static lv_obj_t *s_popup;
static ui_popup_t s_popup_kind;
static lv_timer_t *s_popup_timer;
static language_t s_language;

static const lv_color_t C_HDR  = LV_COLOR_MAKE(0x10, 0x40, 0xa0);


static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, ui_font(font), 0);
    lv_obj_set_style_text_color(l, color, 0);
    return l;
}

/* A label whose colour follows the theme (theme_st_text / theme_st_muted). */
static lv_obj_t *tlabel(lv_obj_t *parent, const lv_font_t *font, lv_style_t *style)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, ui_font(font), 0);
    lv_obj_add_style(l, style, 0);
    return l;
}

static lv_obj_t *page(lv_obj_t *parent)
{
    lv_obj_t *p = lv_obj_create(parent);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, LCD_H_RES, LCD_V_RES);
    lv_obj_add_style(p, &theme_st_bg, 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    return p;
}

/* The slot of the old status page stays as an empty page: the page ring falls back on it when no data page is enabled.
 * The diagnostics are an ov_pages page now (ov_pages_open_diagnostics). */
static void build_status(lv_obj_t *scr)
{
    s_page_status = page(scr);
}

static void home_activity_cb(int profile) { ov_pages_open_activity_fresh(profile); }

static void home_row_cb(int row)
{
    switch (row) {
    case 0: ov_pages_open_sensors(); break;
    case 1: ov_pages_open_routes(); break;
    case 2: ov_pages_open_goal(); break;
    case 3: ov_pages_open_history(); break;
    case 4: ov_pages_open_settings(); break;
    default: break;
    }
}

static void end_ride_cb(void) { if (s_on_end_ride) s_on_end_ride(); }

static void start_ride_cb(void) { if (s_on_start) s_on_start(); }

static void build_idle(lv_obj_t *scr)
{
    s_page_idle = page(scr);
    static const ov_home_cb_t cb = { home_activity_cb, home_row_cb };
    ov_home_build(s_page_idle, &cb);
    ov_pages_init(start_ride_cb, end_ride_cb);
}

/* ---- data pages -------------------------------------------------------- */

/* The page showing the map has its cell; any other page lets it go. Each call re-fits it (theme, layout). */
static bool page_map_rect(int idx, int *x, int *y, int *w, int *h)
{
    if (idx < PAGE_FIRST_DATA || idx >= s_npages) return false;
    return datapage_map_rect(&s_dp[s_dp_of_page[idx]], x, y, w, h);
}

static void map_place(int idx)
{
    int x, y, w, h;
    if (page_map_rect(idx, &x, &y, &w, &h)) mapview_attach(s_pages[idx], x, y, w, h);
    else mapview_detach();
}

static bool prog_wanted(void) { return !config_get()->progress_off && route_loaded(); }

static void prog_update(void)
{
    bool on = s_prog_on && s_page_idx >= PAGE_FIRST_DATA;
    if (s_prog) lv_obj_set_hidden(s_prog, !on);
    float left, off;
    uint32_t len = (uint32_t)route_length_m();
    if (!on || !len || !route_left(&left, &off)) return;   /* keeps the last value */
    float done = 1.0f - left / len;
    lv_obj_set_width(s_prog_fill, (int)(LCD_H_RES * (done < 0 ? 0 : done > 1 ? 1 : done)));
}

static void prog_build(lv_obj_t *scr)
{
    s_prog = lv_obj_create(scr);
    lv_obj_remove_style_all(s_prog);
    lv_obj_set_pos(s_prog, 0, LCD_V_RES - PROG_H);
    lv_obj_set_size(s_prog, LCD_H_RES, PROG_H);
    lv_obj_add_style(s_prog, &theme_st_line, 0);
    lv_obj_set_style_bg_color(s_prog, theme_colors()->line, 0);
    lv_obj_set_style_bg_opa(s_prog, LV_OPA_COVER, 0);
    s_prog_fill = lv_obj_create(s_prog);
    lv_obj_remove_style_all(s_prog_fill);
    lv_obj_set_size(s_prog_fill, 0, PROG_H);
    lv_obj_set_style_bg_color(s_prog_fill, theme_colors()->accent, 0);
    lv_obj_set_style_bg_opa(s_prog_fill, LV_OPA_COVER, 0);
}

/* One page made of cells: `p` is its slot in s_dp (the configured pages, then the climb page). Returns its page index. */
static int add_data_page(lv_obj_t *scr, int p, const page_cfg_t *pc, const char *tag)
{
    int idx = s_npages++;
    lv_obj_t *pg = page(scr);
    lv_obj_set_hidden(pg, true);
    s_pages[idx] = pg;
    s_dp_of_page[idx] = p;

    lv_obj_t *hdr = lv_obj_create(pg);
    lv_obj_remove_style_all(hdr);
    lv_obj_set_size(hdr, LCD_H_RES, HDR_H);
    lv_obj_set_style_bg_color(hdr, C_HDR, 0);
    lv_obj_set_style_bg_opa(hdr, LV_OPA_COVER, 0);
    lv_obj_t *t = label(hdr, &lv_font_montserrat_14, lv_color_white());
    lv_label_set_text_fmt(t, tag, p + 1);
    lv_obj_align(t, LV_ALIGN_LEFT_MID, 6, 0);
    s_data_bat[idx] = label(hdr, &lv_font_montserrat_14, lv_color_white());
    lv_label_set_text_fmt(s_data_bat[idx], "%u%%", s_bat_pct);
    lv_obj_align(s_data_bat[idx], LV_ALIGN_RIGHT_MID, -6, 0);
    s_mode_lbl[idx] = label(hdr, &lv_font_montserrat_14, lv_color_white());
    lv_label_set_text(s_mode_lbl[idx], "");
    lv_obj_align(s_mode_lbl[idx], LV_ALIGN_LEFT_MID, 36, 0);

    datapage_build(&s_dp[p], pg, pc, 0, HDR_H, LCD_H_RES, LCD_V_RES - HDR_H - (s_prog_on ? PROG_H : 0));
    return idx;
}

/* (Re)creates the enabled data pages from the configuration. */
static void build_data_pages(lv_obj_t *scr)
{
    mapview_detach();   /* it lives in one of the pages deleted below */
    bool on_climb = s_climb_page >= 0 && s_page_idx == s_climb_page;
    int back = s_climbauto.prev, back_dp = back >= PAGE_FIRST_DATA && back < s_npages ? s_dp_of_page[back] : -1;
    for (int p = 0; p <= CFG_PAGES; p++) {
        if (s_dp[p].cont) datapage_delete(&s_dp[p]);
    }
    for (int i = PAGE_FIRST_DATA; i < s_npages; i++) {
        lv_obj_delete(s_pages[i]);
        s_pages[i] = NULL;
        s_data_bat[i] = NULL;
        s_mode_lbl[i] = NULL;
    }
    s_npages = PAGE_FIRST_DATA;

    const app_cfg_t *cfg = config_get();
    s_prog_on = prog_wanted();
    for (int p = 0; p < CFG_PAGES; p++) {
        if (cfg->page[p].enabled) add_data_page(scr, p, &cfg->page[p], "P%d");
    }
    s_climb_page = -1;
    s_climb_gen = ov_climbpage_generation();
    if (climb_wanted()) s_climb_page = add_data_page(scr, CFG_PAGES, ov_climbpage_get(), "S");   /* last */
    back = -1;   /* the same page under its new number; switched off meanwhile: the first one */
    for (int i = PAGE_FIRST_DATA; i < s_npages; i++) {
        if (i != s_climb_page && (back < 0 || s_dp_of_page[i] == back_dp)) back = i;
    }
    if (on_climb) s_page_idx = s_climb_page >= 0 ? s_climb_page : back;   /* the callers show it (set_ring) */
    ov_climbauto_pages_rebuilt(&s_climbauto, back);
    if (s_prog) {   /* above the new pages, in the colours of the theme */
        lv_obj_delete(s_prog);
        prog_build(scr);
    }
}

static void fmt_session(char *buf, size_t n)
{
    uint32_t t = stats_session_ms() / 1000;
    snprintf(buf, n, "%lu:%02lu:%02lu", (unsigned long)(t / 3600), (unsigned long)(t / 60 % 60),
             (unsigned long)(t % 60));
}

/* Auto theme: light between sunrise and sunset, dark otherwise. The
 * manual choice (config theme) is left alone so switching auto off
 * returns to it. Not while the menu is open (its rows keep local colours). */
static void apply_theme_colors(void);
static void auto_theme_tick(void)
{
    bool day;
    if (!config_get()->theme_auto || !sun_is_day(&day)) return;
    theme_id_t want = day ? THEME_LIGHT : THEME_DARK;
    if (theme_current() == want) return;
    theme_set(want);
    apply_theme_colors();
    map_place(s_page_idx);
}

static uint32_t s_home_route_gen = UINT32_MAX;
static void home_route_refresh(void)
{
    uint32_t g = route_generation() << 1 | config_get()->imperial;   /* openvelo: shown again when the units change */
    if (g == s_home_route_gen) return;
    s_home_route_gen = g;
    char title[ROUTE_NAME_MAX] = "";
    if (route_loaded()) route_title(route_name(), title, sizeof title);
    ov_home_set_route(route_loaded() ? title : NULL, (uint32_t)route_length_m());
}

/* The ride page with the climb (the first of ov_ride) opens by itself shortly before a climb of the route and goes
 * back to the page it came from when the climb is over, also after a pause. A page chosen by hand in the meantime is left
 * alone (ov_climbauto.c). */
static void show_page(int idx);
static void climb_auto_tick(void)
{
    const app_cfg_t *c = config_get();
    if (!c->climb_page || c->climb_off || ride_mode() == RIDE_IDLE || s_climb_page < 0) {
        ov_climbauto_reset(&s_climbauto);
        return;
    }
    if (ride_mode() != RIDE_RIDING) {
        ov_climbauto_pause(&s_climbauto);
        return;
    }
    ov_climbauto_in_t in = {
        .climb = ov_ride_climb_near(c->climb_warn_100m * 100.0f),
        .route = route_generation(),
        .page = s_page_idx,
        .climb_page = s_climb_page,
        .can_open = s_page_idx >= PAGE_FIRST_DATA && ui_popup_active() == UI_POPUP_NONE,
        .now_ms = lv_tick_get(),
    };
    int to = ov_climbauto_step(&s_climbauto, &in);
    if (to >= 0) show_page(to);
}

static void set_ring(bool keep_page);

/* Refreshes the visible page's live content (LVGL task, 2 Hz). */
static void data_refresh_cb(lv_timer_t *t)
{
    if (s_page_idx < 0) return;
    if (prog_wanted() != s_prog_on) {   /* a route was loaded or dropped */
        build_data_pages(lv_screen_active());
        set_ring(true);
        return;
    }
    if (ov_climbpage_generation() != s_climb_gen || (s_mode != RIDE_IDLE && climb_wanted() != (s_climb_page >= 0))) {   /* another activity or page; a route with or without climbs came or went */
        build_data_pages(lv_screen_active());
        set_ring(true);
        return;
    }
    prog_update();
    climb_auto_tick();
    auto_theme_tick();
    if (s_page_idx == PAGE_IDLE) {
        home_route_refresh();
    } else if (s_page_idx >= PAGE_FIRST_DATA && s_page_idx < s_npages) {
        datapage_refresh(&s_dp[s_dp_of_page[s_page_idx]]);
        char ses[16];
        fmt_session(ses, sizeof ses);
        if (s_mode == RIDE_RIDING) {
            lv_label_set_text(s_mode_lbl[s_page_idx], ses);
            lv_obj_set_style_text_color(s_mode_lbl[s_page_idx], lv_palette_lighten(LV_PALETTE_RED, 3), 0);
        } else {
            lv_label_set_text_fmt(s_mode_lbl[s_page_idx], "%s%s", ses, ride_auto_paused() ? tr(" auto") : "");
            lv_obj_set_style_text_color(s_mode_lbl[s_page_idx], lv_palette_lighten(LV_PALETTE_ORANGE, 2), 0);
        }
    }
}

/* Pages never scroll: a horizontal drag is a page swipe (gesture_cb), and
 * LVGL only reports gestures when no object took the drag as a scroll. */
static void no_scroll(lv_obj_t *o)
{
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    uint32_t n = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < n; i++) no_scroll(lv_obj_get_child(o, i));
}

static void show_page(int idx)
{
    for (int i = 0; i < s_npages; i++) {
        lv_obj_set_hidden(s_pages[i], i != idx);
    }
    bool to_home = idx == PAGE_IDLE && s_page_idx != PAGE_IDLE;
    ov_bar_show(idx == PAGE_IDLE || idx >= PAGE_FIRST_DATA);   /* the map and status pages still have their own header */
    s_page_idx = idx;
    map_place(idx);
    if (to_home) ov_home_reset();
    if (idx >= 0 && idx != PAGE_IDLE) no_scroll(s_pages[idx]);   /* cheap; catches rebuilt cells */
    data_refresh_cb(NULL);   /* don't wait for the timer */
}

/* Moves dir (+1 / -1) steps around the current page ring. */
static void step_page(int dir)
{
    int pos = -1;
    for (int i = 0; i < s_ring_n; i++) if (s_ring[i] == s_page_idx) pos = i;
    if (pos < 0) { show_page(s_ring[0]); return; }   /* off the ring (diagnostics): back to the first page */
    show_page(s_ring[(pos + s_ring_n + dir) % s_ring_n]);
}

/* Swipe left = next page, swipe right = previous page. Gestures bubble up to
 * the screen; the menu, popups and the ride summary live on the top layer,
 * so their swipes never get here. */
static void gesture_cb(lv_event_t *e)
{
    (void)e;
    if (s_page_idx < 0 || s_ring_n < 2) return;
    for (lv_obj_t *o = lv_indev_get_active_obj(); o; o = lv_obj_get_parent(o))
        if (mapview_owns(o)) return;   /* a drag on the map pans it; pages change with the key */
    lv_indev_t *indev = lv_indev_active();
    lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    if (dir == LV_DIR_LEFT) step_page(1);
    else if (dir == LV_DIR_RIGHT) step_page(-1);
    else return;
    lv_indev_wait_release(indev);   /* no click on the cell / button the swipe started on */
}

/* Pages reachable with KEY_NEXT_PAGE: idle <-> status when idle, the data pages
 * during a ride (status page as a fallback when none is enabled). Without a ride only Home: the data pages
 * belong to the activity and appear when it starts. */
static void set_ring(bool keep_page)
{
    s_ring_n = 0;
    if (s_mode == RIDE_IDLE) {
        s_ring[s_ring_n++] = PAGE_IDLE;   /* the status page is the diagnostics screen now (Settings > System) */
    } else {
        /* the data pages, the climb page last (it also opens by itself near a climb) */
        for (int i = PAGE_FIRST_DATA; i < s_npages; i++) s_ring[s_ring_n++] = i;
        if (!s_ring_n) s_ring[s_ring_n++] = PAGE_STATUS;
    }
    int pos = 0;
    if (keep_page) {
        for (int i = 0; i < s_ring_n; i++) if (s_ring[i] == s_page_idx) pos = i;
    }
    show_page(s_ring[pos]);
}

/* Status colours are local styles set at creation: refresh them for the
 * current theme (the themed labels update themselves). */
static void apply_theme_colors(void)
{
    ov_home_theme();
    if (s_prog) {   /* openvelo: the progress bar follows day and night too */
        lv_obj_set_style_bg_color(s_prog, theme_colors()->line, 0);
        lv_obj_set_style_bg_color(s_prog_fill, theme_colors()->accent, 0);
    }
}

/* The configuration may have changed while the settings were open: rebuilds what depends on it. */
void ui_settings_closed(void)
{
    l10n_set(config_get()->language);
    if (s_language != l10n_current()) {
        s_language = l10n_current();
        fields_init();
        gps_fix_t g;
        gps_get(&g);
        ui_set_gps(&g);
    }
    apply_theme_colors();
    ov_home_reset();
    ov_home_units();
    build_data_pages(lv_screen_active());
    set_ring(true);
}

/* ---- mini menu ------------------------------------------------------- */

void ui_open_mini(void)
{
    ui_lock();
    if (ride_mode() != RIDE_IDLE) {
        ride_hold();
        ov_pages_open_pause();
    }
    ui_unlock();
}

void ui_set_mode(ride_mode_t mode)
{
    ui_lock();
    if (mode != RIDE_PAUSED) ov_pages_close_all();   /* started, resumed or ended: the pause page goes */
    ov_bar_set_rec(mode == RIDE_RIDING ? 1 : mode == RIDE_PAUSED ? 2 : 0);
    if (mode != s_mode) ov_beep_alert(mode == RIDE_IDLE ? OV_TONE_END : s_mode == RIDE_IDLE ? OV_TONE_START : OV_TONE_PAUSE);   /* start, end; pause and resume are the same short tone */
    if ((mode == RIDE_RIDING && s_mode == RIDE_IDLE) || mode == RIDE_IDLE) mapview_recenter();   /* a dragged map does not outlive the ride */
    if (mode == RIDE_IDLE) ov_lock_set(false);
    s_mode = mode;
    set_ring(mode != RIDE_IDLE && s_page_idx >= PAGE_FIRST_DATA);   /* stay on the page when pausing/resuming */
    ui_unlock();
}

void ui_maps_changed(void)
{
    ui_lock();
    set_ring(true);
    ui_unlock();
}

static void menu_usb_cb(void) { if (s_on_usb) s_on_usb(); }

void ui_set_actions(ui_action_cb_t on_start, ui_action_cb_t on_usb, ui_action_cb_t on_backlight)
{
    s_on_start = on_start;
    s_on_usb = on_usb;
    ov_pages_set_backlight_cb(on_backlight);
    ov_pages_set_usb_cb(menu_usb_cb);
}

/* ---- confirmation popups ------------------------------------------------ */

static void (*s_pair_answer)(bool);
static char s_pair_code[12];   /* "123 456", big in the pairing dialog */

static void popup_timeout_cb(lv_timer_t *t)
{
    s_popup_timer = NULL;
    if (s_popup_kind == UI_POPUP_BTPAIR) s_pair_answer = NULL;   /* the stack times out too: nothing to answer */
    ui_hide_popup();
}

/* buttons of a dialog: what they do when touched */
enum { DA_OK, DA_DISCARD, DA_CANCEL, DA_RESUME, DA_RECOVER, DA_DROP, DA_PAIR_YES, DA_PAIR_NO, DA_RESTART };
static ui_action_cb_t s_on_recover, s_on_drop, s_on_restart;

static void popup_btn_cb(lv_event_t *e)
{
    int act = (int)(intptr_t)lv_event_get_user_data(e);
    ui_action_cb_t cb = NULL;
    if (act == DA_PAIR_YES || act == DA_PAIR_NO) {
        void (*ans)(bool) = s_pair_answer;
        s_pair_answer = NULL;
        ui_hide_popup();
        if (ans) ans(act == DA_PAIR_YES);   /* the stack decides: a wrong code fails the pairing */
        return;
    }
    if (act == DA_OK) cb = s_popup_kind == UI_POPUP_POWER ? s_on_power_off : s_on_end_ride;
    else if (act == DA_DISCARD) cb = s_on_discard_ride;
    else if (act == DA_RESUME) cb = ride_resume;
    else if (act == DA_RECOVER) cb = s_on_recover;
    else if (act == DA_DROP) cb = s_on_drop;
    else if (act == DA_RESTART) cb = s_on_restart;
    ui_hide_popup();
    if (cb) cb();
}

void ui_set_power_off_cb(ui_action_cb_t cb) { s_on_power_off = cb; }
void ui_set_restart_cb(ui_action_cb_t cb) { s_on_restart = cb; }
void ui_set_end_ride_cb(ui_action_cb_t cb) { s_on_end_ride = cb; }
void ui_set_discard_ride_cb(ui_action_cb_t cb) { s_on_discard_ride = cb; }

ui_popup_t ui_popup_active(void) { return s_popup ? s_popup_kind : UI_POPUP_NONE; }

void ui_hide_popup(void)
{
    ui_lock();
    if (s_popup_timer) { lv_timer_delete(s_popup_timer); s_popup_timer = NULL; }
    if (s_popup) { lv_obj_delete(s_popup); s_popup = NULL; }
    ui_unlock();
}

typedef struct { const char *text; btn_kind_t style; int act; } dlg_btn_t;

/* a card over the dimmed screen: title, text, stacked buttons (design canvas: Spegni, Termina, Corsa corta) */
static void show_popup(ui_popup_t kind, const char *title, const char *text, const dlg_btn_t *btn, int n)
{
    ui_lock();
    if (s_popup) ui_hide_popup();
    ov_power_wake();   /* a question nobody can see is no question */
    ov_beep_alert(kind == UI_POPUP_POWER || kind == UI_POPUP_END_RIDE ? OV_TONE_CLICK : kind == UI_POPUP_ARRIVAL ? OV_TONE_ARRIVED : OV_TONE_NOTICE);   /* the power and end-ride questions: one short beep */
    lv_display_trigger_activity(NULL);
    s_popup_kind = kind;
    s_popup = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_popup);
    lv_obj_set_size(s_popup, LCD_H_RES, LCD_V_RES);
    lv_obj_add_flag(s_popup, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(s_popup, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_popup, LV_OPA_50, 0);
    lv_obj_t *c = lv_obj_create(s_popup);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, 216, LV_SIZE_CONTENT);
    lv_obj_center(c);
    lv_obj_add_style(c, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_radius(c, R_PANEL, 0);
    lv_obj_set_style_pad_all(c, 14, 0);
    lv_obj_set_style_pad_row(c, GAP, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    if (kind == UI_POPUP_ARRIVAL) {   /* the flag of the canvas, centred above the title */
        lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t *flag = lv_image_create(c);
        lv_image_set_src(flag, &ov_icon_flag_32);
        lv_obj_set_style_image_recolor(flag, theme_status(TS_GREEN), 0);
        lv_obj_set_style_image_recolor_opa(flag, LV_OPA_COVER, 0);
    }
    lv_obj_t *h = tlabel(c, &lv_font_montserrat_18, &theme_st_text);
    lv_obj_set_width(h, LV_PCT(100));
    lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(h, tr(title));
    if (kind == UI_POPUP_BTPAIR) {   /* the six digits are what the rider compares: big */
        lv_obj_t *cd = tlabel(c, &lv_font_montserrat_28, &theme_st_text);
        lv_obj_set_width(cd, LV_PCT(100));
        lv_obj_set_style_text_align(cd, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_text(cd, s_pair_code);
    }
    if (text[0]) {
        lv_obj_t *m = tlabel(c, &lv_font_montserrat_14, &theme_st_muted);
        lv_obj_set_width(m, LV_PCT(100));
        lv_obj_set_style_text_align(m, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_text(m, tr(text));
    }
    for (int i = 0; i < n; i++) {
        ov_button(c, btn[i].style, NULL, btn[i].text, BTN_H_SMALL, popup_btn_cb, (void *)(intptr_t)btn[i].act);
    }
    if (kind != UI_POPUP_RECOVER) {   /* that one waits for an answer */
        s_popup_timer = lv_timer_create(popup_timeout_cb, kind == UI_POPUP_ARRIVAL ? 15000 : kind == UI_POPUP_BTPAIR ? 31000 : 8000, NULL);   /* arrival: the rider is busy stopping */
        lv_timer_set_repeat_count(s_popup_timer, 1);
    }
    ui_unlock();
}

/* ---- ride summary ------------------------------------------------------ */

static lv_obj_t *s_summary;

static void summary_done_cb(lv_event_t *e) { ui_hide_summary(); }

bool ui_summary_active(void) { return s_summary != NULL; }

void ui_hide_summary(void)
{
    ui_lock();
    if (s_summary) { lv_obj_delete(s_summary); s_summary = NULL; }
    ui_unlock();
}

/* one figure of the summary: small grey name over the value */
static void summary_cell(lv_obj_t *grid, const char *name, const char *value)
{
    lv_obj_t *c = lv_obj_create(grid);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, LV_PCT(50), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(c, 4, 0);
    lv_obj_t *n = tlabel(c, &lv_font_montserrat_12, &theme_st_muted);
    lv_label_set_text(n, name);
    lv_obj_t *v = tlabel(c, &lv_font_montserrat_18, &theme_st_text);
    lv_label_set_text(v, value);
}

static void summary_field(lv_obj_t *grid, const char *name, field_id_t id)
{
    char buf[24], val[32];
    field_value(id, buf, sizeof buf);
    const char *unit = field_unit(id);
    snprintf(val, sizeof val, "%s%s%s", buf, *unit && strcmp(buf, "--") ? " " : "", strcmp(buf, "--") ? unit : "");
    summary_cell(grid, name, val);
}

/* "Fine corsa" of the design canvas: under the status bar, the distance first, six figures, Chiudi */
void ui_show_summary(void)
{
    char buf[24], val[32];
    ui_lock();
    ui_hide_summary();
    s_summary = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_summary);
    lv_obj_set_pos(s_summary, 0, 28);
    lv_obj_set_size(s_summary, LCD_H_RES, LCD_V_RES - 28);
    lv_obj_add_flag(s_summary, LV_OBJ_FLAG_CLICKABLE);   /* taps must not reach the page below */
    lv_obj_add_style(s_summary, &theme_st_bg, 0);
    lv_obj_set_style_bg_opa(s_summary, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(s_summary, 10, 0);
    lv_obj_set_flex_flow(s_summary, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_summary, GAP_S, 0);

    lv_obj_t *head = lv_obj_create(s_summary);   /* a title: as big as the others, with a check */
    lv_obj_remove_style_all(head);
    lv_obj_set_size(head, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(head, GAP, 0);
    lv_obj_t *ck = lv_image_create(head);
    lv_image_set_src(ck, &ov_icon_check_17);
    lv_obj_set_style_image_recolor(ck, theme_status(TS_GREEN), 0);
    lv_obj_set_style_image_recolor_opa(ck, LV_OPA_COVER, 0);
    lv_obj_t *t = tlabel(head, &lv_font_montserrat_18, &theme_st_text);
    lv_label_set_text(t, "Corsa salvata");
    field_value(FIELD_DISTANCE, buf, sizeof buf);
    snprintf(val, sizeof val, "%s %s", buf, field_unit(FIELD_DISTANCE));
    lv_obj_t *d = tlabel(s_summary, &lv_font_montserrat_28, &theme_st_text);
    lv_label_set_text(d, val);

    lv_obj_t *grid = lv_obj_create(s_summary);
    lv_obj_remove_style_all(grid);
    lv_obj_set_width(grid, LV_PCT(100));
    lv_obj_set_flex_grow(grid, 1);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    summary_field(grid, "Tempo", FIELD_SESSION_TIME);
    summary_field(grid, "Media", FIELD_STAT(STAT_SPEED, AGG_AVG));
    int up = tracklog_ascent_m();
    if (up >= 0) units_near(val, sizeof val, up);
    else snprintf(val, sizeof val, "--");
    summary_cell(grid, "Dislivello", val);
    summary_field(grid, "FC media", FIELD_STAT(STAT_HR, AGG_AVG));
    summary_field(grid, "Calorie", FIELD_CALORIES);
    summary_field(grid, "Potenza media", FIELD_STAT(STAT_POWER, AGG_AVG));

    ov_button(s_summary, B_MAIN, NULL, "Chiudi", BTN_H, summary_done_cb, NULL);
    ui_unlock();
}

/* ---- toast ------------------------------------------------------------- */

static lv_obj_t *s_toast;
static lv_timer_t *s_toast_timer;

static void toast_timeout_cb(lv_timer_t *t)
{
    s_toast_timer = NULL;
    if (s_toast) { lv_obj_delete(s_toast); s_toast = NULL; }
}

/* icon and colour role of each kind of toast (32 px masks, tinted at run time):
 * red = destructive or failed, green = done, theme accent = neutral */
#define TOAST_ACCENT (-1)
static const struct { const lv_image_dsc_t *img; int status; } k_toast_kind[] = {
    [UI_TOAST_TEXT] = { NULL, 0 },
    [UI_TOAST_TRASH] = { &ov_icon_trash_32, TS_RED },
    [UI_TOAST_UNDO] = { &ov_icon_undo_32, TOAST_ACCENT },
    [UI_TOAST_OK] = { &ov_icon_check_32, TS_GREEN },
    [UI_TOAST_WARN] = { &ov_icon_warn_32, TS_RED },
    [UI_TOAST_INFO] = { &ov_icon_info_32, TOAST_ACCENT },
    [UI_TOAST_SDCARD] = { &ov_icon_sdcard_32, TOAST_ACCENT },
};

void ui_toast_icon(ui_toast_kind_t kind, const char *text)
{
    ui_lock();
    if (s_toast_timer) { lv_timer_delete(s_toast_timer); s_toast_timer = NULL; }
    if (s_toast) { lv_obj_delete(s_toast); s_toast = NULL; }
    const theme_colors_t *tc = theme_colors();
    bool icon = kind > UI_TOAST_TEXT && kind < (ui_toast_kind_t)(sizeof k_toast_kind / sizeof k_toast_kind[0]);
    s_toast = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_toast);
    lv_obj_set_size(s_toast, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(s_toast, 14, 0);
    lv_obj_set_style_pad_ver(s_toast, icon ? 16 : 10, 0);
    lv_obj_set_style_radius(s_toast, R_PANEL, 0);
    lv_obj_set_clickable(s_toast, false);
    if (icon) {   /* a bordered panel with the icon over the text (no shadow) */
        lv_obj_set_style_bg_color(s_toast, tc->panel, 0);
        lv_obj_set_style_border_color(s_toast, tc->line, 0);
        lv_obj_set_style_border_width(s_toast, 1, 0);
        lv_obj_set_width(s_toast, 200);   /* fixed, so the content centres */
        lv_obj_set_flex_flow(s_toast, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(s_toast, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(s_toast, GAP, 0);
        lv_obj_t *im = lv_image_create(s_toast);
        lv_image_set_src(im, k_toast_kind[kind].img);
        int st = k_toast_kind[kind].status;
        lv_obj_set_style_image_recolor(im, st == TOAST_ACCENT ? tc->accent : theme_status((theme_status_t)st), 0);
        lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
    } else {
        lv_obj_set_style_bg_color(s_toast, tc->sel, 0);
    }
    lv_obj_set_style_bg_opa(s_toast, LV_OPA_COVER, 0);
    lv_obj_t *l = label(s_toast, &lv_font_montserrat_18, icon ? tc->fg : tc->sel_fg);
    lv_label_set_text(l, tr(text));
    if (icon) lv_obj_set_width(l, LV_PCT(100)); else lv_obj_set_style_max_width(l, LCD_H_RES - 40, 0);   /* a long message wraps instead of being cut */
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(s_toast);
    s_toast_timer = lv_timer_create(toast_timeout_cb, 1500, NULL);
    lv_timer_set_repeat_count(s_toast_timer, 1);
    ui_unlock();
}

void ui_show_restarting(void)
{
    ui_lock();
    ui_toast_icon(UI_TOAST_INFO, "Riavvio in corso");
    lv_refr_now(NULL);   /* the caller keeps the LVGL task until the restart */
    ui_unlock();
}

void ui_toast(const char *text) { ui_toast_icon(UI_TOAST_TEXT, text); }

void ui_show_power_popup(void)
{
    static const dlg_btn_t b[] = { { "Spegni", B_RED, DA_OK }, { "Riavvia", B_SOFT, DA_RESTART }, { "Annulla", B_SOFT, DA_CANCEL } };
    show_popup(UI_POPUP_POWER, "Spegnere?",
               ride_mode() != RIDE_IDLE ? "La corsa in corso viene salvata prima." : "", b, 3);
}

/* "52.4 km" / "0.3 km" from metres */
static void km_text(char *out, size_t n, float m)
{
    units_far(out, n, m < 0 ? 0 : m, 1);
}

void ui_show_end_ride_popup(void)
{
    char dist[16], text[96];
    float m = trip_distance_m();
    uint32_t s = stats_session_ms() / 1000;
    km_text(dist, sizeof dist, m);
    if (m < 500.0f || s < 120) {   /* too short to keep, probably started by mistake (provisional limits) */
        static const dlg_btn_t b[] = { { "Salva", B_MAIN, DA_OK }, { "Scarta", B_RED, DA_DISCARD } };
        snprintf(text, sizeof text, ov_tr("%s in %lu %s. Vuoi salvare?"), dist, (unsigned long)(s < 60 ? 1 : s / 60),
                 s < 120 ? ov_tr("minuto") : ov_tr("minuti"));
        show_popup(UI_POPUP_END_RIDE, "Corsa molto corta", text, b, 2);
        return;
    }
    static const dlg_btn_t b[] = { { "Salva", B_MAIN, DA_OK }, { "Scarta", B_RED, DA_DISCARD }, { "Annulla", B_SOFT, DA_CANCEL } };
    snprintf(text, sizeof text, "%s \xC2\xB7 %lu:%02lu:%02lu", dist, (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
    show_popup(UI_POPUP_END_RIDE, "Terminare la corsa?", text, b, 3);
}

void ui_set_touch(const char *chip_name)
{
    ui_lock();
    snprintf(s_diag.touch_chip, sizeof s_diag.touch_chip, "%s", chip_name);
    ui_unlock();
}

void ui_diag_get(ui_diag_t *out)
{
    *out = s_diag;
}

/* Warning strips under the status bar (design canvas): one at a time, the first active in this order */
enum { STRIP_LAP, STRIP_GOAL, STRIP_GPS, STRIP_SENSOR, STRIP_OFFROUTE, STRIP_BACKWARDS, STRIP_COUNT };
enum { SC_WARN, SC_INFO, SC_ALERT };
typedef struct { bool on, closed; int color; char title[48], sub[112]; uint32_t until_ms; } strip_t;
static strip_t s_strip[STRIP_COUNT];
static int s_strip_shown = -1;
static lv_obj_t *s_strip_t, *s_strip_s, *s_strip_i;

static void strip_render(void);
static void strip_async(void *u) { (void)u; strip_render(); }

/* a tap closes the strip on show until its condition ends and comes back (the next active one may take its place) */
static void strip_tap_cb(lv_event_t *e)
{
    (void)e;
    if (s_strip_shown >= 0) s_strip[s_strip_shown].closed = true;
    lv_async_call(strip_async, NULL);   /* the strip deletes itself: not from inside its own event */
}

static void strip_render(void)
{
    int id = -1;
    for (int i = 0; i < STRIP_COUNT; i++) {
        if (!s_strip[i].on) s_strip[i].closed = false;
        else if (i == STRIP_BACKWARDS && s_mode != RIDE_RIDING) continue;   /* hidden in a pause, not over: see strips_tick_cb */
        else if (id < 0 && !s_strip[i].closed) id = i;
    }
    if (id < 0) {
        if (s_gps_lost) { lv_obj_delete(s_gps_lost); s_gps_lost = NULL; s_strip_shown = -1; }
        return;
    }
    const strip_t *st = &s_strip[id];
    if (!s_gps_lost) {
        s_gps_lost = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(s_gps_lost);
        lv_obj_set_pos(s_gps_lost, 4, 30);
        lv_obj_set_size(s_gps_lost, LCD_H_RES - 8, LV_SIZE_CONTENT);   /* a long second line wraps */
        lv_obj_set_style_min_height(s_gps_lost, 60, 0);
        lv_obj_set_style_pad_ver(s_gps_lost, 4, 0);
        lv_obj_set_style_bg_opa(s_gps_lost, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(s_gps_lost, R_PANEL, 0);
        lv_obj_set_flex_flow(s_gps_lost, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(s_gps_lost, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_flag(s_gps_lost, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(s_gps_lost, strip_tap_cb, LV_EVENT_CLICKED, NULL);
        s_strip_t = label(s_gps_lost, &lv_font_montserrat_20, lv_color_white());
        lv_label_set_long_mode(s_strip_t, LV_LABEL_LONG_WRAP);
        s_strip_s = label(s_gps_lost, &lv_font_montserrat_14, lv_color_white());
        lv_label_set_long_mode(s_strip_s, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(s_strip_s, LCD_H_RES - 32);
        lv_obj_set_style_text_align(s_strip_s, LV_TEXT_ALIGN_CENTER, 0);
        s_strip_i = lv_image_create(s_gps_lost);
        lv_image_set_src(s_strip_i, &ov_icon_gps_22);
        lv_obj_set_style_image_recolor(s_strip_i, theme_status_fg(TS_AMBER), 0);
        lv_obj_set_style_image_recolor_opa(s_strip_i, LV_OPA_COVER, 0);
        lv_obj_add_flag(s_strip_i, LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_align(s_strip_i, LV_ALIGN_LEFT_MID, -34, 0);   /* in the left padding, centred in a 26 px column */
        s_strip_shown = -1;
    }
    if (s_strip_shown != id) {
        /* sensor and GPS alerts are the larger boxes of the canvas: left aligned, with an edge; GPS, off-track and wrong way have an icon too */
        bool gps = id == STRIP_GPS, off = id == STRIP_OFFROUTE || id == STRIP_BACKWARDS, icon = gps || off, alert = st->color == SC_ALERT || icon;
        lv_color_t bg = gps || st->color == SC_WARN ? theme_status(TS_AMBER) : st->color == SC_INFO ? theme_colors()->accent : theme_status(TS_RED);
        lv_color_t fg = gps || st->color == SC_WARN ? theme_status_fg(TS_AMBER) : lv_color_white();
        lv_obj_set_style_radius(s_gps_lost, R_PANEL, 0);
        lv_obj_set_style_pad_ver(s_gps_lost, 4, 0);
        lv_obj_set_style_pad_hor(s_gps_lost, alert ? 12 : 0, 0);
        if (icon) lv_obj_set_style_pad_left(s_gps_lost, 48, 0);
        lv_obj_set_hidden(s_strip_i, !icon);
        if (icon) {
            lv_image_set_src(s_strip_i, off ? &ov_icon_warn_22 : &ov_icon_gps_22);
            lv_obj_set_style_image_recolor(s_strip_i, fg, 0);
        }
        lv_obj_set_style_border_width(s_gps_lost, alert ? 1 : 0, 0);   /* no shadows: too slow to draw on the device */
        lv_obj_set_style_border_color(s_gps_lost, theme_status_fg(TS_AMBER), 0);   /* the dark ink */
        lv_obj_set_flex_align(s_gps_lost, LV_FLEX_ALIGN_CENTER, alert ? LV_FLEX_ALIGN_START : LV_FLEX_ALIGN_CENTER, alert ? LV_FLEX_ALIGN_START : LV_FLEX_ALIGN_CENTER);
        lv_obj_set_width(s_strip_s, LCD_H_RES - (icon ? 72 : alert ? 32 : 16));
        lv_obj_set_width(s_strip_t, LCD_H_RES - (icon ? 72 : alert ? 32 : 16));
        lv_obj_set_style_text_align(s_strip_t, alert ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_align(s_strip_s, alert ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_bg_color(s_gps_lost, bg, 0);
        lv_obj_set_style_text_color(s_strip_t, fg, 0);
        lv_obj_set_style_text_color(s_strip_s, fg, 0);
        s_strip_shown = id;
    }
    if (strcmp(lv_label_get_text(s_strip_t), st->title)) lv_label_set_text(s_strip_t, st->title);
    if (strcmp(lv_label_get_text(s_strip_s), st->sub)) lv_label_set_text(s_strip_s, st->sub);
}

int ui_strip_bottom(void)
{
    if (!s_gps_lost) return 0;
    lv_obj_update_layout(s_gps_lost);
    return lv_obj_get_y(s_gps_lost) + lv_obj_get_height(s_gps_lost);
}

/* Auto pause: only the pause icon, amber, in the middle of the screen */
static lv_obj_t *s_pause_icon;
static void pause_card_update(bool on)
{
    bool show = on && s_page_idx >= PAGE_FIRST_DATA;   /* every data page, map or not: same icon, same place */
    if (!show) {
        if (s_pause_icon) { lv_obj_delete(s_pause_icon); s_pause_icon = NULL; }
        return;
    }
    if (s_pause_icon) return;
    s_pause_icon = lv_image_create(lv_layer_top());
    lv_image_set_src(s_pause_icon, &ov_icon_pause_48);
    lv_obj_align(s_pause_icon, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_image_recolor(s_pause_icon, theme_status(TS_AMBER), 0);
    lv_obj_set_style_image_recolor_opa(s_pause_icon, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_pause_icon, LV_OBJ_FLAG_CLICKABLE);
}

/* the tone of a strip when it comes up; -1 = none here (the goal strip sounds at every event, see strips_tick_cb) */
static int strip_tone(int id)
{
    switch (id) {
    case STRIP_OFFROUTE: return OV_TONE_OFF_ROUTE;
    case STRIP_LAP: return OV_TONE_CLICK;
    case STRIP_GPS: case STRIP_SENSOR: return OV_TONE_LOST;
    case STRIP_GOAL: return -1;
    default: return OV_TONE_NOTICE;
    }
}

static void strip_set(int id, bool on, int color, const char *title, const char *sub)
{
    strip_t *s = &s_strip[id];
    int tone = strip_tone(id);
    if (on && !s->on && tone >= 0) ov_beep_alert(tone);
    if (on && (!s->on || (id == STRIP_SENSOR && strcmp(s->title, title)))) s->closed = false;   /* another sensor lost: show it */
    s->on = on;
    if (!on) return;
    s->color = color;
    snprintf(s->title, sizeof s->title, "%s", title);
    snprintf(s->sub, sizeof s->sub, "%s", sub);
}

/* manual lap (power key): "Giro 3 / 8.2 km · 22:14 · 24.8 km/h" for a few seconds */
void ui_show_lap(uint32_t n)
{
    char sub[64];
    uint32_t s = trip_prev_lap_time_ms() / 1000;
    float km = trip_prev_lap_distance_m() / 1000.0f;
    float kmh = s ? km * 3600.0f / s : 0;
    ui_lock();
    snprintf(sub, sizeof sub, "%.1f %s \xC2\xB7 %lu:%02lu \xC2\xB7 %.1f %s", units_conv("km", km), tr(units_label("km")), (unsigned long)(s / 60), (unsigned long)(s % 60), units_conv("km/h", kmh), tr(units_label("km/h")));
    char t[24];
    snprintf(t, sizeof t, ov_tr("Giro %lu"), (unsigned long)n);
    strip_set(STRIP_LAP, true, SC_INFO, t, sub);
    s_strip[STRIP_LAP].until_ms = lv_tick_get() + 4000;
    s_strip[STRIP_LAP].closed = false;   /* a new lap shows even if the last was closed */
    strip_render();
    ui_unlock();
}

/* distance or time goal: a thin line along the bottom of the status bar */
static void goal_line(void)
{
    static lv_obj_t *line;
    int p = s_mode == RIDE_IDLE ? -1 : ov_goal_pct();
    if (p <= 0) {
        if (line) lv_obj_set_hidden(line, true);
        return;
    }
    if (!line) {
        line = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(line);
        lv_obj_set_pos(line, 0, 26);
        lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    }
    lv_obj_set_hidden(line, false);
    lv_obj_set_size(line, LCD_H_RES * p / 100, 2);
    lv_obj_set_style_bg_color(line, theme_colors()->accent, 0);
}

/* Phone notification: a band at the bottom (the warning strips are at the top, so they never compete), 6 s, a tap closes it.
 * One at a time; the next one comes 1 s later. The text lives only in the label and in the queue (ov_notify). */
#define NOTIF_MS 6000
static lv_obj_t *s_notif;
static uint32_t s_notif_until;
static int s_notif_gap;
static lv_obj_t *s_notif_app;                  /* line with the app name in the open band, NULL if there is none */
static char s_notif_id[OV_NOTIFY_APP_MAX];     /* its app */
static char s_notif_name[OV_NOTIFY_APP_MAX];   /* the name that came while the band is open */

static void notif_close_async(void *u)
{
    (void)u;
    if (s_notif) { lv_obj_delete(s_notif); s_notif = s_notif_app = NULL; }
    s_notif_gap = 1;
}
static void notif_tap_cb(lv_event_t *e)
{
    (void)e;
    lv_async_call(notif_close_async, NULL);   /* the band deletes itself: not from inside its own event */
}

/* ANCS sends the bundle id ("net.whatsapp.WhatsApp"); Android sends a readable name. When the iPhone has not said the name
 * of the app (ov_notify_t.name) known ids get a proper name, any other dotted id shows its last part with a capital. */
static const struct { const char *id, *name; } k_apps[] = {
    {"com.apple.MobileSMS", "Messaggi"}, {"com.apple.mobilephone", "Telefono"}, {"com.apple.mobilemail", "Mail"},
    {"com.apple.facetime", "FaceTime"}, {"net.whatsapp.WhatsApp", "WhatsApp"}, {"ph.telegra.Telegraph", "Telegram"},
    {"com.burbn.instagram", "Instagram"},
};
static const char *notif_app_name(const char *id, char *buf, size_t cap)
{
    for (size_t i = 0; i < sizeof k_apps / sizeof k_apps[0]; i++)
        if (!strcmp(id, k_apps[i].id)) return ov_tr(k_apps[i].name);
    const char *dot = strrchr(id, '.');
    if (!dot || !dot[1] || strchr(id, ' ') || dot == strchr(id, '.')) return id;   /* a readable name ("Mail.ru") stays as it is */
    snprintf(buf, cap, "%s", dot + 1);
    if (buf[0] >= 'a' && buf[0] <= 'z') buf[0] = (char)(buf[0] - 'a' + 'A');
    return buf;
}

static bool notif_is_call(const ov_notify_t *n)
{
    return (n->flags & OV_NOTIFY_F_CALL) || !strcmp(n->app, "com.apple.mobilephone") || !strcmp(n->app, "com.apple.facetime");
}

/* chat apps: ANCS sends the bundle id, Android a readable name */
static bool notif_is_message(const ov_notify_t *n)
{
    static const char *const k_chat[] = {
        "com.apple.MobileSMS", "net.whatsapp.WhatsApp", "ph.telegra.Telegraph", "com.burbn.instagram",
        "org.whispersystems.signal", "com.facebook.Messenger",
        "Messaggi", "Messages", "SMS", "WhatsApp", "Telegram", "Instagram", "Signal", "Messenger",
    };
    for (size_t i = 0; i < sizeof k_chat / sizeof k_chat[0]; i++)
        if (!strcasecmp(n->app, k_chat[i])) return true;
    return false;
}

static void notif_show(const ov_notify_t *n)
{
    const theme_colors_t *tc = theme_colors();
    lv_color_t ac = notif_is_call(n) ? theme_status(TS_GREEN) : tc->accent;   /* a call stands out: green frame and app name */
    s_notif = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_notif);
    lv_obj_set_size(s_notif, LCD_H_RES - 2 * GAP_XS, LV_SIZE_CONTENT);
    lv_obj_align(s_notif, LV_ALIGN_BOTTOM_MID, 0, -GAP_XS);
    lv_obj_set_style_pad_ver(s_notif, GAP, 0);
    lv_obj_set_style_pad_hor(s_notif, PAD_H, 0);
    lv_obj_set_style_pad_row(s_notif, GAP_XS, 0);
    lv_obj_set_style_bg_opa(s_notif, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_notif, tc->panel, 0);
    lv_obj_set_style_border_width(s_notif, 1, 0);
    lv_obj_set_style_border_color(s_notif, ac, 0);
    lv_obj_set_style_radius(s_notif, R_PANEL, 0);
    lv_obj_set_flex_flow(s_notif, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(s_notif, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_notif, notif_tap_cb, LV_EVENT_CLICKED, NULL);
    int w = LCD_H_RES - 2 * GAP_XS - 2 * PAD_H - 2;
    bool title_only = config_get()->notif_title_only;
    snprintf(s_notif_id, sizeof s_notif_id, "%s", n->app);
    s_notif_name[0] = 0;
    if (n->app[0]) {   /* small line on top: which app it comes from */
        lv_obj_t *a = label(s_notif, &lv_font_montserrat_12, ac);
        lv_label_set_long_mode(a, LV_LABEL_LONG_DOT);
        lv_obj_set_size(a, w, lv_font_get_line_height(&lv_font_montserrat_12));
        char nb[OV_NOTIFY_APP_MAX];
        lv_label_set_text(a, n->name[0] ? n->name : notif_app_name(n->app, nb, sizeof nb));
        s_notif_app = a;
    }
    /* title only: a message with no title shows its text on one line instead, so the band is never empty */
    const char *head = n->title[0] ? n->title : (title_only ? n->text : "");
    if (head[0]) {
        lv_obj_t *t = label(s_notif, &lv_font_montserrat_18, tc->fg);
        lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
        lv_obj_set_size(t, w, lv_font_get_line_height(&lv_font_montserrat_18));   /* one line */
        lv_label_set_text(t, head);
    }
    if (!title_only && n->text[0]) {
        lv_obj_t *x = label(s_notif, &lv_font_montserrat_14, tc->muted);
        lv_label_set_long_mode(x, LV_LABEL_LONG_DOT);
        lv_obj_set_size(x, w, 2 * lv_font_get_line_height(&lv_font_montserrat_14));   /* two lines, then "..." */
        lv_label_set_text(x, n->text);
    }
    s_notif_until = lv_tick_get() + NOTIF_MS;
    if (!config_get()->notif_mute && !(n->flags & OV_NOTIFY_F_SILENT))
        ov_beep_alert(notif_is_call(n) ? OV_TONE_CALL : notif_is_message(n) ? OV_TONE_MESSAGE : OV_TONE_NOTICE);
}

void ui_notify_push(const ov_notify_t *n)
{
    ui_lock();
    if (!config_get()->notif_off && !ui_charge_screen_active()) ov_notify_push(n);   /* off, or the unit only looks off ("In carica"): nothing is kept */
    ui_unlock();
}

/* in the LVGL task: drawing in the task of the radio overflowed its stack once (docs/NOTIFICHE.md) */
static void notif_name_async(void *u)
{
    (void)u;
    if (s_notif_app && s_notif_name[0]) lv_label_set_text(s_notif_app, s_notif_name);
}

void ui_notify_app_name(const char *app, const char *name)
{
    char id[OV_NOTIFY_APP_MAX], nm[OV_NOTIFY_APP_MAX];
    ov_notify_clean(id, sizeof id, app, sizeof id - 1);
    ov_notify_clean(nm, sizeof nm, name, sizeof nm - 1);
    if (!id[0] || !nm[0]) return;   /* a name with no letter of our fonts: the one we make from the id stays */
    ui_lock();
    ov_notify_set_name(id, nm);
    if (s_notif_app && !strcmp(s_notif_id, id)) {
        memcpy(s_notif_name, nm, sizeof s_notif_name);
        lv_async_call(notif_name_async, NULL);
    }
    ui_unlock();
}

bool ui_notify_wire(const uint8_t *rec, size_t len)
{
    ui_lock();
    /* off, or the unit only looks off ("In carica"): nothing is kept, as in ui_notify_push */
    bool ok = !config_get()->notif_off && !ui_charge_screen_active() && ov_notify_wire_apply(rec, len);
    ui_unlock();
    return ok;
}

/* every second, in the LVGL timer */
static void notif_tick(void)
{
    if (s_notif) {
        if (config_get()->notif_off || (int32_t)(lv_tick_get() - s_notif_until) >= 0) notif_close_async(NULL);   /* switched off in Settings: the open band goes too */
        return;
    }
    if (s_notif_gap > 0) { s_notif_gap--; return; }
    if (s_popup) return;   /* a dialog has buttons at the bottom: the notification waits in the queue */
    ov_notify_t n;
    if (ov_notify_pop(&n)) {
        notif_show(&n);
        memset(&n, 0, sizeof n);
    }
}

/* ---- drink and eat reminders -------------------------------------------- */
#define REMIND_MS      8000
#define REMIND_BEEP_MS 400      /* from the first of the two beeps to the second; one lasts 180 ms */
static lv_obj_t *s_remind;
static lv_timer_t *s_remind_timer;

static void remind_hide(void)
{
    if (s_remind_timer) { lv_timer_delete(s_remind_timer); s_remind_timer = NULL; }
    if (s_remind) { lv_obj_delete(s_remind); s_remind = NULL; }
}
static void remind_timeout_cb(lv_timer_t *t) { (void)t; s_remind_timer = NULL; remind_hide(); }   /* LVGL deletes it, once only */
static void remind_beep_cb(lv_timer_t *t) { (void)t; ov_beep_alert(OV_TONE_REMIND); }
static void remind_tap_cb(lv_event_t *e) { (void)e; remind_hide(); }

/* A small window in the middle, not a dialog: no buttons, the page behind is not dimmed and the keys work as always. */
static void remind_show(unsigned what)
{
    static const struct { const lv_image_dsc_t *img; uint32_t color; } k_icon[OV_REMIND_COUNT] = {
        [OV_REMIND_DRINK] = { &ov_icon_bottle_48, REMIND_DRINK },
        [OV_REMIND_EAT] = { &ov_icon_cookie_48, REMIND_EAT },
    };
    const theme_colors_t *tc = theme_colors();
    remind_hide();
    ov_power_wake();
    ov_beep_alert(OV_TONE_REMIND);   /* a quiet tone: twice */
    lv_timer_set_repeat_count(lv_timer_create(remind_beep_cb, REMIND_BEEP_MS, NULL), 1);
    lv_display_trigger_activity(NULL);
    s_remind = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_remind);
    lv_obj_set_size(s_remind, 200, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(s_remind, tc->panel, 0);
    lv_obj_set_style_bg_opa(s_remind, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_remind, tc->line, 0);
    lv_obj_set_style_border_width(s_remind, 1, 0);
    lv_obj_set_style_radius(s_remind, R_PANEL, 0);
    lv_obj_set_style_pad_all(s_remind, 14, 0);
    lv_obj_set_style_pad_row(s_remind, GAP, 0);
    lv_obj_set_flex_flow(s_remind, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_remind, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *icons = lv_obj_create(s_remind);
    lv_obj_remove_style_all(icons);
    lv_obj_set_size(icons, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(icons, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(icons, GAP_L, 0);
    lv_obj_set_clickable(icons, false);
    for (int k = 0; k < OV_REMIND_COUNT; k++) {
        if (!(what & OV_REMIND_BIT(k))) continue;
        lv_obj_t *im = lv_image_create(icons);
        lv_image_set_src(im, k_icon[k].img);
        lv_obj_set_style_image_recolor(im, lv_color_hex(k_icon[k].color), 0);
        lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
    }
    lv_obj_t *l = label(s_remind, &lv_font_montserrat_18, tc->fg);
    lv_obj_set_width(l, LV_PCT(100));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(l, tr(what == OV_REMIND_BIT(OV_REMIND_DRINK) ? "\xC3\x88 ora di bere" :
                            what == OV_REMIND_BIT(OV_REMIND_EAT) ? "\xC3\x88 ora di mangiare" : "Bevi e mangia"));
    lv_obj_center(s_remind);
    lv_obj_add_flag(s_remind, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_remind, remind_tap_cb, LV_EVENT_CLICKED, NULL);
    s_remind_timer = lv_timer_create(remind_timeout_cb, REMIND_MS, NULL);
    lv_timer_set_repeat_count(s_remind_timer, 1);
}

/* Once a second. What comes first closes an open reminder too. */
static void remind_tick(void)
{
    static ov_remind_t rem;
    static int wait_s;
    static bool waited;         /* for the open window, as when it opened */
    bool ride = s_mode != RIDE_IDLE;
    if (!s_remind) waited = wait_s >= OV_REMIND_WAIT_S;
    bool room = ride && !s_popup && !s_summary && !ov_pages_active() && ov_remind_clear(ov_nav_turn_m(), ov_back_active(), waited);
    if (!room) remind_hide();
    unsigned what = ov_remind_step(&rem, ride, stats_session_ms(), config_get()->remind_min, room && s_mode == RIDE_RIDING);
    wait_s = rem.due ? wait_s + 1 : 0;
    if (what) remind_show(what);
}

/* one second at a time: which conditions hold, and the arrival dialog */
static void strips_tick_cb(lv_timer_t *t)
{
    (void)t;
    static int lost_s, off_s, move_s;
    static bool arrived_shown, move_asked;
    gps_fix_t g;
    gps_get(&g);
    bool riding = s_mode == RIDE_RIDING;
    char buf[64];

    bool gps_lost = riding && g.baud != 0 && !g.valid;
    lost_s = gps_lost ? lost_s + 1 : 0;
    strip_set(STRIP_GPS, lost_s >= 5, SC_WARN, "GPS perso", "Cerco il segnale...");
    static bool had_fix, lost_shown;   /* one tone for the first fix, one when it is back after "GPS perso" */
    if (lost_s >= 5) lost_shown = true;
    if (g.baud != 0 && g.valid) {
        if (!had_fix || lost_shown) ov_beep_alert(OV_TONE_GPS_FIX);
        had_fix = true;
        lost_shown = false;
    }

    strip_set(STRIP_SENSOR, ov_pages_sensor_lost(riding, buf, sizeof buf), SC_ALERT, buf, "Provo a riconnettere...");

    bool moving_in_pause = s_mode == RIDE_PAUSED && !ride_auto_paused() && g.valid && g.speed_kmh > 6.0f;
    move_s = moving_in_pause ? move_s + 1 : 0;
    if (s_mode != RIDE_PAUSED) move_asked = false;
    if (move_s >= 3 && !move_asked && !s_popup) {
        /* once per pause: asking again after "Resta in pausa" would nag */
        move_asked = true;
        static const dlg_btn_t b[] = { { "Riprendi", B_MAIN, DA_RESUME }, { "Resta in pausa", B_SOFT, DA_CANCEL } };
        show_popup(UI_POPUP_MOVING, "Movimento rilevato", "Riprendere la corsa?", b, 2);
    }

    pause_card_update(s_mode == RIDE_PAUSED && ride_auto_paused());

    float left = 0, off = 0;
    bool on_route = riding && route_loaded() && route_left(&left, &off);
    off_s = on_route && off > 50.0f ? off_s + 1 : 0;
    char far[16];
    if (off < 1000) units_near(far, sizeof far, off);
    else units_far(far, sizeof far, off, 1);
    char off_msg[112];
    int off_n = snprintf(off_msg, sizeof off_msg, ov_tr("A %s dal percorso"), far);
    const char *why = ov_back_fail_text(ov_back_fail());   /* second line: why there is no way back */
    if (why[0] && off_n > 0 && (size_t)off_n < sizeof off_msg) snprintf(off_msg + off_n, sizeof off_msg - (size_t)off_n, "\n%s", ov_tr(why));
    strip_set(STRIP_OFFROUTE, ov_back_enabled() && off_s >= OV_BACK_OFF_STRIP_S && !ov_back_active(),   /* only when there is no way back to show */ SC_WARN, "Fuori percorso", off_msg);
    /* a pause does not end it, or every stop would bring back the tone and a strip closed with a tap */
    strip_set(STRIP_BACKWARDS, route_backwards() && (riding || (s_mode == RIDE_PAUSED && s_strip[STRIP_BACKWARDS].on)), SC_WARN, "Percorso in senso contrario", "Niente svolte e salite");
    static uint32_t arrived_seen;
    static bool arrived_init;
    uint32_t arrived = ov_back_arrived();
    if (arrived_init && arrived != arrived_seen && riding) {   /* back on the track after being off it */
        ui_toast_icon(UI_TOAST_OK, "Di nuovo sul percorso");
        ov_beep_alert(OV_TONE_GPS_FIX);   /* same as the GPS fix, as the user chose */
    }
    arrived_seen = arrived;
    arrived_init = true;


    if (s_strip[STRIP_LAP].on && (int32_t)(lv_tick_get() - s_strip[STRIP_LAP].until_ms) >= 0) s_strip[STRIP_LAP].on = false;
    char gt[48], gs[64];
    if (ov_goal_event(riding, s_mode == RIDE_IDLE, gt, sizeof gt, gs, sizeof gs)) {
        strip_set(STRIP_GOAL, true, SC_INFO, gt, gs);
        ov_beep_alert(ov_goal_last_done() ? OV_TONE_ARRIVED : OV_TONE_START);   /* every event, even with the strip still up; the goal reached = arrival tone */
        s_strip[STRIP_GOAL].until_ms = lv_tick_get() + 6000;
        s_strip[STRIP_GOAL].closed = false;
    }
    if (s_strip[STRIP_GOAL].on && (int32_t)(lv_tick_get() - s_strip[STRIP_GOAL].until_ms) >= 0) s_strip[STRIP_GOAL].on = false;
    goal_line();
    strip_render();
    notif_tick();
    remind_tick();

    /* the end of the route: ask once per lap, only after some riding in this ride (a loop starts where it ends) */
    if (s_mode == RIDE_IDLE) arrived_shown = false;
    float len = route_length_m();
    if (on_route && left > len / 2) arrived_shown = false;   /* on another lap: its end is an arrival too */
    if (on_route && !arrived_shown && !s_popup && len > 1000.0f && left < 30.0f && off <= 50.0f &&   /* off the route: not there yet */
        trip_distance_m() >= 200.0f) {
        arrived_shown = true;
        static const dlg_btn_t b[] = { { "Termina la corsa", B_MAIN, DA_OK }, { "Continua", B_SOFT, DA_CANCEL } };
        char far[16];
        units_far(far, sizeof far, len, 1);
        char title[ROUTE_NAME_MAX];
        route_title(route_name(), title, sizeof title);
        snprintf(buf, sizeof buf, "%s \xC2\xB7 %s", title, far);
        show_popup(UI_POPUP_ARRIVAL, "Sei arrivato", buf, b, 2);
    }
}

/* Touch lock after a while without touches, only while riding and with no page open. */
static void autolock_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t s = config_get()->autolock_s;
    if (!s || s_mode != RIDE_RIDING || ov_lock_active() || ov_pages_active()) return;
    if (lv_display_get_inactive_time(NULL) >= s * 1000) ov_lock_set(true);
}

/* Boot screen (canvas "Avvio"): white logo on black, over the status bar too. It stays at least BOOT_MS, then until
 * the start work is over (maps, route, Home totals), so that Home answers when it shows; never past BOOT_MAX_MS. */
#define BOOT_MS     1800
#define BOOT_MAX_MS 8000
static lv_obj_t *s_boot;
static lv_timer_t *s_boot_timer;
static uint32_t s_boot_since;
static bool s_boot_xmas;             /* the Christmas drawings are on */
static volatile bool s_boot_ready;   /* ui_boot_ready() */

void ui_boot_ready(void) { s_boot_ready = true; }
bool ui_boot_active(void) { return s_boot != NULL; }

static void close_boot(void)
{
    if (s_boot_timer) { lv_timer_delete(s_boot_timer); s_boot_timer = NULL; }
    if (s_boot) { lv_obj_delete(s_boot); s_boot = NULL; }
    ov_totals_hurry(false);
}

static void boot_mask(const lv_image_dsc_t *src, int x, int y, uint32_t color, lv_opa_t opa)
{
    lv_obj_t *o = lv_image_create(s_boot);
    lv_image_set_src(o, src);
    lv_obj_set_style_image_recolor(o, lv_color_hex(color), 0);
    lv_obj_set_style_image_recolor_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_image_opa(o, opa, 0);
    lv_obj_set_pos(o, x, y);
}

/* At Christmas: a hat on the last letter of the logo and still snow around it. The date comes from the nRF, maybe after
 * the logo is up: asked again at every step of the boot timer until it is known. */
static void boot_xmas(void)
{
    static const struct { const lv_image_dsc_t *src; uint8_t x, opa; uint16_t y; } flakes[] = {   /* x, y: centre */
        { &ov_icon_xmas_flake_22,  38,  230,  42 }, { &ov_icon_xmas_flake_30, 196,  242,  64 }, { &ov_icon_xmas_flake_17, 112, 153,  30 },
        { &ov_icon_xmas_flake_14,  74,  140,  88 }, { &ov_icon_xmas_flake_14, 150,  128, 100 }, { &ov_icon_xmas_flake_14,  24, 128, 112 },
        { &ov_icon_xmas_flake_17,  48,  166, 232 }, { &ov_icon_xmas_flake_30, 120,  230, 262 }, { &ov_icon_xmas_flake_17, 200, 153, 236 },
        { &ov_icon_xmas_flake_22, 178,  191, 292 }, { &ov_icon_xmas_flake_22,  38,  204, 288 }, { &ov_icon_xmas_flake_14,  92, 115, 216 },
    };
    static const struct { uint8_t x; uint16_t y; } dots[] = {
        { 70, 24 }, { 160, 36 }, { 222, 24 }, { 14, 72 }, { 92, 62 }, { 136, 70 }, { 222, 112 }, { 18, 204 },
        { 150, 220 }, { 76, 262 }, { 222, 268 }, { 100, 300 }, { 148, 304 }, { 60, 206 }, { 176, 210 },
    };
    uint32_t utc;
    if (s_boot_xmas || !utc_now(&utc) || !ov_season_christmas((int64_t)utc + config_tz_s(utc))) return;
    s_boot_xmas = true;
    for (size_t i = 0; i < sizeof flakes / sizeof *flakes; i++) {
        int r = flakes[i].src->header.w / 2;
        boot_mask(flakes[i].src, flakes[i].x - r, flakes[i].y - r, 0xCFE3F5, flakes[i].opa);
    }
    for (size_t i = 0; i < sizeof dots / sizeof *dots; i++) {
        lv_obj_t *o = lv_obj_create(s_boot);
        lv_obj_remove_style_all(o);
        lv_obj_set_size(o, 3, 3);
        lv_obj_set_pos(o, dots[i].x - 1, dots[i].y - 1);
        lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(o, lv_color_hex(0xCFE3F5), 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_70, 0);
    }
    boot_mask(&ov_icon_xmas_hat_halo, 168, 121, 0x000000, LV_OPA_COVER);   /* a black edge parts the white rim from the letter */
    boot_mask(&ov_icon_xmas_hat_red, 168, 121, 0xE0202C, LV_OPA_COVER);
    boot_mask(&ov_icon_xmas_hat_white, 168, 121, 0xFFFFFF, LV_OPA_COVER);
}

static void boot_done_cb(lv_timer_t *t)
{
    boot_xmas();
    uint32_t ms = lv_tick_elaps(s_boot_since);
    if (ms >= BOOT_MAX_MS || (ms >= BOOT_MS && s_boot_ready && ov_totals_done())) close_boot();
}

static void show_boot(void)
{
    s_boot = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_boot);
    lv_obj_set_size(s_boot, LCD_H_RES, LCD_V_RES);
    lv_obj_set_style_bg_color(s_boot, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_boot, LV_OPA_COVER, 0);
    lv_obj_t *logo = lv_image_create(s_boot);
    lv_image_set_src(logo, &ov_icon_logo);
    lv_obj_set_style_image_recolor(logo, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(logo, LV_OPA_COVER, 0);
    lv_obj_center(logo);
    s_boot_xmas = false;
    boot_xmas();
    s_boot_since = lv_tick_get();
    s_boot_timer = lv_timer_create(boot_done_cb, 100, NULL);
    ov_totals_hurry(true);
}

void ui_create(void)
{
    ui_lock();
    lv_obj_t *scr = lv_screen_active();
    theme_init(config_get()->theme);
    s_language = l10n_current();
    lv_obj_add_style(scr, &theme_st_bg, 0);
    build_idle(scr);
    build_status(scr);
    mapview_create(scr, HDR_H, LCD_H_RES, LCD_V_RES - HDR_H);   /* hidden: a page cell takes it */
    s_pages[PAGE_IDLE] = s_page_idle;
    s_pages[PAGE_STATUS] = s_page_status;
    s_npages = PAGE_FIRST_DATA;
    lv_obj_set_hidden(s_page_status, true);

    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_timer_create(autolock_cb, 1000, NULL);
    lv_timer_create(strips_tick_cb, 1000, NULL);

    prog_build(scr);
    build_data_pages(scr);
    set_ring(false);
    lv_timer_create(data_refresh_cb, 500, NULL);
    ov_townsign_start();
    ov_nav_start();
    if (config_first_boot()) ov_pages_open_first_run();   /* under the boot screen */
    show_boot();
    ui_unlock();
}

/* "Batteria quasi scarica" once at 10 % or less, again only after the level went back above 15 % */
void ui_show_recover(float km, ui_action_cb_t recover, ui_action_cb_t drop)
{
    s_on_recover = recover;
    s_on_drop = drop;
    static const dlg_btn_t b[] = { { "Recupera", B_MAIN, DA_RECOVER }, { "Scarta", B_RED, DA_DROP } };
    char text[112];
    char far[16];
    units_far(far, sizeof far, km * 1000, 1);
    snprintf(text, sizeof text, ov_tr("Il dispositivo si \xC3\xA8 spento durante una corsa di\n%s. Vuoi recuperarla?"), far);
    show_popup(UI_POPUP_RECOVER, "Corsa interrotta", text, b, 2);
}

/* Bluetooth pairing: the phone shows the same 6 digits; the rider compares them.
 * Called from the BLE host task, whose stack is small (4 KB): it only leaves a request here and the dialog is built by the
 * LVGL task (lv_async_call), like every other screen. */
static struct { uint32_t code; void (*answer)(bool); bool pending; } s_pair_req;

static void pair_show_async(void *u)
{
    (void)u;
    static const dlg_btn_t b[] = { { "Corrisponde", B_MAIN, DA_PAIR_YES }, { "Non corrisponde", B_RED, DA_PAIR_NO } };
    ui_lock();
    if (!s_pair_req.pending) { ui_unlock(); return; }   /* the pairing ended before the dialog was drawn */
    s_pair_req.pending = false;
    void (*answer)(bool) = s_pair_req.answer;
    if (s_popup && s_popup_kind != UI_POPUP_BTPAIR) {   /* a question about the ride is open: it stays, the pairing is refused (retry) */
        ui_unlock();
        if (answer) answer(false);
        return;
    }
    snprintf(s_pair_code, sizeof s_pair_code, "%03u %03u", (unsigned)(s_pair_req.code / 1000 % 1000), (unsigned)(s_pair_req.code % 1000));
    s_pair_answer = answer;
    show_popup(UI_POPUP_BTPAIR, "Abbinamento Bluetooth", "Uguale a quello sul telefono?", b, 2);
    ui_unlock();
}

static void pair_close_async(void *u)
{
    (void)u;
    ui_lock();
    if (s_popup && s_popup_kind == UI_POPUP_BTPAIR) ui_hide_popup();
    ui_unlock();
}

void ui_show_pair(uint32_t code, void (*answer)(bool match))
{
    ui_lock();
    s_pair_req.code = code;
    s_pair_req.answer = answer;
    s_pair_req.pending = true;
    lv_async_call(pair_show_async, NULL);
    ui_unlock();
}

void ui_pair_close(void)
{
    ui_lock();
    s_pair_req.pending = false;   /* a dialog not drawn yet is cancelled */
    s_pair_answer = NULL;
    lv_async_call(pair_close_async, NULL);
    ui_unlock();
}

static void battery_warning(uint8_t pct)
{
    if (pct > 15) { s_bat_warned = false; return; }
    if (pct > 10 || s_bat_warned || s_popup) return;
    s_bat_warned = true;
    static const dlg_btn_t b[] = { { "Ok", B_MAIN, DA_CANCEL } };
    char text[96];
    const char *art = pct == 8 || pct == 1 ? ov_tr("l'") : pct == 0 ? ov_tr("lo ") : ov_tr("il ");
    snprintf(text, sizeof text, ride_mode() != RIDE_IDLE ? ov_tr("Resta %s%u%%. Metti in carica o termina la corsa per salvarla.") : ov_tr("Resta %s%u%%. Metti in carica."), art, pct);
    show_popup(UI_POPUP_BATTERY, "Batteria quasi scarica", text, b, 1);
}

void ui_set_battery(uint8_t pct, uint16_t mv)
{
    ui_lock();
    battery_warning(pct);
    s_diag.bat_pct = pct;
    s_diag.bat_mv = mv;
    ov_bar_set_battery(pct);
    s_bat_pct = pct;
    charge_paint();
    for (int i = 0; i < s_npages; i++) {
        if (s_data_bat[i]) lv_label_set_text_fmt(s_data_bat[i], "%u%%", pct);
    }
    ui_unlock();
}

void ui_set_env(int16_t temp_c100, uint32_t pressure_pa100)
{
    ui_lock();
    ov_bar_set_temp(temp_c100);
    s_diag.env_ok = true;
    s_diag.temp_c100 = temp_c100;
    s_diag.press_pa100 = pressure_pa100;
    ui_unlock();
}

/* The screen only lights once the nRF has said why the unit started: a cable start shows "In carica" and no logo. */
void ui_boot_hide(void)
{
    ui_lock();
    close_boot();
    ui_unlock();
}

/* The logo from the start: when the screen first lights, and when the power hold leaves the charging screen. */
void ui_boot_show(void)
{
    ui_lock();
    close_boot();
    show_boot();
    ui_unlock();
}

/* ---- charging ---------------------------------------------------------------------------- */

static lv_obj_t *s_chg, *s_chg_fill, *s_chg_pct, *s_chg_title;
static bool s_charging, s_chg_seen;
static ui_action_cb_t s_on_unplugged;

void ui_set_unplugged_cb(ui_action_cb_t cb) { s_on_unplugged = cb; }

static void charge_paint(void)
{
    if (!s_chg) return;
    lv_obj_set_width(s_chg_fill, s_bat_pct * 94 / 100);
    lv_label_set_text_fmt(s_chg_pct, "%u%%", s_bat_pct);
    lv_label_set_text(s_chg_title, s_bat_pct >= 100 ? tr("Carica completa") : tr("In carica"));
}

void ui_show_charge_screen(void)
{
    ui_lock();
    if (!s_chg) {
        const theme_colors_t *c = theme_colors();
        ov_beep_dark(true);
        s_chg = lv_obj_create(lv_layer_sys());        /* above every window, message and strip of the top layer */
        lv_obj_remove_style_all(s_chg);
        lv_obj_set_pos(s_chg, 0, 0);                  /* the whole screen, over the status bar */
        lv_obj_set_size(s_chg, LCD_H_RES, LCD_V_RES);
        lv_obj_set_style_bg_opa(s_chg, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(s_chg, c->bg, 0);
        lv_obj_set_flex_flow(s_chg, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(s_chg, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(s_chg, 14, 0);
        lv_obj_t *bat = lv_obj_create(s_chg);   /* the big battery of the canvas "In carica" */
        lv_obj_remove_style_all(bat);
        lv_obj_set_size(bat, 110, 56);
        lv_obj_set_style_border_width(bat, 4, 0);
        lv_obj_set_style_border_color(bat, c->fg, 0);
        lv_obj_set_style_radius(bat, 12, 0);
        lv_obj_set_style_pad_all(bat, 4, 0);
        lv_obj_remove_flag(bat, LV_OBJ_FLAG_SCROLLABLE);
        s_chg_fill = lv_obj_create(bat);
        lv_obj_remove_style_all(s_chg_fill);
        lv_obj_set_height(s_chg_fill, LV_PCT(100));
        lv_obj_set_style_bg_opa(s_chg_fill, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(s_chg_fill, theme_status(TS_GREEN), 0);
        lv_obj_set_style_radius(s_chg_fill, 6, 0);
        lv_obj_t *nub = lv_obj_create(s_chg);
        lv_obj_remove_style_all(nub);
        lv_obj_add_flag(nub, LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_set_size(nub, 8, 20);
        lv_obj_set_style_bg_opa(nub, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(nub, c->fg, 0);
        lv_obj_set_style_radius(nub, 4, 0);
        s_chg_pct = label(s_chg, &lv_font_montserrat_48, c->fg);
        s_chg_title = label(s_chg, &lv_font_montserrat_14, c->fg);
        lv_obj_update_layout(s_chg);
        lv_obj_align_to(nub, bat, LV_ALIGN_OUT_RIGHT_MID, -2, 0);   /* the terminal, touching the battery */
        charge_paint();
    }
    ui_unlock();
}

bool ui_charge_screen_active(void) { return s_chg != NULL; }

/* starting or stopping the radio takes a while and needs a big stack: not in the nRF link task */
static void bt_apply_cb(void *u) { (void)u; ov_bt_apply(); }
void ui_bt_apply_async(void)
{
    ui_lock();
    lv_async_call(bt_apply_cb, NULL);
    ui_unlock();
}

void ui_hide_charge_screen(void)
{
    ui_lock();
    if (s_chg) { lv_obj_delete(s_chg); s_chg = NULL; ov_beep_dark(false); }
    ui_unlock();
}

bool ui_power_ok_for_update(void) { return s_charging || s_bat_pct >= 40; }

void ui_set_charging(bool on)
{
    ui_lock();
    bool unplugged = s_charging && !on;
    s_charging = on;
    if (on) s_chg_seen = true;
    ov_bar_set_charging(on);
    ui_unlock();
    /* the cable left while the unit only runs because of it: switch off (only after the charger was seen, so a
     * status byte that never rises cannot do it) */
    if (unplugged && s_chg && s_chg_seen && s_on_unplugged) s_on_unplugged();
}

void ui_set_nrf(bool alive, uint8_t reason, const uint8_t fw[3])
{
    (void)reason;
    ui_lock();
    s_diag.nrf_alive = alive;
    if (alive) memcpy(s_diag.nrf_fw, fw, 3);
    ui_unlock();
}

void ui_set_backlight(uint8_t pct)
{
    (void)pct;
}

/* A key press wakes the screen; returns true when the press must not do anything else (the power key still works). */
bool ui_key_wake(uint8_t key, uint8_t event)
{
    ui_lock();
    bool asleep = ov_power_asleep();
    if (asleep) ov_power_wake();
    lv_display_trigger_activity(NULL);
    ui_unlock();
    /* only the power-key hold goes through: it opens the power popup */
    return asleep && !(key == KEY_POWER && (event == KEY_EVT_LONG_START || event == KEY_EVT_LONG_RELEASE));
}

void ui_power_init(void (*screen)(bool on), void (*off)(void), bool (*busy)(void))
{
    ui_lock();
    ov_power_init(screen, off, busy);
    ui_unlock();
}

void ui_key_event(uint8_t key, uint8_t evt)
{
    if (key >= NUM_KEYS) return;
    ui_lock();
    if (evt == KEY_EVT_LONG_START) {
        s_diag.key_held[key] = true;
    } else if (evt == KEY_EVT_CLICK) {
        s_diag.key_until_ms[key] = lv_tick_get() + 400;
    } else {
        s_diag.key_held[key] = false;
    }
    ui_unlock();
}

void ui_set_gps(const gps_fix_t *g)
{
    mapview_set_position(g->lat, g->lon, g->valid);
    ui_lock();
    ov_bar_set_gps(g->baud == 0 ? 0 : g->valid ? 2 : 1);
    mapview_follow();   /* now, not at the next tick of the map's timer */
    ui_unlock();
}

/* A channel's values are shown as "--" unless it is live (see ant_live). */
void ui_set_sensors(const ant_sensors_t *v, const ant_channel_t *ch, size_t nch)
{
    (void)v;
    uint32_t now = esp_timer_get_time() / 1000;
    ui_lock();
    int live_n = 0;
    for (size_t i = 0; i < nch; i++)
        if (ch[i].state == ANT_ST_CONNECTED && ch[i].pages && now - ch[i].last_rx_ms < ANT_LIVE_MS) live_n++;
    s_diag.ant_live = live_n;
    s_diag.ant_n = (int)nch;
    ov_bar_set_sensors(live_n);
    ov_home_set_sensors(live_n, (int)nch);
    ui_unlock();
}

void ui_set_sd(bool mounted, const char *name, uint32_t size_mb)
{
    ui_lock();
    s_diag.sd_ok = mounted;
    s_diag.sd_mb = size_mb;
    snprintf(s_diag.sd_name, sizeof s_diag.sd_name, "%s", mounted && name ? name : "");
    ui_unlock();
}

static void usb_reboot_cb(lv_event_t *e) { if (s_on_usb_reboot) s_on_usb_reboot(); }

void ui_set_usb_reboot_cb(ui_action_cb_t cb) { s_on_usb_reboot = cb; }

void ui_show_usb_mode(void)
{
    ui_lock();
    show_page(-1);
    lv_obj_t *p = page(lv_screen_active());
    lv_obj_t *icon = lv_image_create(p);
    lv_image_set_src(icon, &ov_icon_usb_48);
    lv_obj_set_style_image_recolor(icon, lv_palette_main(LV_PALETTE_BLUE), 0);
    lv_obj_set_style_image_recolor_opa(icon, LV_OPA_COVER, 0);
    lv_obj_align(icon, LV_ALIGN_TOP_MID, 0, 70);
    lv_obj_t *t = tlabel(p, &lv_font_montserrat_18, &theme_st_text);
    lv_label_set_text(t, tr("USB storage"));
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 140);
    lv_obj_t *h = tlabel(p, &lv_font_montserrat_14, &theme_st_muted);
    lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(h, tr("eMMC is exposed to the host.\nEject it, then reboot."));
    lv_obj_align(h, LV_ALIGN_TOP_MID, 0, 180);
    lv_obj_t *b = ov_button(p, B_MAIN, &ov_icon_refresh_22, tr("Reboot"), BTN_H, usb_reboot_cb, NULL);
    lv_obj_set_width(b, 160);
    lv_obj_align(b, LV_ALIGN_TOP_MID, 0, 236);
    lv_obj_t *k = tlabel(p, &lv_font_montserrat_14, &theme_st_muted);
    lv_label_set_text_fmt(k, tr("or hold key %d"), KEY_USB_EXIT);
    lv_obj_align(k, LV_ALIGN_TOP_MID, 0, 290);
    ui_unlock();
}

void ui_next_page(void)
{
    ui_lock();
    step_page(1);
    ui_unlock();
}

void ui_screen_off(void)
{
    ui_lock();
    ov_power_sleep();
    ui_unlock();
}

void ui_control_center(void)
{
    ui_lock();
    if (!ov_lock_active()) ov_pages_toggle_control_center();   /* it would open over the touch lock and answer the fingers */
    ui_unlock();
}

void ui_prev_page(void)
{
    ui_lock();
    step_page(-1);
    ui_unlock();
}

bool ui_menu_active(void)
{
    return ov_pages_active() || ov_pages_news_open();
}

bool ui_map_visible(void)
{
    int x, y, w, h;
    return !ov_pages_active() && page_map_rect(s_page_idx, &x, &y, &w, &h);
}

bool ui_turn_cell_visible(void)
{
    int i = s_page_idx;
    return !ov_pages_active() && i >= PAGE_FIRST_DATA && i < s_npages && datapage_has_turn(&s_dp[s_dp_of_page[i]]);
}

bool ui_home_free(void)
{
    return s_page_idx == PAGE_IDLE && s_mode == RIDE_IDLE && !ov_pages_active() && !ov_lock_active() && !ov_power_asleep()
           && !s_boot && !s_popup && !s_summary && !s_notif && !ui_charge_screen_active();
}

bool ui_menu_key(uint8_t key, uint8_t evt)
{
    ui_lock();
    bool used = ov_pages_key(key, evt);
    ui_unlock();
    return used;
}

void ui_tick(uint32_t uptime_s)
{
    (void)uptime_s;
}
