/* openvelo: Home page and status bar (design canvas 09/12/2026). SPDX-License-Identifier: GPL-3.0-or-later
 * Memory: about 50 LVGL objects, icons are alpha masks in flash (ov_icons.c). No animation timers:
 * only a 1 s clock timer and redraws caused by touch scrolling. */
#include <stdio.h>
#include <string.h>
#include "esp_app_desc.h"
#include "units.h"
#include "ov_goal.h"
#include "board.h"
#include "config.h"
#include "ov_bt.h"
#include "ov_conn.h"
#include "ov_fonts.h"
#include "ov_home.h"
#include "ov_net.h"
#include "ov_style.h"
#include "ov_pages.h"
#include "ride.h"
#include "ov_totals.h"
#include "ov_icons.h"
#include "ov_profile.h"
#include "ov_bikes.h"
#include "fields.h"
#include "theme.h"
#include "ui_fonts.h"
#include "ov_tr.h"

#define BAR_H 28
#define BAR_FONT (&lv_font_montserrat_14)   /* one size for all; with everything on the bar is about full: 240 px */
#define BAR_GAP 4                          /* between the items */
#define BAR_GAP_IN 3                       /* between an icon and its number */
#define CARD_W 176
#define CARD_H 88
#define CARD_GAP 8
#define ROWS 5

static lv_obj_t *s_row_title[5], *s_footer;
static const char *s_row_name[5];
static const char *footer(void)
{
    static char t[64];
    snprintf(t, sizeof t, ov_tr("OpenVelo \xC2\xB7 versione %s"), esp_app_get_description()->version);
    return t;
}

static ov_home_cb_t s_cb;
static lv_obj_t *s_rec_dot, *s_lock;
static int s_rec_state;   /* 0 off, 1 recording, 2 paused: the colour is applied again when the theme changes */
static lv_obj_t *s_bar, *s_time, *s_temp, *s_gps, *s_sens, *s_sens_n, *s_bt, *s_wifi, *s_bat_box, *s_bat_fill, *s_bat_pct, *s_bat_bolt, *s_bat_halo;
static lv_obj_t *s_scroll, *s_carousel, *s_dots[OV_PROFILES_MAX], *s_dot_row;
static int s_shown[OV_PROFILES_MAX], s_nshown;   /* card -> activity */
static lv_obj_t *s_greet, *s_km, *s_km_u, *s_min, *s_min_u;
static lv_obj_t *s_row_right[ROWS], *s_row_sub[ROWS], *s_row[ROWS];
static lv_obj_t *s_muted_img[8];
static int s_muted_n, s_gps_state = 2, s_live;
static uint8_t s_pct = 100;

/* Card colours: road blue, gravel orange, MTB green, trekking yellow (canvas), then red, purple, teal, grey. */
static const struct { uint32_t bg; bool dark_text; } k_color[OV_COLORS] = {
    { 0x1A5FDB, false }, { 0xBF531C, false }, { 0x1F7F43, false }, { 0xE3BC1B, true },
    { 0xC9353C, false }, { 0x7A4BC2, false }, { 0x0E7C8C, false }, { 0x4A5560, false },
};
static const lv_image_dsc_t *const k_icon[OV_TYPES] = { &ov_icon_road_30, &ov_icon_gravel_30, &ov_icon_mtb_30, &ov_icon_trek_30 };

uint32_t ov_home_profile_color(int i, bool *dark_text)
{
    if (i < 0 || i >= OV_COLORS) i = 0;
    if (dark_text) *dark_text = k_color[i].dark_text;
    return k_color[i].bg;
}

const lv_image_dsc_t *ov_home_profile_icon(int i) {
    return k_icon[i >= 0 && i < OV_TYPES ? i : 0];
}

/* 17 px, for the small tile in the lists; 96 px, the big shape on the activity card */
static const lv_image_dsc_t *const k_icon_small[OV_TYPES] = { &ov_icon_road_17, &ov_icon_gravel_17, &ov_icon_mtb_17, &ov_icon_trek_17 };
static const lv_image_dsc_t *const k_icon_big[OV_TYPES] = { &ov_icon_road_96, &ov_icon_gravel_96, &ov_icon_mtb_96, &ov_icon_trek_96 };

const lv_image_dsc_t *ov_home_profile_icon_small(int i) {
    return k_icon_small[i >= 0 && i < OV_TYPES ? i : 0];
}

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);   /* clickable only where asked */
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, lv_style_t *style)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, ui_font(font), 0);
    lv_obj_add_style(l, style, 0);
    return l;
}

static lv_obj_t *icon(lv_obj_t *parent, const lv_image_dsc_t *dsc, lv_color_t c)
{
    lv_obj_t *i = lv_image_create(parent);
    lv_image_set_src(i, dsc);
    lv_obj_set_style_image_recolor(i, c, 0);
    lv_obj_set_style_image_recolor_opa(i, LV_OPA_COVER, 0);
    return i;
}

static lv_obj_t *muted_icon(lv_obj_t *parent, const lv_image_dsc_t *dsc)
{
    lv_obj_t *i = icon(parent, dsc, theme_colors()->muted);
    if (s_muted_n < (int)(sizeof s_muted_img / sizeof s_muted_img[0])) s_muted_img[s_muted_n++] = i;
    return i;
}

static lv_color_t green(void) { return theme_status(TS_GREEN); }

/* ---- status bar ----------------------------------------------------------- */

static void clock_refresh(void)
{
    char buf[24];
    field_value(FIELD_TIME_OF_DAY, buf, sizeof buf);
    char *sec = strrchr(buf, ':');
    if (sec) *sec = 0;   /* HH:MM */
    if (strcmp(lv_label_get_text(s_time), buf)) lv_label_set_text(s_time, buf);
}

static theme_id_t s_theme_seen = (theme_id_t)-1;

static void conn_refresh(bool force);

static void clock_timer_cb(lv_timer_t *t)
{
    (void)t;
    if (!lv_obj_is_visible(s_time)) return;
    clock_refresh();
    conn_refresh(false);
    if (theme_current() != s_theme_seen) ov_home_theme();   /* auto theme or menu changed it */
}

static void bolt_apply(void);
static void rec_colors(void)
{
    if (!s_rec_dot || !s_rec_state) return;
    lv_color_t c = s_rec_state == 1 ? theme_status(TS_RED) : theme_status(TS_AMBER);
    lv_obj_set_style_bg_color(s_rec_dot, c, 0);
}

static void shown(lv_obj_t *o, bool on)
{
    if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

/* Bluetooth and Wi-Fi: hidden = switch off, grey = nothing connected (Wi-Fi barred = off for the ride), Wi-Fi arcs = signal. Touches the bar only on a change. */
static void conn_refresh(bool force)
{
    static ov_conn_t bt_seen, wifi_seen;
    const app_cfg_t *cfg = config_get();
    const theme_colors_t *c = theme_colors();
    ov_conn_t bt = ov_conn_bt(ov_bt_available() && cfg->bt_on), wifi = ov_conn_wifi(cfg->wifi_on, ride_mode() != RIDE_IDLE && !ov_net_in_use());
    if (force || bt != bt_seen) {
        shown(s_bt, bt != OV_CONN_OFF);
        lv_obj_set_style_image_recolor(s_bt, bt == OV_CONN_IDLE ? c->muted : c->fg, 0);
    }
    if (force || wifi != wifi_seen) {
        shown(s_wifi, wifi != OV_CONN_OFF);
        lv_image_set_src(s_wifi, wifi == OV_CONN_LOW ? &ov_icon_wifi_low_bar : wifi == OV_CONN_MID ? &ov_icon_wifi_mid_bar :
                         wifi == OV_CONN_RIDE ? &ov_icon_wifi_off_bar : &ov_icon_wifi_bar);
        lv_obj_set_style_image_recolor(s_wifi, wifi == OV_CONN_IDLE || wifi == OV_CONN_RIDE ? c->muted : c->fg, 0);
    }
    bt_seen = bt;
    wifi_seen = wifi;
}

static void bar_colors(void)
{
    const theme_colors_t *c = theme_colors();
    rec_colors();
    lv_obj_set_style_image_recolor(s_sens, s_live ? c->fg : c->muted, 0);
    conn_refresh(true);
    lv_obj_set_style_image_recolor(s_lock, c->fg, 0);
    lv_obj_set_style_image_recolor(s_gps, s_gps_state == 2 ? green() : s_gps_state == 1 ? theme_status(TS_AMBER) : c->muted, 0);
    lv_obj_set_style_border_color(s_bat_box, c->fg, 0);
    lv_color_t bc = s_pct <= 10 ? theme_status(TS_RED) : s_pct <= 20 ? theme_status(TS_AMBER) : green();
    lv_obj_set_style_bg_color(s_bat_fill, bc, 0);
    bolt_apply();
}

/* what the user chose to see (Impostazioni > Schermo > Barra di stato); clock, recording and lock always */
void ov_bar_apply(void)
{
    if (!s_bar) return;
    uint8_t hide = config_get()->bar_hide;
    shown(s_temp, !(hide & BAR_HIDE_TEMP));
    shown(s_gps, !(hide & BAR_HIDE_GPS));
    shown(lv_obj_get_parent(s_sens), !(hide & BAR_HIDE_SENSORS));
    conn_refresh(true);
    shown(s_bat_pct, !(hide & BAR_HIDE_BATPCT));
}

/* a swipe down that starts on the bar opens the control centre */
static void bar_pull_cb(lv_event_t *e)
{
    static int32_t from = -1;
    lv_point_t p;
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_indev_get_point(in, &p);
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) { from = p.y; return; }
    if (from < 0 || p.y - from < 30) return;
    from = -1;
    lv_indev_wait_release(in);
    ov_pages_open_control_center();
}

static void bar_build(lv_obj_t *page)
{
    lv_obj_t *bar = plain(page);
    s_bar = bar;
    lv_obj_add_flag(bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(bar, bar_pull_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(bar, bar_pull_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_set_size(bar, LCD_H_RES, BAR_H);
    lv_obj_add_style(bar, &theme_st_bg, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(bar, 6, 0);
    lv_obj_set_style_pad_column(bar, BAR_GAP, 0);

    s_time = text(bar, BAR_FONT, &theme_st_text);
    lv_label_set_text(s_time, "--:--");
    s_temp = text(bar, BAR_FONT, &theme_st_text);
    lv_label_set_text(s_temp, "");
    lv_obj_set_style_margin_left(s_temp, BAR_GAP, 0);   /* same size and colour as the time: a little further away */
    s_rec_dot = plain(bar);   /* recording: red dot, amber when paused (no ride time: it does not fit) */
    lv_obj_set_size(s_rec_dot, 8, 8);
    lv_obj_set_style_radius(s_rec_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_rec_dot, theme_status(TS_RED), 0);
    lv_obj_set_style_bg_opa(s_rec_dot, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_rec_dot, LV_OBJ_FLAG_HIDDEN);
    s_lock = icon(bar, &ov_icon_lock_bar, theme_colors()->fg);   /* touch locked */
    lv_obj_add_flag(s_lock, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *sp = plain(bar);
    lv_obj_set_size(sp, 1, 1);
    lv_obj_set_flex_grow(sp, 1);

    /* the icons that come and go are first, so that the others stay where they are */
    s_wifi = icon(bar, &ov_icon_wifi_bar, theme_colors()->fg);
    lv_obj_add_flag(s_wifi, LV_OBJ_FLAG_HIDDEN);    /* shown by conn_refresh() while the Wi-Fi switch is on */
    s_bt = icon(bar, &ov_icon_bt_bar, theme_colors()->fg);
    lv_obj_add_flag(s_bt, LV_OBJ_FLAG_HIDDEN);      /* shown by conn_refresh() while Bluetooth is on */
    lv_obj_t *sg = plain(bar);   /* sensor icon + count */
    lv_obj_set_size(sg, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(sg, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(sg, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(sg, BAR_GAP_IN, 0);
    s_sens = icon(sg, &ov_icon_sens_bar, theme_colors()->fg);
    s_sens_n = text(sg, BAR_FONT, &theme_st_text);
    lv_label_set_text(s_sens_n, "0");
    s_gps = icon(bar, &ov_icon_gps_bar, theme_colors()->muted);

    lv_obj_t *bt = plain(bar);   /* battery: outline, fill, percentage (no sign: it does not fit) */
    lv_obj_set_size(bt, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(bt, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bt, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(bt, BAR_GAP_IN, 0);
    s_bat_box = plain(bt);
    lv_obj_set_size(s_bat_box, 18, 10);
    lv_obj_set_style_border_width(s_bat_box, 1, 0);
    lv_obj_set_style_radius(s_bat_box, 3, 0);
    lv_obj_set_style_pad_all(s_bat_box, 1, 0);
    s_bat_fill = plain(s_bat_box);
    lv_obj_set_size(s_bat_fill, 14, 6);
    lv_obj_set_style_bg_opa(s_bat_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_bat_fill, 1, 0);
    /* charging: a whole bolt over the icon, it may stick out of the box (children of the box are clipped, so these belong
     * to the row); a halo in the bar colour under it keeps it readable on the fill and outside */
    s_bat_halo = lv_image_create(bt);
    s_bat_bolt = lv_image_create(bt);
    lv_image_set_src(s_bat_halo, &ov_icon_bolt_halo_14);
    lv_image_set_src(s_bat_bolt, &ov_icon_bolt_14);
    lv_obj_t *bolts[] = { s_bat_halo, s_bat_bolt };
    for (int i = 0; i < 2; i++) {
        lv_obj_add_flag(bolts[i], LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_image_recolor_opa(bolts[i], LV_OPA_COVER, 0);
    }
    s_bat_pct = text(bt, BAR_FONT, &theme_st_text);
    lv_label_set_text(s_bat_pct, "--");
    bar_colors();
    ov_bar_apply();
    lv_timer_create(clock_timer_cb, 1000, NULL);
    clock_refresh();
}

void ov_bar_show(bool on)
{
    if (!s_bar) return;
    if (on) lv_obj_remove_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
}

void ov_bar_set_lock(bool on)
{
    if (!s_lock) return;
    if (on) lv_obj_remove_flag(s_lock, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_lock, LV_OBJ_FLAG_HIDDEN);
}

void ov_bar_set_rec(int state)   /* 0 off, 1 recording (red), 2 paused (orange) */
{
    if (!s_rec_dot) return;
    s_rec_state = state;
    if (state) {
        rec_colors();
        lv_obj_remove_flag(s_rec_dot, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_rec_dot, LV_OBJ_FLAG_HIDDEN);
    }
}

static bool s_charging;
static void bolt_apply(void)
{
    if (!s_bat_bolt) return;
    shown(s_bat_halo, s_charging);
    shown(s_bat_bolt, s_charging);
    lv_obj_set_style_image_recolor(s_bat_halo, theme_colors()->bg, 0);
    lv_obj_set_style_image_recolor(s_bat_bolt, theme_colors()->fg, 0);
    lv_obj_update_layout(s_bat_box);
    lv_obj_align_to(s_bat_halo, s_bat_box, LV_ALIGN_CENTER, 0, 0);
    lv_obj_align_to(s_bat_bolt, s_bat_box, LV_ALIGN_CENTER, 0, 0);
}

void ov_bar_set_charging(bool on)
{
    s_charging = on;
    bolt_apply();
}

void ov_bar_set_battery(uint8_t pct)
{
    if (!s_bat_pct) return;
    if (pct > 100) pct = 100;
    s_pct = pct;
    lv_label_set_text_fmt(s_bat_pct, "%u", pct);
    lv_obj_set_width(s_bat_fill, pct ? 1 + pct * 13 / 100 : 0);
    bar_colors();
}

void ov_bar_set_temp(int16_t c100)
{
    if (!s_temp) return;
    lv_label_set_text_fmt(s_temp, "%d\xC2\xB0", (c100 + (c100 < 0 ? -50 : 50)) / 100);
}

void ov_bar_set_gps(int state)
{
    if (!s_gps) return;
    s_gps_state = state;
    bar_colors();
}

void ov_bar_set_sensors(int live)
{
    if (!s_sens_n) return;
    lv_label_set_text_fmt(s_sens_n, "%d", live);
    if (live == s_live) return;
    s_live = live;
    lv_obj_set_style_image_recolor(s_sens, live ? theme_colors()->fg : theme_colors()->muted, 0);
}

/* ---- home ------------------------------------------------------------------ */

static void chevron(lv_obj_t *parent) { muted_icon(parent, &ov_icon_chev_17); }

static void card_cb(lv_event_t *e)
{
    int p = (int)(intptr_t)lv_event_get_user_data(e);
    if (s_cb.on_activity) s_cb.on_activity(p);
}

static int card_index(void)
{
    int x = lv_obj_get_scroll_x(s_carousel) + (CARD_W + CARD_GAP) / 2;
    int i = x / (CARD_W + CARD_GAP);
    return i < 0 ? 0 : i >= s_nshown ? s_nshown - 1 : i;
}

static void dots_refresh(void)
{
    int cur = card_index();
    for (int i = 0; i < s_nshown; i++) {
        lv_obj_set_width(s_dots[i], i == cur ? 16 : 5);
        lv_obj_set_style_bg_color(s_dots[i], i == cur ? theme_colors()->fg : theme_colors()->line, 0);
    }
}

/* Only a swipe by the rider changes the activity: a scroll made by the program (carousel_show) must not,
 * or it could undo the choice made just before a ride starts. */
static bool s_user_scroll;

static void carousel_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_SCROLL_BEGIN) s_user_scroll = lv_indev_active() != NULL;
    else if (code == LV_EVENT_SCROLL) dots_refresh();
    else if (code == LV_EVENT_SCROLL_END) {
        if (s_user_scroll) ov_profile_select(s_shown[card_index()]);
        s_user_scroll = false;
    }
}

static lv_obj_t *profile_card(lv_obj_t *parent, int i)
{
    const ov_profile_t *pr = ov_profile(i);
    lv_color_t fg = k_color[pr->color].dark_text ? lv_color_hex(0x14181D) : lv_color_white();
    lv_obj_t *c = plain(parent);
    lv_obj_set_size(c, CARD_W, CARD_H);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_color_t base = lv_color_hex(k_color[pr->color].bg);
    lv_obj_set_style_radius(c, R_PANEL, 0);
    lv_obj_set_style_clip_corner(c, true, 0);   /* the big shape is cut by the rounded corners */
    lv_obj_set_style_bg_color(c, lv_color_mix(lv_color_white(), base, 56), 0);   /* lighter on the left, the card colour on the right */
    lv_obj_set_style_bg_grad_color(c, base, 0);
    lv_obj_set_style_bg_grad_dir(c, LV_GRAD_DIR_HOR, 0);
    lv_obj_set_style_bg_main_stop(c, 0, 0);
    lv_obj_set_style_bg_grad_stop(c, 178, 0);   /* the card colour from 70 % on */
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_color(c, lv_color_white(), 0);
    lv_obj_set_style_border_opa(c, LV_OPA_20, 0);
    lv_obj_set_style_pad_all(c, 11, 0);
    lv_obj_t *shape = icon(c, k_icon_big[pr->icon < OV_TYPES ? pr->icon : 0], fg);   /* the bike chosen as the icon */
    lv_obj_set_style_image_opa(shape, LV_OPA_40, 0);
    lv_obj_add_flag(shape, LV_OBJ_FLAG_FLOATING);
    lv_obj_set_pos(shape, 81, 1);   /* 96 px, 14 px out on the right and 22 px out at the bottom */
    lv_obj_t *col = plain(c);
    lv_obj_set_size(col, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_align(col, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *l = lv_label_create(col);
    lv_obj_set_style_text_font(l, ui_font(&lv_font_montserrat_18), 0);
    lv_obj_set_style_text_color(l, fg, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_text(l, pr->name);
    const ov_bike_t *bk = ov_bike(ov_bikes_find(pr->bike));
    if (bk) {   /* the bike of this activity, under its name */
        lv_obj_t *bl = lv_label_create(col);
        lv_obj_set_style_text_font(bl, ui_font(&lv_font_montserrat_12), 0);
        lv_obj_set_style_text_color(bl, fg, 0);
        lv_obj_set_style_text_opa(bl, LV_OPA_80, 0);
        lv_label_set_long_mode(bl, LV_LABEL_LONG_DOT);
        lv_obj_set_width(bl, LV_PCT(100));
        (lv_label_set_text)(bl, bk->name);   /* the name as it is, not translated */
    }
    lv_obj_add_event_cb(c, card_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    return c;
}

/* one card and one dot for each activity shown on Home */
static void carousel_fill(void)
{
    if (!s_dot_row) return;
    lv_obj_clean(s_carousel);
    lv_obj_clean(s_dot_row);
    s_nshown = 0;
    for (int i = 0; i < ov_profile_count(); i++) {
        if (ov_profile(i)->hidden) continue;
        s_shown[s_nshown] = i;
        lv_obj_add_flag(profile_card(s_carousel, i), LV_OBJ_FLAG_SNAPPABLE);
        lv_obj_t *d = s_dots[s_nshown++] = plain(s_dot_row);
        lv_obj_set_size(d, 5, 5);
        lv_obj_set_style_radius(d, 3, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    }
}

/* cards again (the activities may have changed), at the current one */
static void carousel_show(void)
{
    if (!s_dot_row) return;
    carousel_fill();
    int cur = 0;
    for (int i = 0; i < s_nshown; i++) if (s_shown[i] == ov_profile_current()) cur = i;
    lv_obj_update_layout(s_carousel);
    lv_obj_scroll_to_x(s_carousel, cur * (CARD_W + CARD_GAP), LV_ANIM_OFF);
    dots_refresh();
}

/* the greeting with the rider's name ("Ciao!" when there is none), the totals, the fixed texts */
void ov_home_refresh(void)
{
    for (int i = 0; i < 5; i++)   /* the fixed texts again: the language may have changed */
        if (s_row_title[i]) lv_label_set_text(s_row_title[i], s_row_name[i]);
    if (s_footer) lv_label_set_text(s_footer, footer());
    ov_totals_update();   /* a ride may have just ended or been deleted */
    carousel_show();
    if (s_row_right[2]) {
        char goal[16];
        ov_goal_label(goal, sizeof goal);
        lv_label_set_text(s_row_right[2], goal);
    }
    if (!s_greet) return;
    char hi[CFG_NAME_LEN + 16];
    if (config_get()->name[0]) snprintf(hi, sizeof hi, ov_tr("Ciao %s!"), config_get()->name);
    else snprintf(hi, sizeof hi, "%s", ov_tr("Ciao!"));
    if (strcmp(lv_label_get_text(s_greet), hi)) (lv_label_set_text)(s_greet, hi);   /* the name: as it is */
}

static void row_cb(lv_event_t *e)
{
    if (s_cb.on_row) s_cb.on_row((int)(intptr_t)lv_event_get_user_data(e));
}

static lv_obj_t *row(lv_obj_t *parent, int idx, const lv_image_dsc_t *ic, uint32_t color, const char *name)
{
    lv_obj_t *r = plain(parent);
    lv_obj_set_size(r, LCD_H_RES - 20, 46);   /* 10 px at the sides, like the lists of the other pages */
    lv_obj_set_style_margin_hor(r, 10, 0);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_style(r, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(r, R_NAV, 0);
    lv_obj_set_style_pad_hor(r, PAD_H_S, 0);
    lv_obj_set_style_pad_column(r, GAP_M, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_color(r, theme_colors()->line, LV_STATE_PRESSED);
    s_row[idx] = r;
    lv_obj_t *dot = plain(r);
    lv_obj_set_size(dot, 30, 30);
    lv_obj_set_style_radius(dot, 9, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_t *im = icon(dot, ic, lv_color_white());
    lv_obj_center(im);
    lv_obj_t *col = plain(r);   /* title, and a second line when there is something to say */
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *l = text(col, &lv_font_montserrat_14, &theme_st_text);
    lv_label_set_text(l, name);
    s_row_title[idx] = l;
    s_row_name[idx] = name;
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(l, LV_PCT(100));
    s_row_sub[idx] = text(col, &lv_font_montserrat_12, &theme_st_muted);
    lv_label_set_long_mode(s_row_sub[idx], LV_LABEL_LONG_DOT);
    lv_obj_set_width(s_row_sub[idx], LV_PCT(100));
    lv_obj_add_flag(s_row_sub[idx], LV_OBJ_FLAG_HIDDEN);
    s_row_right[idx] = text(r, &lv_font_montserrat_12, &theme_st_muted);
    lv_label_set_text(s_row_right[idx], "");
    chevron(r);
    lv_obj_add_event_cb(r, row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
    return r;
}

static lv_obj_t *line_row(lv_obj_t *parent)
{
    lv_obj_t *r = plain(parent);
    lv_obj_set_size(r, LV_PCT(100), 30);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, GAP, 0);
    return r;
}

void ov_home_build(lv_obj_t *page, const ov_home_cb_t *cb)
{
    s_cb = *cb;
    s_muted_n = 0;
    lv_obj_t *sc = lv_obj_create(page);
    lv_obj_remove_style_all(sc);
    s_scroll = sc;
    lv_obj_set_pos(sc, 0, BAR_H);
    lv_obj_set_size(sc, LCD_H_RES, LCD_V_RES - BAR_H);
    lv_obj_set_flex_flow(sc, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(sc, 0, 0);
    lv_obj_set_style_pad_top(sc, 8, 0);
    lv_obj_set_style_pad_bottom(sc, 12, 0);
    lv_obj_set_style_pad_row(sc, 9, 0);
    lv_obj_set_scroll_dir(sc, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(sc, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(sc, LV_OBJ_FLAG_SCROLLABLE);

    /* greeting and totals */
    lv_obj_t *r1 = line_row(sc);
    lv_obj_set_style_pad_hor(r1, PAD_H_S, 0);
    s_greet = text(r1, &lv_font_montserrat_20, &theme_st_text);
    lv_label_set_long_mode(s_greet, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(s_greet, 1);
    lv_obj_t *r2 = line_row(sc);
    lv_obj_set_style_pad_hor(r2, PAD_H_S, 0);
    lv_obj_set_flex_align(r2, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    s_km = text(r2, &ov_font_num_28, &theme_st_text);
    s_km_u = text(r2, &lv_font_montserrat_12, &theme_st_muted);
    s_min = text(r2, &ov_font_num_28, &theme_st_text);
    s_min_u = text(r2, &lv_font_montserrat_12, &theme_st_muted);
    lv_obj_set_style_pad_left(s_min, 6, 0);
    lv_label_set_text(s_km_u, "km");
    lv_label_set_text(s_min_u, "min");
    ov_home_set_totals(0, 0);
    ov_home_refresh();

    /* carousel of activity cards */
    s_carousel = plain(sc);
    lv_obj_set_size(s_carousel, LCD_H_RES, CARD_H);
    lv_obj_add_flag(s_carousel, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_carousel, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_flex_flow(s_carousel, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_hor(s_carousel, PAD_H_S, 0);
    lv_obj_set_style_pad_column(s_carousel, CARD_GAP, 0);
    lv_obj_set_scroll_dir(s_carousel, LV_DIR_HOR);
    lv_obj_set_scroll_snap_x(s_carousel, LV_SCROLL_SNAP_START);
    lv_obj_set_scrollbar_mode(s_carousel, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(s_carousel, carousel_cb, LV_EVENT_SCROLL_BEGIN, NULL);
    lv_obj_add_event_cb(s_carousel, carousel_cb, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(s_carousel, carousel_cb, LV_EVENT_SCROLL_END, NULL);

    lv_obj_t *dots = plain(sc);
    lv_obj_set_size(dots, LV_PCT(100), 5);
    lv_obj_set_flex_flow(dots, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dots, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(dots, 5, 0);
    s_dot_row = dots;
    carousel_fill();

    row(sc, 0, &ov_icon_sens_17, 0x12A5C9, "Sensori");
    row(sc, 1, &ov_icon_route_17, 0x2E9E57, "Percorsi");
    row(sc, 2, &ov_icon_goal_17, 0x8DB600, "Allenamento");
    row(sc, 3, &ov_icon_clock_17, 0x9B6BE0, "Storico");
    row(sc, 4, &ov_icon_gear_17, 0x5B9BE6, "Impostazioni");
    lv_obj_t *ft = text(sc, &lv_font_montserrat_12, &theme_st_muted);
    lv_obj_set_width(ft, LV_PCT(100));
    lv_obj_set_style_text_align(ft, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(ft, footer());
    s_footer = ft;

    bar_build(lv_layer_top());   /* one bar over everything that is created before the menus; hidden by ov_bar_show() */
    ov_home_reset();
}

static uint32_t s_total_km, s_total_min;

void ov_home_set_totals(uint32_t km, uint32_t minutes)
{
    if (!s_km) return;
    s_total_km = km;
    s_total_min = minutes;
    lv_label_set_text_fmt(s_km, "%lu", (unsigned long)units_conv("km", km));
    lv_label_set_text(s_km_u, units_label("km"));
    lv_label_set_text_fmt(s_min, "%lu", (unsigned long)minutes);
}

void ov_home_units(void) { ov_home_set_totals(s_total_km, s_total_min); }

void ov_home_set_sensors(int live, int paired)
{
    if (s_row_right[0]) lv_label_set_text_fmt(s_row_right[0], "%d/%d", live, paired);
}

void ov_home_set_route(const char *name, uint32_t length_m)
{
    if (!s_row_right[1]) return;
    if (!name || !*name) {
        lv_label_set_text(s_row_right[1], "");
        lv_obj_add_flag(s_row_sub[1], LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_label_set_text(s_row_sub[1], name);
        lv_obj_remove_flag(s_row_sub[1], LV_OBJ_FLAG_HIDDEN);
        char far[16];
        units_far(far, sizeof far, length_m, 1);
        lv_label_set_text(s_row_right[1], far);
    }
}

void ov_home_set_history(int rides)
{
    if (!s_row_right[3]) return;
    if (rides <= 0) lv_label_set_text(s_row_right[3], "");
    else lv_label_set_text_fmt(s_row_right[3], rides == 1 ? ov_tr("%d corsa") : ov_tr("%d corse"), rides);
}

void ov_home_theme(void)
{
    if (!s_scroll) return;
    s_theme_seen = theme_current();
    for (int i = 0; i < s_muted_n; i++) lv_obj_set_style_image_recolor(s_muted_img[i], theme_colors()->muted, 0);
    for (int i = 0; i < ROWS; i++)
        if (s_row[i]) lv_obj_set_style_bg_color(s_row[i], theme_colors()->line, LV_STATE_PRESSED);
    bar_colors();
    dots_refresh();
}

void ov_home_reset(void)
{
    if (!s_scroll) return;
    lv_obj_scroll_to_y(s_scroll, 0, LV_ANIM_OFF);
    ov_home_refresh();
}
