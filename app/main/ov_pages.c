/* openvelo: touch pages opened from Home. SPDX-License-Identifier: GPL-3.0-or-later
 * Memory: one page at a time is built (the one below is hidden but kept); lists use plain LVGL objects,
 * no images except flash icons, one 1 s timer while a page is open. Routes are read only for the detail page. */
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include "units.h"
#include "ov_mapnet.h"
#include "ov_mapflow.h"
#include "ov_mapfiles.h"
#include "ov_autobl.h"
#include "ov_goal.h"
#include "ov_remind.h"
#include "board.h"
#include "ov_pages.h"
#include "ui.h"
#include "ui_port.h"
#include "ov_home.h"
#include "ov_lock.h"
#include "shifting.h"
#include "ov_icons.h"
#include "ov_beep.h"
#include "ov_fonts.h"
#include "fields.h"
#include "ov_fieldfmt.h"
#include "datapage.h"
#include "ov_bikes.h"
#include "ov_keys.h"
#include "ov_upload.h"
#include "ov_wifi.h"
#include "ov_t9.h"
#include "ov_scan.h"
#include "ov_calib.h"
#include "wifi_aid.h"
#include "ride.h"
#include "ov_profile.h"
#include "ov_actpages.h"
#include "ov_climbpage.h"
#include "ov_store.h"
#include "ant.h"
#include "config.h"
#include "gps.h"
#include "health.h"
#include "ov_hist.h"
#include "history.h"
#include "utc.h"
#include "fitread.h"
#include "l10n.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "stats.h"
#include "dbglog.h"
#include "ov_newver.h"
#include "ov_townsign.h"
#include "ov_nav.h"
#include "mapview.h"
#include "ov_fit.h"
#include "ov_elev.h"
#include "ov_theme.h"
#include "route.h"
#include "ov_vroute.h"
#include "sun.h"
#include "theme.h"
#include "tracklog.h"
#include "ui_fonts.h"
#include "ov_tr.h"
#include "ov_button.h"
#include "ov_style.h"
#include "ov_bt.h"
#include "ov_notify.h"

#define PAGE_Y 28
#define PAGE_H (LCD_V_RES - PAGE_Y)
#define TITLE_H 40
/* list rows: one line, two lines, menu row with a disc, compact detail row; radius R_ROW, nav_row R_NAV */
#define ROW_H 46
#define ROW_H2 54
#define ROW_NAV_H 50
#define ROW_COMPACT_H 40
#define MAX_DEPTH 8
#define MAX_ROUTES 32
#define MAX_HIST 30

typedef struct {
    lv_obj_t *root;
    void (*build)(lv_obj_t *root, int arg);
    void (*tick)(void);
    void (*close)(void);
    int arg;
    theme_id_t theme;   /* the one its colours were set in */
    language_t lang;    /* the one its texts were written in */
} pg_t;

static pg_t s_st[MAX_DEPTH];
static int s_depth;
static lv_timer_t *s_tick, *s_hint;
static int s_hint_phase;       /* 0: next tick opens the row, 1: closes it; back to 0 at every start */
static lv_obj_t *s_hint_row;   /* the row the hint is moving: put back at 0 when the hint is cut short */
static lv_obj_t *s_dlg;
static bool s_dlg_news;        /* s_dlg is the one of a new version, over Home */
static void (*s_start)(void), (*s_end)(void);

/* ---- small widgets ----------------------------------------------------------- */

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);   /* clickable only where asked */
    return o;
}

static lv_obj_t *lbl(lv_obj_t *parent, const lv_font_t *font, lv_style_t *style)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, ui_font(font), 0);
    lv_obj_add_style(l, style, 0);
    return l;
}

static lv_obj_t *img(lv_obj_t *parent, const lv_image_dsc_t *d, lv_color_t c)
{
    lv_obj_t *i = lv_image_create(parent);
    lv_image_set_src(i, d);
    lv_obj_set_style_image_recolor(i, c, 0);
    lv_obj_set_style_image_recolor_opa(i, LV_OPA_COVER, 0);
    return i;
}

static void flex_row(lv_obj_t *o, int gap)
{
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(o, gap, 0);
}

/* a scrolling column under the title */
static lv_obj_t *list_area(lv_obj_t *root, int y, int h)
{
    lv_obj_t *l = plain(root);
    lv_obj_set_pos(l, 0, y);
    lv_obj_set_size(l, LCD_H_RES, h);
    lv_obj_add_flag(l, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);   /* clickable, or drags on empty space do not scroll it */
    lv_obj_set_scroll_dir(l, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(l, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(l, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(l, PAD_H_S, 0);
    lv_obj_set_style_pad_top(l, 6, 0);
    lv_obj_set_style_pad_bottom(l, 12, 0);
    lv_obj_set_style_pad_row(l, GAP, 0);
    return l;
}

/* The main action of a page stays at the bottom, always in front, while the list scrolls above it (PIN_H
 * high: the list gets PAGE_H - TITLE_H - PIN_H). Same look as the Start button of the activity page. */
#define PIN_H 64
static lv_obj_t *pinned_button(lv_obj_t *root, btn_kind_t kind, const lv_image_dsc_t *ic, const char *text,
                               lv_event_cb_t cb, void *ud)
{
    lv_obj_t *bar = plain(root);
    lv_obj_set_size(bar, LCD_H_RES, PIN_H);
    lv_obj_set_pos(bar, 0, PAGE_H - PIN_H);
    lv_obj_add_style(bar, &theme_st_bg, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(bar, PAD_H_S, 0);
    lv_obj_set_style_pad_top(bar, 0, 0);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_bottom(bar, 10, 0);
    return ov_button(bar, kind, ic, text, BTN_H_MAIN, cb, ud);
}

/* A destructive button ends the list it belongs to (it scrolls with it) instead of taking a fixed strip of the page. */
static lv_obj_t *end_button(lv_obj_t *list, btn_kind_t kind, const lv_image_dsc_t *ic, const char *text,
                            lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = ov_button(list, kind, ic, text, BTN_H, cb, ud);
    lv_obj_set_style_margin_top(b, 10, 0);
    return b;
}

/* Sets the width of a button without icon; a text that does not fit gets the smaller letters. */
static void button_width(lv_obj_t *b, int w)
{
    lv_obj_t *l = lv_obj_get_child(b, 0);
    lv_obj_set_width(b, w);
    lv_obj_update_layout(l);
    if (lv_obj_get_width(l) > w - 2 * GAP_XS) lv_obj_set_style_text_font(l, ui_font(&lv_font_montserrat_14), 0);
}

/* A selection row: the current choice gets a dot where the chevron is, the others lose the chevron. */
static void row_mark(lv_obj_t *r, bool current)
{
    lv_obj_t *chev = lv_obj_get_child(r, -1);
    if (current) {
        lv_obj_delete(chev);
        lv_obj_t *dot = plain(r);
        lv_obj_set_size(dot, 14, 14);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, theme_colors()->accent, 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    } else {
        lv_obj_add_flag(chev, LV_OBJ_FLAG_HIDDEN);
    }
}

/* ---- the page stack ---------------------------------------------------------- */

static void stack_tick_cb(lv_timer_t *t);
static void rebuild_top(void);
static void bikes_build(lv_obj_t *root, int arg);
static void bike_edit_build(lv_obj_t *root, int idx);
static void pause_build(lv_obj_t *root, int arg);
static void diag_build(lv_obj_t *root, int arg);
static bool edit_deselect(void);
static void first_lang_build(lv_obj_t *root, int arg);

static void hint_stop(void)
{
    if (s_hint) { lv_timer_delete(s_hint); s_hint = NULL; }
    if (s_hint_row && lv_obj_is_valid(s_hint_row)) {
        lv_obj_scroll_to_x(s_hint_row, 0, LV_ANIM_OFF);
        lv_anim_delete(s_hint_row, NULL);   /* after: stopping it calls swipe_end_cb, which must already see 0 */
    }
    s_hint_row = NULL;
}

static void push(void (*build)(lv_obj_t *, int), int arg, void (*tick)(void), void (*close)(void))
{
    if (s_depth >= MAX_DEPTH) return;
    hint_stop();
    if (s_depth) lv_obj_add_flag(s_st[s_depth - 1].root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *r = plain(lv_layer_top());
    lv_obj_set_pos(r, 0, PAGE_Y);
    lv_obj_set_size(r, LCD_H_RES, PAGE_H);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);   /* taps on empty space must not reach the Home below */
    lv_obj_add_style(r, &theme_st_bg, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    s_st[s_depth++] = (pg_t){ r, build, tick, close, arg, theme_current(), l10n_current() };
    if (!s_tick) s_tick = lv_timer_create(stack_tick_cb, 1000, NULL);
    ov_bar_show(true);
    build(r, arg);
    ESP_LOGI("ov_pages", "page depth %d: internal RAM free %u B, lowest %u B", s_depth,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
}

static bool s_ride_stale;   /* the language or a data page was changed in these settings: the ride pages are built again when they close */

static void pop(void)
{
    if (!s_depth) return;
    hint_stop();
    pg_t *p = &s_st[--s_depth];
    if (p->close) p->close();
    lv_obj_delete(p->root);
    if (s_depth) {
        lv_obj_remove_flag(s_st[s_depth - 1].root, LV_OBJ_FLAG_HIDDEN);
        if (s_st[s_depth - 1].build == bikes_build || s_st[s_depth - 1].build == bike_edit_build)
            rebuild_top();   /* a bike was added, saved or changed above: show it now */
    } else {
        if (s_tick) { lv_timer_delete(s_tick); s_tick = NULL; }
        ov_home_refresh();   /* the bike or the route may have changed */
        if (s_ride_stale) {
            s_ride_stale = false;
            ui_settings_closed();
        }
    }
}

static bool s_in_rebuild;   /* close() is also called to build a page again */

static void rebuild_top(void)
{
    if (!s_depth) return;
    pg_t *p = &s_st[s_depth - 1];
    p->theme = theme_current();
    p->lang = l10n_current();
    hint_stop();
    s_in_rebuild = true;
    if (p->close) p->close();
    s_in_rebuild = false;
    lv_obj_t *old = lv_obj_get_child_count(p->root) > 1 ? lv_obj_get_child(p->root, 1) : NULL;
    int sy = old ? lv_obj_get_scroll_y(old) : 0;   /* the list under the title keeps its place */
    lv_obj_clean(p->root);
    p->build(p->root, p->arg);
    if (sy && lv_obj_get_child_count(p->root) > 1) {
        lv_obj_update_layout(p->root);
        lv_obj_scroll_to_y(lv_obj_get_child(p->root, 1), sy, LV_ANIM_OFF);
    }
}

static void stack_tick_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_depth) return;
    if (theme_current() != s_st[s_depth - 1].theme || l10n_current() != s_st[s_depth - 1].lang) {   /* colours and texts set at build time: build again */
        rebuild_top();
        return;
    }
    if (s_st[s_depth - 1].tick) s_st[s_depth - 1].tick();
}

/* events delete the object that raised them: do the work afterwards */
static bool s_fresh_below;   /* something arrived while a page was open: the page below must show it */
static void async_pop(void *u)
{
    (void)u;
    pop();
    if (s_depth && (s_fresh_below || s_st[s_depth - 1].theme != theme_current() || s_st[s_depth - 1].lang != l10n_current())) rebuild_top();
    s_fresh_below = false;
}
static void async_rebuild(void *u) { (void)u; rebuild_top(); }
static void async_rebuild(void *u);
static void async_pop_rebuild(void *u) { (void)u; pop(); lv_async_call(async_rebuild, NULL); }
static void back_cb(lv_event_t *e) { (void)e; lv_async_call(async_pop, NULL); }

static void mflow_build(lv_obj_t *root, int arg);
static void mflow_back(void);
static void uflow_build(lv_obj_t *root, int arg);
static void uflow_back_async(void *u);

bool ov_pages_active(void) { return s_depth > 0; }
bool ov_pages_news_open(void) { return !s_depth && s_dlg && s_dlg_news; }

void ov_pages_close_all(void)
{
    if (s_dlg) { lv_obj_delete(s_dlg); s_dlg = NULL; }
    while (s_depth) pop();
}

static void key_back(void)
{
    if (s_st[s_depth - 1].build == mflow_build) mflow_back();
    else if (s_st[s_depth - 1].build == uflow_build) uflow_back_async(NULL);
    else if (!edit_deselect()) async_pop(NULL);   /* as the arrow: the page below shows what arrived meanwhile */
}

/* All the pages at once; with a ride paused, down to the pause page. One step back only in the first start, which cannot
 * be skipped, and over a map or an update being fetched, whose pages ask before stopping. */
static void key_home(void)
{
    bool step = s_st[0].build == first_lang_build;
    for (int i = 0; i < s_depth; i++) step = step || s_st[i].build == mflow_build || s_st[i].build == uflow_build;
    if (step) { key_back(); return; }
    int keep = s_st[0].build == pause_build ? 1 : 0;
    while (s_depth > keep) pop();
    if (s_depth) rebuild_top();
    s_fresh_below = false;
}

bool ov_pages_key(uint8_t key, uint8_t evt)
{
    if (ov_pages_news_open() && key == KEY_NEXT_PAGE && evt == KEY_EVT_CLICK) {   /* left key: "Dopo" */
        lv_obj_delete(s_dlg);
        s_dlg = NULL;
        return true;
    }
    if (!s_depth) return false;
    if (s_depth == 1 && s_st[0].build == pause_build) {   /* paused: right key resumes, the others do nothing */
        if (evt == KEY_EVT_CLICK && key == KEY_RIDE && !s_dlg) {
            ride_resume();
            ov_pages_close_all();
        }
        return key != KEY_RIDE || evt == KEY_EVT_CLICK;   /* a long hold still ends the ride */
    }
    bool first = s_st[0].build == first_lang_build;
    if (first && (s_depth == 1 || key == KEY_RIDE)) return true;   /* first boot: nothing to go back to, no ride before it is done */
    if (s_st[s_depth - 1].build == diag_build) return true;   /* the keys are only shown there (leave with the back arrow) */
    if (evt != KEY_EVT_CLICK) return key != KEY_RIDE;   /* a long hold still ends the ride */
    switch (ov_key_do(key, OV_KEYS_MENU)) {
    case OV_DO_RIDE:                            /* starts a ride from any page, but that would stop a download */
        if (first) return true;
        if (ride_mode() != RIDE_IDLE || ov_mapnet_state() != OV_MAPNET_DOWNLOADING) return false;
        ui_toast_icon(UI_TOAST_INFO, "Download in corso. Esci dalla pagina per partire.");
        return true;
    case OV_DO_SCREEN_OFF: return false;
    case OV_DO_HOME: if (!s_dlg) key_home(); return true;
    case OV_DO_BACK: if (!s_dlg) key_back(); return true;
    default: return true;
    }
}

static void title_bar(lv_obj_t *root, const char *text)
{
    lv_obj_t *t = plain(root);
    lv_obj_set_size(t, LCD_H_RES, TITLE_H);
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    flex_row(t, 8);
    lv_obj_set_style_pad_hor(t, PAD_H_S, 0);
    img(t, &ov_icon_back_22, theme_colors()->fg);
    lv_obj_t *l = lbl(t, &lv_font_montserrat_18, &theme_st_text);
    lv_label_set_text(l, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(l, 1);
    lv_obj_add_event_cb(t, back_cb, LV_EVENT_CLICKED, NULL);
}

/* ---- confirmation window ----------------------------------------------------- */

static void (*s_dlg_ok)(int);
static int s_dlg_arg;

static void dlg_close_async(void *u) { (void)u; if (s_dlg) { lv_obj_delete(s_dlg); s_dlg = NULL; } }
static void dlg_cancel_cb(lv_event_t *e) { (void)e; lv_async_call(dlg_close_async, NULL); }
static void dlg_ok_async(void *u)
{
    (void)u;
    void (*ok)(int) = s_dlg_ok;
    int a = s_dlg_arg;
    dlg_close_async(NULL);
    if (ok) ok(a);
}
static void dlg_ok_cb(lv_event_t *e) { (void)e; lv_async_call(dlg_ok_async, NULL); }

/* destructive: red button; otherwise blue. text is the explanation. */
static void ask(const char *title, const char *text, const char *ok_text, const char *no_text, bool destructive,
                void (*ok)(int), int arg)
{
    if (s_dlg) return;
    s_dlg_news = false;
    ov_beep_alert(OV_TONE_CLICK);   /* a question: the short beep of "Spegnere?" */
    s_dlg_ok = ok;
    s_dlg_arg = arg;
    s_dlg = plain(lv_layer_top());
    lv_obj_set_size(s_dlg, LCD_H_RES, LCD_V_RES);
    lv_obj_add_flag(s_dlg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(s_dlg, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_dlg, LV_OPA_50, 0);
    lv_obj_t *c = plain(s_dlg);
    lv_obj_set_size(c, 216, LV_SIZE_CONTENT);
    lv_obj_center(c);
    lv_obj_add_style(c, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_radius(c, R_PANEL, 0);
    lv_obj_set_style_pad_all(c, 14, 0);
    lv_obj_set_style_pad_row(c, GAP, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *h = lbl(c, &lv_font_montserrat_18, &theme_st_text);
    lv_obj_set_width(h, LV_PCT(100));
    lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(h, title);
    if (text[0]) {
        lv_obj_t *m = lbl(c, &lv_font_montserrat_12, &theme_st_muted);
        lv_obj_set_width(m, LV_PCT(100));
        lv_obj_set_style_text_align(m, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_text(m, text);
    }
    if (!ok) { ov_button(c, B_MAIN, NULL, ok_text, BTN_H_SMALL, dlg_cancel_cb, NULL); return; }   /* a notice */
    ov_button(c, destructive ? B_RED : B_MAIN, NULL, ok_text, BTN_H_SMALL, dlg_ok_cb, NULL);
    ov_button(c, B_SOFT, NULL, no_text, BTN_H_SMALL, dlg_cancel_cb, NULL);
}
static void confirm(const char *title, const char *text, const char *ok_text, bool destructive, void (*ok)(int), int arg)
{
    ask(title, text, ok_text, "Annulla", destructive, ok, arg);
}

/* ---- the "i" in a title: what used to be a line of help at the bottom of the page ---- */
static void info_cb(lv_event_t *e)
{
    if (s_dlg) return;
    s_dlg_news = false;
    lv_obj_t *bar = lv_obj_get_parent(lv_event_get_current_target(e));
    s_dlg = plain(lv_layer_top());
    lv_obj_set_size(s_dlg, LCD_H_RES, LCD_V_RES);
    lv_obj_add_flag(s_dlg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(s_dlg, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_dlg, LV_OPA_50, 0);
    lv_obj_t *c = plain(s_dlg);
    lv_obj_set_size(c, 216, LV_SIZE_CONTENT);
    lv_obj_center(c);
    lv_obj_add_style(c, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_radius(c, R_PANEL, 0);
    lv_obj_set_style_pad_all(c, 14, 0);
    lv_obj_set_style_pad_row(c, GAP, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *h = lbl(c, &lv_font_montserrat_18, &theme_st_text);
    lv_obj_set_width(h, LV_PCT(100));
    lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(h, lv_label_get_text(lv_obj_get_child(bar, 1)));
    lv_obj_t *m = lbl(c, &lv_font_montserrat_12, &theme_st_muted);
    lv_obj_set_width(m, LV_PCT(100));
    lv_label_set_long_mode(m, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(m, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(m, (const char *)lv_event_get_user_data(e));
    ov_button(c, B_MAIN, NULL, "Ok", BTN_H_SMALL, dlg_cancel_cb, NULL);
}

/* root: a page whose first child is its title bar; text: a string that stays valid */
static void info(lv_obj_t *root, const char *text)
{
    lv_obj_t *b = plain(lv_obj_get_child(root, 0));
    lv_obj_set_size(b, 26, 26);
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, theme_colors()->fg, 0);
    lv_obj_t *l = lbl(b, &lv_font_montserrat_14, &theme_st_text);
    lv_label_set_text(l, "i");
    lv_obj_center(l);
    lv_obj_add_event_cb(b, info_cb, LV_EVENT_CLICKED, (void *)text);
}

/* ---- rows ----------------------------------------------------------------------- */

typedef void (*idx_cb_t)(int idx);
typedef struct { idx_cb_t tap, del; } row_ud_t;
static row_ud_t s_ud[MAX_ROUTES + 2];
static int s_ud_n;

static void row_tap_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    row_ud_t *u = &s_ud[i / 1000];
    if (u->tap) u->tap(i % 1000);
}

static void row_del_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    row_ud_t *u = &s_ud[i / 1000];
    if (u->del) u->del(i % 1000);
}

/* a swiped row settles either closed or open (80 px of "Elimina") */
static void swipe_end_cb(lv_event_t *e)
{
    lv_obj_t *c = lv_event_get_target(e);
    lv_obj_scroll_to_x(c, lv_obj_get_scroll_x(c) > 40 ? 80 : 0, LV_ANIM_ON);
}

/* a card that slides left to show "Elimina" (only when del is set); returns the card, filled by the caller */
static lv_obj_t *swipe_row(lv_obj_t *list, int h, idx_cb_t tap, idx_cb_t del, int idx, lv_obj_t **scroller)
{
    int slot = s_ud_n < MAX_ROUTES + 2 ? s_ud_n++ : 0;
    s_ud[slot] = (row_ud_t){ tap, del };
    lv_obj_t *c = plain(list);
    lv_obj_set_size(c, LV_PCT(100), h);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
    lv_obj_t *card = plain(c);
    lv_obj_set_size(card, 220, h);
    lv_obj_set_flex_grow(card, 0);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_style(card, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, R_ROW, 0);
    lv_obj_set_style_pad_hor(card, PAD_H_S, 0);
    lv_obj_set_style_bg_color(card, theme_colors()->line, LV_STATE_PRESSED);
    flex_row(card, 10);
    lv_obj_add_event_cb(card, row_tap_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(slot * 1000 + idx));
    if (del) {
        lv_obj_add_flag(c, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(c, LV_DIR_HOR);
        lv_obj_set_scrollbar_mode(c, LV_SCROLLBAR_MODE_OFF);
        lv_obj_add_event_cb(c, swipe_end_cb, LV_EVENT_SCROLL_END, NULL);
        lv_obj_t *d = plain(c);
        lv_obj_set_size(d, 80, h);
        lv_obj_set_flex_grow(d, 0);
        lv_obj_add_flag(d, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(d, theme_status(TS_RED), 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(d, R_ROW, 0);
        lv_obj_set_flex_align(d, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_flex_flow(d, LV_FLEX_FLOW_ROW);
        lv_obj_t *t = lv_label_create(d);
        lv_obj_set_style_text_font(t, ui_font(&lv_font_montserrat_14), 0);
        lv_obj_set_style_text_color(t, lv_color_white(), 0);
        lv_label_set_text(t, "Elimina");
        lv_obj_add_event_cb(d, row_del_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(slot * 1000 + idx));
    }
    if (scroller) *scroller = c;
    return card;
}

/* the first deletable row slides open and shut once, to show it can be swiped */
static void hint_cb(lv_timer_t *t)
{
    lv_obj_t *row = lv_timer_get_user_data(t);
    lv_obj_scroll_to_x(row, s_hint_phase == 0 ? 60 : 0, LV_ANIM_ON);
    if (s_hint_phase) s_hint_row = NULL;   /* closing now by itself: from here the row is the user's */
    s_hint_phase ^= 1;
}

static void hint_start(lv_obj_t *row)
{
    hint_stop();
    s_hint_row = row;
    s_hint_phase = 0;
    s_hint = lv_timer_create(hint_cb, 600, row);
    lv_timer_set_repeat_count(s_hint, 2);
    lv_timer_set_auto_delete(s_hint, false);
}

/* two-line text block of a row card: title and an optional second line; returns the second line label */
static lv_obj_t *card_text(lv_obj_t *card, const char *title, const char *sub, lv_style_t *substyle)
{
    lv_obj_t *col = plain(card);
    lv_obj_set_size(col, 0, LV_SIZE_CONTENT);   /* width only from flex grow: long text is cut with ... */
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *t = lbl(col, &lv_font_montserrat_14, &theme_st_text);
    lv_obj_set_size(t, LV_PCT(100), lv_font_get_line_height(ui_font(&lv_font_montserrat_14)));   /* one line: dots need a fixed height */
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    lv_label_set_text(t, title);
    lv_obj_t *s = NULL;
    if (sub) {
        s = lbl(col, &lv_font_montserrat_12, substyle ? substyle : &theme_st_muted);
        lv_obj_set_size(s, LV_PCT(100), lv_font_get_line_height(ui_font(&lv_font_montserrat_12)));
        lv_label_set_long_mode(s, LV_LABEL_LONG_DOT);
        lv_label_set_text(s, sub);
    }
    return s;
}

static void remove_ext(char *s)
{
    char *d = strrchr(s, '.');
    if (d) *d = 0;
}

/* ---- sensors ----------------------------------------------------------------------- */

static lv_obj_t *s_sens_stat[CFG_MAX_SENSORS];

static const char *sens_type_name(uint8_t t)
{
    switch (t) {
    case ANT_DEV_HR: return "Fascia cardio";
    case ANT_DEV_SPD_CAD: return "Velocit\xC3\xA0 e cadenza";
    case ANT_DEV_CADENCE: return "Cadenza";
    case ANT_DEV_SPEED: return "Velocit\xC3\xA0";
    case ANT_DEV_POWER: return "Misuratore di potenza";
    case ANT_DEV_FE: return "Rullo";
    case ANT_DEV_SHIFTING: case ANT_DEV_DI2: return "Cambio elettronico";
    case ANT_DEV_LIGHT: return "Luce";
    case ANT_DEV_RADAR: return "Radar";
    default: return "Sensore";
    }
}

static void sens_name(const cfg_sensor_t *e, char *buf, size_t n)
{
    snprintf(buf, n, "%s", sens_type_name(e->dev_type));
}

static const char *sens_state(const cfg_sensor_t *e, bool *live)
{
    size_t nch;
    const ant_channel_t *ch = ant_channels(&nch);
    *live = false;
    for (size_t i = 0; i < nch; i++) {
        if (ch[i].dev_type != e->dev_type) continue;
        if (ant_live(e->dev_type, e->dev_type)) { *live = true; return e->dev_type == ANT_DEV_HR ? "Collegata" : "Collegato"; }
        return ch[i].state == ANT_ST_SEARCHING || ch[i].state == ANT_ST_TIMEOUT ? "Ricerca in corso..." : e->dev_type == ANT_DEV_HR ? "Non collegata" : "Non collegato";
    }
    return e->dev_type == ANT_DEV_HR ? "Non collegata" : "Non collegato";
}

bool ov_pages_sensor_lost(bool riding, char *out, unsigned n)
{
    static bool was[CFG_MAX_SENSORS];
    if (!riding) { memset(was, 0, sizeof was); return false; }
    bool lost = false;
    for (int i = 0; i < config_get()->nsensors && i < CFG_MAX_SENSORS; i++) {
        bool l;
        sens_state(&config_get()->sensors[i], &l);
        if (l) { was[i] = true; continue; }
        if (!was[i] || lost) continue;
        const char *nm = sens_type_name(config_get()->sensors[i].dev_type);
        bool fem = !strncmp(nm, "Fascia", 6) || !strncmp(nm, "Cadenza", 7) || !strncmp(nm, "Velocit", 7) || !strncmp(nm, "Luce", 4);
        snprintf(out, n, ov_tr(fem ? "%s scollegata" : "%s scollegato"), nm);
        lost = true;
    }
    return lost;
}

static int sensors_live(int *paired)
{
    int live = 0;
    *paired = config_get()->nsensors;
    for (int i = 0; i < config_get()->nsensors; i++) {
        bool l;
        sens_state(&config_get()->sensors[i], &l);
        live += l;
    }
    return live;
}

static void sensors_tick(void)
{
    for (int i = 0; i < config_get()->nsensors && i < CFG_MAX_SENSORS; i++) {
        bool live;
        const char *st = sens_state(&config_get()->sensors[i], &live);
        if (!s_sens_stat[i]) continue;
        if (strcmp(lv_label_get_text(s_sens_stat[i]), st)) lv_label_set_text(s_sens_stat[i], st);
        lv_obj_set_style_text_color(s_sens_stat[i], live ? theme_status(TS_GREEN) : theme_colors()->muted, 0);
    }
}

static void sens_del_ok(int i)
{
    if (i < config_get()->nsensors) {
        ant_forget(config_get()->sensors[i].dev_type);
        config_sensor_remove(i);
    }
    rebuild_top();
}

static void sens_del(int i)
{
    char name[40], msg[160];
    if (i >= config_get()->nsensors) return;
    sens_name(&config_get()->sensors[i], name, sizeof name);
    snprintf(msg, sizeof msg, "%s", name);
    confirm("Eliminare?", msg, "Elimina", true, sens_del_ok, i);
}

static void sens_detail_build(lv_obj_t *root, int idx);
static void sens_detail_tick(void);
static void sens_detail_async(void *u) { push(sens_detail_build, (int)(intptr_t)u, sens_detail_tick, NULL); }
static void sens_tap(int i) { lv_async_call(sens_detail_async, (void *)(intptr_t)i); }

static void sens_add_build(lv_obj_t *root, int arg);
static void sens_add_async(void *u) { (void)u; push(sens_add_build, 0, NULL, NULL); }
static void scan_btn_cb(lv_event_t *e) { (void)e; lv_async_call(sens_add_async, NULL); }

static void sensors_build(lv_obj_t *root, int arg)
{
    (void)arg;
    memset(s_sens_stat, 0, sizeof s_sens_stat);
    s_ud_n = 0;
    title_bar(root, "Sensori");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H - PIN_H);
    pinned_button(root, B_MAIN, &ov_icon_sens_17, "Aggiungi sensore", scan_btn_cb, NULL);
    lv_obj_t *first = NULL;
    for (int i = 0; i < config_get()->nsensors && i < CFG_MAX_SENSORS; i++) {
        char name[40];
        bool live;
        sens_name(&config_get()->sensors[i], name, sizeof name);
        const char *st = sens_state(&config_get()->sensors[i], &live);
        lv_obj_t *scr;
        lv_obj_t *card = swipe_row(list, ROW_H2, sens_tap, sens_del, i, &scr);
        img(card, &ov_icon_sens_17, theme_colors()->muted);
        s_sens_stat[i] = card_text(card, name, st, NULL);
        if (!first) first = scr;
    }
    sensors_tick();
    if (!config_get()->nsensors) {
        lv_obj_t *h = lbl(list, &lv_font_montserrat_12, &theme_st_muted);
        lv_obj_set_width(h, LV_PCT(100));
        lv_label_set_text(h, "Nessun sensore. Tocca \"Aggiungi sensore\" con il sensore acceso e vicino.");
    }
    if (first) hint_start(first);
}

void ov_pages_open_sensors(void) { push(sensors_build, 0, sensors_tick, NULL); }

/* scan */
static ant_scan_result_t s_scan_res[CFG_MAX_SENSORS];
static volatile int s_scan_n;
static volatile bool s_scan_done;
static int s_scan_shown = -1;
static bool s_scan_done_shown;
static lv_obj_t *s_scan_list, *s_scan_hdr;
static int s_scan_kind;   /* index into k_kinds: what the search keeps */

typedef struct { const char *label; uint8_t a, b; } kind_t;
static const kind_t k_kinds[] = {
    { "Cerca tutti i tipi", 0, 0 },
    { "Fascia cardio", ANT_DEV_HR, ANT_DEV_HR },
    { "Velocit\xC3\xA0 e cadenza", ANT_DEV_SPD_CAD, ANT_DEV_SPD_CAD },
    { "Solo velocit\xC3\xA0", ANT_DEV_SPEED, ANT_DEV_SPEED },
    { "Solo cadenza", ANT_DEV_CADENCE, ANT_DEV_CADENCE },
    { "Misuratore di potenza", ANT_DEV_POWER, ANT_DEV_POWER },
    { "Rullo", ANT_DEV_FE, ANT_DEV_FE },
    { "Cambio elettronico", ANT_DEV_SHIFTING, ANT_DEV_DI2 },
    { "Luce", ANT_DEV_LIGHT, ANT_DEV_LIGHT },
    { "Radar", ANT_DEV_RADAR, ANT_DEV_RADAR },
};
#define KINDS ((int)(sizeof k_kinds / sizeof *k_kinds))

static bool kind_has(int k, uint8_t type) { return !k || type == k_kinds[k].a || type == k_kinds[k].b; }

static void scan_cb(const ant_scan_result_t *r, bool end, void *ctx)
{
    (void)ctx;
    if (end) { s_scan_done = true; return; }
    if (!kind_has(s_scan_kind, r->dev_type)) return;
    for (int i = 0; i < s_scan_n; i++) {
        if (s_scan_res[i].dev_type == r->dev_type && s_scan_res[i].dev_num == r->dev_num) {
            s_scan_res[i].rssi = r->rssi;
            return;
        }
    }
    if (s_scan_n < CFG_MAX_SENSORS) s_scan_res[s_scan_n++] = *r;
}

static void scan_pick(int i)
{
    if (i < 0 || i >= s_scan_n) return;
    const ant_scan_result_t *r = &s_scan_res[i];
    ant_scan(0);
    s_scan_done = true;
    if (config_sensor_add(r->dev_type, r->dev_num, r->trans_type)) ant_connect(r->dev_type, r->dev_num, r->trans_type);
    lv_async_call(async_pop, NULL);   /* the search */
    lv_async_call(async_pop_rebuild, NULL);   /* the list of kinds, then show the new sensor */
}

static lv_obj_t *s_scan_again;   /* openvelo: the bar with "Cerca ancora", shown when a search found nothing */

static void scan_fill(void)
{
    char t[64];
    int n = s_scan_n;
    s_scan_shown = n;
    s_scan_done_shown = s_scan_done;
    snprintf(t, sizeof t, ov_tr("%s  %d trovati"), s_scan_done ? ov_tr("Ricerca finita:") : ov_tr("Ricerca in corso..."), n);
    lv_label_set_text(s_scan_hdr, t);
    lv_obj_clean(s_scan_list);
    s_ud_n = 0;
    bool none = s_scan_done && !n;
    if (none) lv_obj_remove_flag(s_scan_again, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_scan_again, LV_OBJ_FLAG_HIDDEN);
    if (none) {
        lv_label_set_text(s_scan_hdr, ov_tr("Nessun sensore trovato"));
        lv_obj_t *hint = lbl(s_scan_list, &lv_font_montserrat_14, &theme_st_text);
        lv_label_set_text(hint, ov_tr("Accendilo e tienilo vicino."));
    }
    for (int i = 0; i < n; i++) {
        char name[40], rssi[16];
        cfg_sensor_t e = { .dev_type = s_scan_res[i].dev_type, .dev_num = s_scan_res[i].dev_num };
        sens_name(&e, name, sizeof name);
        snprintf(rssi, sizeof rssi, "%d dBm", s_scan_res[i].rssi);
        lv_obj_t *card = swipe_row(s_scan_list, ROW_H, scan_pick, NULL, i, NULL);
        img(card, &ov_icon_sens_17, theme_colors()->muted);
        card_text(card, name, rssi, NULL);
    }
}

static void scan_tick(void)
{
    if (s_scan_n != s_scan_shown || s_scan_done != s_scan_done_shown) scan_fill();
}

static void scan_close(void)
{
    if (!s_scan_done) ant_scan(0);
}

static void scan_start(void)
{
    s_scan_n = 0;
    s_scan_shown = -1;
    s_scan_done = false;
    ant_scan(30);
    scan_fill();
}
static void scan_again_cb(lv_event_t *e) { (void)e; scan_start(); }

static void scan_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, s_scan_kind ? k_kinds[s_scan_kind].label : "Cerca sensori");
    lv_obj_t *area = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    s_scan_hdr = lbl(area, &lv_font_montserrat_12, &theme_st_muted);
    s_scan_list = plain(area);
    lv_obj_set_size(s_scan_list, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_scan_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_scan_list, GAP, 0);
    s_scan_again = lv_obj_get_parent(pinned_button(root, B_MAIN, NULL, "Cerca ancora", scan_again_cb, NULL));
    ant_set_scan_cb(scan_cb, NULL);
    scan_start();
}

static void scan_open_async(void *u)
{
    s_scan_kind = (int)(intptr_t)u;
    push(scan_build, 0, scan_tick, scan_close);
}

/* "Add sensor": one row per kind of sensor, each starts a search for that kind */
static void kind_tap(int i) { lv_async_call(scan_open_async, (void *)(intptr_t)i); }

static void sens_add_build(lv_obj_t *root, int arg)
{
    (void)arg;
    s_ud_n = 0;
    title_bar(root, "Aggiungi sensore");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    for (int i = 0; i < KINDS; i++) {
        lv_obj_t *card = swipe_row(list, ROW_H, kind_tap, NULL, i, NULL);
        img(card, &ov_icon_sens_17, i ? theme_colors()->muted : theme_colors()->accent);
        lv_obj_t *l = lbl(card, &lv_font_montserrat_14, &theme_st_text);
        lv_label_set_text(l, k_kinds[i].label);
        lv_obj_set_flex_grow(l, 1);
        img(card, &ov_icon_chev_17, theme_colors()->muted);
    }
}

/* sensor detail: what it is, how it is doing and a way to forget it */
static int s_det_idx;

static lv_obj_t *det_row(lv_obj_t *list, const char *k, const char *v, bool good)
{
    lv_obj_t *r = plain(list);
    lv_obj_set_size(r, LV_PCT(100), ROW_COMPACT_H);
    lv_obj_add_style(r, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(r, R_ROW, 0);
    lv_obj_set_style_pad_hor(r, PAD_H, 0);
    flex_row(r, 8);
    lv_obj_t *a = lbl(r, &lv_font_montserrat_14, &theme_st_muted);
    lv_label_set_text(a, k);
    lv_obj_set_flex_grow(a, 1);
    lv_obj_t *b = lbl(r, &lv_font_montserrat_14, &theme_st_text);
    lv_label_set_text(b, v);
    if (good) lv_obj_set_style_text_color(b, theme_status(TS_GREEN), 0);
    return b;
}

static void det_ok(int i)
{
    if (i < config_get()->nsensors) {
        ant_forget(config_get()->sensors[i].dev_type);
        config_sensor_remove(i);
    }
    pop();           /* the detail */
    rebuild_top();   /* the list under it */
}

static void det_forget_async(void *u)
{
    (void)u;
    char name[40], msg[160];
    sens_name(&config_get()->sensors[s_det_idx], name, sizeof name);
    snprintf(msg, sizeof msg, ov_tr("\"%s\" non sar\xC3\xA0 pi\xC3\xB9 collegato. Si pu\xC3\xB2 cercare di nuovo."), name);
    confirm("Dimenticare il sensore?", msg, "Dimentica", true, det_ok, s_det_idx);
}
static void det_forget_cb(lv_event_t *e) { (void)e; lv_async_call(det_forget_async, NULL); }

/* zero offset of the power meter */
static lv_obj_t *val_row(lv_obj_t *list, const char *title, const char *sub, const char *value, lv_event_cb_t cb, void *ud);
static lv_obj_t *s_cal_text;
static ov_calib_state_t s_cal_shown;

static void calib_start_cb(lv_event_t *e)
{
    (void)e;
    if (ov_calib_state() == OV_CALIB_WAIT) return;
    if (!ant_live(ANT_DEV_POWER, ANT_DEV_POWER)) {
        ui_toast_icon(UI_TOAST_INFO, "Sensore non collegato: gira i pedali");
        return;
    }
    ov_calib_start(lv_tick_get());   /* before sending: the answer may be quick */
    s_cal_shown = OV_CALIB_WAIT;
    ant_power_zero();
    lv_label_set_text(s_cal_text, "Calibrazione in corso...");
}

static void calib_tick(void)
{
    if (ov_calib_resend(lv_tick_get())) ant_power_zero();
    ov_calib_state_t st = ov_calib_state();
    if (st == s_cal_shown) return;
    s_cal_shown = st;
    if (st < OV_CALIB_OK) return;
    lv_label_set_text(s_cal_text, "");
    char t[64];
    if (st == OV_CALIB_OK) snprintf(t, sizeof t, ov_tr("Valore di zero: %d. Il sensore \xC3\xA8 pronto."), ov_calib_offset());
    else snprintf(t, sizeof t, "%s", st == OV_CALIB_FAIL ? "Il sensore l'ha rifiutata. Ferma i pedali e riprova."
                  : "Il sensore non risponde. Riprova.");
    confirm(st == OV_CALIB_OK ? "Calibrazione riuscita" : "Calibrazione fallita", t, "Ok", false, NULL, 0);
}

static void calib_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Calibra potenza");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    ov_button(list, B_MAIN, &ov_icon_sens_17, "Calibra", BTN_H_MAIN, calib_start_cb, NULL);
    static const char *const k_steps[] = { "1.  Ferma i pedali", "2.  Non appoggiare i piedi", "3.  Tocca Calibra" };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *l = lbl(list, &lv_font_montserrat_14, &theme_st_text);
        lv_label_set_text(l, k_steps[i]);
    }
    s_cal_text = lbl(list, &lv_font_montserrat_14, &theme_st_muted);
    lv_obj_set_width(s_cal_text, LV_PCT(100));
    lv_label_set_text(s_cal_text, "");
}
static void calib_async(void *u) { (void)u; push(calib_build, 0, calib_tick, NULL); }
static void calib_cb(lv_event_t *e) { (void)e; lv_async_call(calib_async, NULL); }

/* live values of the sensor (what it measures now) and the age of its last data; "-" when it is not connected */
static lv_obj_t *s_dv[3];   /* first value, second value, last data */

static void det_values(const cfg_sensor_t *e, const char **k1, const char **k2)
{
    *k1 = *k2 = NULL;
    switch (e->dev_type) {
    case ANT_DEV_HR: *k1 = "FC"; break;
    case ANT_DEV_SPD_CAD: *k1 = "Cadenza"; *k2 = "Velocit\xC3\xA0"; break;
    case ANT_DEV_CADENCE: *k1 = "Cadenza"; break;
    case ANT_DEV_SPEED: *k1 = "Velocit\xC3\xA0"; break;
    case ANT_DEV_POWER: *k1 = "Potenza"; *k2 = "Cadenza"; break;
    default: break;
    }
}

/* ant.c keeps one cadence and one speed value for every sensor that gives them (121, 122 / 121, 123): when another
 * paired sensor of that kind is live too, the value may come from it, so this page does not show it. */
static bool det_shared(const cfg_sensor_t *e, bool cadence)
{
    for (int i = 0; i < config_get()->nsensors && i < CFG_MAX_SENSORS; i++) {
        const cfg_sensor_t *o = &config_get()->sensors[i];
        uint8_t t = o->dev_type;
        if (t == e->dev_type) continue;
        if (t != ANT_DEV_SPD_CAD && t != (cadence ? ANT_DEV_CADENCE : ANT_DEV_SPEED)) continue;
        bool l;
        sens_state(o, &l);
        if (l) return true;
    }
    return false;
}

static void sens_detail_tick(void)
{
    if (s_det_idx >= config_get()->nsensors) return;
    const cfg_sensor_t *e = &config_get()->sensors[s_det_idx];
    bool live;
    sens_state(e, &live);
    char a[24] = "-", b[24] = "-", t[32] = "-";
    if (live) {
        ant_sensors_t v;
        ant_get(&v);
        bool cs = det_shared(e, true), ss = det_shared(e, false);
        switch (e->dev_type) {
        case ANT_DEV_HR: snprintf(a, sizeof a, "%u bpm", v.hr_bpm); break;
        case ANT_DEV_SPD_CAD:
            if (!cs) snprintf(a, sizeof a, "%.0f rpm", (double)v.cadence_rpm);
            if (!ss) snprintf(b, sizeof b, "%.1f km/h", (double)v.speed_kmh);
            break;
        case ANT_DEV_CADENCE: if (!cs) snprintf(a, sizeof a, "%.0f rpm", (double)v.cadence_rpm); break;
        case ANT_DEV_SPEED: if (!ss) snprintf(a, sizeof a, "%.1f km/h", (double)v.speed_kmh); break;
        case ANT_DEV_POWER: snprintf(a, sizeof a, "%u W", v.power_w); snprintf(b, sizeof b, "%u rpm", v.power_cadence); break;
        default: break;
        }
    }
    size_t nch;
    const ant_channel_t *ch = ant_channels(&nch);
    for (size_t i = 0; i < nch; i++) {
        if (ch[i].dev_type != e->dev_type || !ch[i].pages) continue;
        uint32_t age = (uint32_t)(esp_timer_get_time() / 1000 - ch[i].last_rx_ms) / 1000;
        if (age < 60) snprintf(t, sizeof t, ov_tr("%u s fa"), (unsigned)age);
        else snprintf(t, sizeof t, ov_tr("%u min fa"), (unsigned)(age / 60));
        break;
    }
    if (s_dv[0]) (lv_label_set_text)(s_dv[0], a);
    if (s_dv[1]) (lv_label_set_text)(s_dv[1], b);
    if (s_dv[2]) (lv_label_set_text)(s_dv[2], t);
}

static void sens_detail_build(lv_obj_t *root, int idx)
{
    if (idx >= config_get()->nsensors) { lv_async_call(async_pop, NULL); return; }
    s_det_idx = idx;
    s_dv[0] = s_dv[1] = s_dv[2] = NULL;
    const cfg_sensor_t *e = &config_get()->sensors[idx];
    char name[40], v[40];
    sens_name(e, name, sizeof name);
    title_bar(root, name);
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    bool live;
    const char *st = sens_state(e, &live);
    det_row(list, "Stato", st, live);
    const char *k1, *k2;
    det_values(e, &k1, &k2);
    if (k1) s_dv[0] = det_row(list, k1, "-", false);
    if (k2) s_dv[1] = det_row(list, k2, "-", false);
    s_dv[2] = det_row(list, "Ultimo dato", "-", false);
    sens_detail_tick();
    snprintf(v, sizeof v, "%u-%u", e->dev_num, e->trans_type);
    det_row(list, "ID", v, false);
    det_row(list, "Protocollo", "ANT+", false);
    size_t nch;
    const ant_channel_t *ch = ant_channels(&nch);
    for (size_t i = 0; i < nch; i++) {
        if (ch[i].dev_type != e->dev_type) continue;
        if (live) {
            snprintf(v, sizeof v, "%lu", (unsigned long)ch[i].pages);
            det_row(list, "Dati ricevuti", v, false);
        }
        break;
    }
    if (e->dev_type == ANT_DEV_SHIFTING || e->dev_type == ANT_DEV_DI2) det_row(list, "Batteria", tr(shifting_batt_text()), false);
    if (e->dev_type == ANT_DEV_POWER) val_row(list, "Calibra potenza", NULL, "", calib_cb, NULL);
    lv_obj_t *f = end_button(list, B_SOFT, &ov_icon_trash_22, "Dimentica", det_forget_cb, NULL);
    lv_obj_set_style_text_color(lv_obj_get_child(f, 1), theme_status(TS_RED), 0);
    lv_obj_set_style_image_recolor(lv_obj_get_child(f, 0), theme_status(TS_RED), 0);
}

/* ---- routes ------------------------------------------------------------------------ */

static char s_routes[MAX_ROUTES][ROUTE_NAME_MAX];
static int s_nroutes;

/* a .gpx file is named without its extension, an original route by the name written inside */
static void route_label(const char *id, char *out, size_t n)
{
    route_title(id, out, n);
    if (!ov_vroute_is(id)) remove_ext(out);
}

static void load_route(const char *name, bool reverse)
{
    app_cfg_t *c = config_get();
    if (name && *name) {
        strncpy(c->route, name, sizeof c->route - 1);
        c->route[sizeof c->route - 1] = 0;
        c->route_reverse = reverse;
        config_save();
        if (route_load(c->route, reverse) != ESP_OK) { c->route[0] = 0; config_save(); }
    } else {
        c->route[0] = 0;
        config_save();
        route_clear();
    }
}

static bool remove_ours(const char *dir, const char *name)
{
    char p[ROUTE_PATH_MAX + 16];
    if (!ov_store_ready() || !name[0] || strchr(name, '/') || strstr(name, "..")) return false;
    snprintf(p, sizeof p, "%s/%s", dir, name);
    return remove(p) == 0;
}

static void route_del_ok(int i)
{
    if (i >= s_nroutes) return;
    if (remove_ours(ROUTE_DIR, s_routes[i])) {
        if (!strcmp(config_get()->route, s_routes[i])) load_route(NULL, false);
    }
    rebuild_top();
}

static void route_del(int i)
{
    char msg[160], name[ROUTE_NAME_MAX];
    if (i >= s_nroutes) return;
    snprintf(name, sizeof name, "%s", s_routes[i]);
    remove_ext(name);
    snprintf(msg, sizeof msg, "%s", name);
    confirm("Eliminare?", msg, "Elimina", true, route_del_ok, i);
}

static void route_detail_build(lv_obj_t *root, int idx);
static void route_choose_build(lv_obj_t *root, int idx);
static void routes_build(lv_obj_t *root, int mode);

static void snap_close(void);
static void route_open_detail_async(void *u) { push(route_detail_build, (int)(intptr_t)u, NULL, snap_close); }

static void route_tap_browse(int i) { lv_async_call(route_open_detail_async, (void *)(intptr_t)i); }

static void route_none_async(void *u) { (void)u; load_route(NULL, false); pop(); }
static void route_tap_none(int i) { (void)i; lv_async_call(route_none_async, NULL); }

/* receiving from the phone: its own network, a QR to join, then a web page for routes, names and Wi-Fi ---------- */
static lv_obj_t *s_rx_qr, *s_rx_text, *s_rx_steps;
static bool s_rx_qr_set, s_rx_done, s_rx_bad;   /* bad: the last route sent alone cannot be read */
static uint8_t s_rx_sends;   /* sends of the phone already dealt with */
static char s_rx_loaded[40];
static void receive_done_async(void *u);

/* the route that arrived becomes the chosen one; if it cannot be read the one chosen before stays */
static bool use_received(const char *name)
{
    app_cfg_t *c = config_get();
    if (route_load(name, false) != ESP_OK) {
        route_load(c->route, c->route_reverse);
        return false;
    }
    snprintf(c->route, sizeof c->route, "%s", name);
    c->route_reverse = false;
    config_save();
    return true;
}

static void receive_tick(void)
{
    if (!s_rx_qr || !s_rx_text || !s_rx_steps) return;
    ov_upload_info_t info;
    ov_upload_info(&info);
    if (s_rx_done) {   /* a tick after the last file: the phone has had its answer when the network goes */
        s_rx_done = false;
        lv_async_call(receive_done_async, (void *)(intptr_t)(info.of == 1));
    }
    if (info.ready && !s_rx_qr_set) {
        char join[80];   /* the phone camera joins the network from this code */
        snprintf(join, sizeof join, "WIFI:T:WPA;S:%s;P:%s;;", info.ssid, info.password);
        lv_qrcode_update(s_rx_qr, join, strlen(join));
        lv_obj_remove_flag(s_rx_qr, LV_OBJ_FLAG_HIDDEN);
        s_rx_qr_set = true;
    }
    if (info.received[0] && strcmp(info.received, s_rx_loaded) != 0) {
        snprintf(s_rx_loaded, sizeof s_rx_loaded, "%s", info.received);
        s_fresh_below = true;
    }
    if (info.sends != s_rx_sends) {   /* a route sent alone becomes the active one; during a ride the rider decides */
        s_rx_sends = info.sends;
        s_rx_bad = false;
        if (ride_mode() != RIDE_IDLE) s_rx_done = true;
        else if (info.of == 1) s_rx_bad = !use_received(info.received);
    }
    if (s_rx_bad && !strcmp(info.message, "Percorso ricevuto"))   /* until there is other news */
        snprintf(info.message, sizeof info.message, "File salvato, ma non leggibile");
    lv_label_set_text_fmt(s_rx_steps, ov_tr("1. Collega il telefono alla rete\n\xC2\xAB%s\xC2\xBB\n2. Inquadra il codice"), info.ssid);
    char last[28] = "";   /* one line: there is no room for a fifth */
    if (s_rx_loaded[0]) snprintf(last, sizeof last, "\n%.23s%s", s_rx_loaded, strlen(s_rx_loaded) > 23 ? "..." : "");
    lv_label_set_text_fmt(s_rx_text, ov_tr("Password: %s\npoi apri %s\n%s%s"), info.password,
                          OV_UPLOAD_URL, ov_tr(info.message), last);
}

/* Wi-Fi switch (Settings > Connections): off = the functions that need the radio do not start, the rider is told why */
static bool wifi_gate(void)
{
    if (config_get()->wifi_on) return true;
    ui_toast_icon(UI_TOAST_INFO, "Wi-Fi spento. Accendilo in Connessioni.");
    return false;
}

static void receive_close(void)
{
    ov_upload_stop();
    s_rx_qr = s_rx_text = s_rx_steps = NULL;
}

static void receive_build(lv_obj_t *root, int arg)   /* arg 1: opened to download rides */
{
    title_bar(root, arg ? "Corse sul telefono" : "Ricevi percorso");
    s_rx_loaded[0] = 0;
    s_rx_qr_set = false;
    s_rx_qr = lv_qrcode_create(root);
    lv_qrcode_set_size(s_rx_qr, 130);
    lv_obj_set_style_border_color(s_rx_qr, lv_color_white(), 0);
    lv_obj_set_style_border_width(s_rx_qr, 5, 0);
    lv_obj_set_pos(s_rx_qr, (LCD_H_RES - 140) / 2, TITLE_H + 47);
    s_rx_steps = lbl(root, &lv_font_montserrat_12, &theme_st_muted);
    lv_obj_set_pos(s_rx_steps, 10, TITLE_H + 2);
    lv_obj_set_width(s_rx_steps, LCD_H_RES - 20);
    lv_obj_set_style_text_align(s_rx_steps, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_flag(s_rx_qr, LV_OBJ_FLAG_HIDDEN);
    s_rx_text = lbl(root, &lv_font_montserrat_14, &theme_st_text);
    lv_obj_set_pos(s_rx_text, 10, TITLE_H + 187);
    lv_obj_set_width(s_rx_text, LCD_H_RES - 20);
    lv_label_set_long_mode(s_rx_text, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_rx_text, LV_TEXT_ALIGN_CENTER, 0);
    ov_upload_start();
    ov_upload_info_t info;
    ov_upload_info(&info);
    s_rx_sends = info.sends;   /* left from the visit before, if its network is still closing */
    s_rx_done = s_rx_bad = false;
    receive_tick();
}

static void receive_async(void *u) { if (!wifi_gate()) return; push(receive_build, (int)(intptr_t)u, receive_tick, receive_close); }
static void receive_cb(lv_event_t *e) { lv_async_call(receive_async, lv_event_get_user_data(e)); }

/* received during a ride: back to the list, and with one route alone on to its page, where "Applica" is */
static void receive_done_async(void *u)
{
    if (s_depth < 2 || s_st[s_depth - 1].build != receive_build || s_st[s_depth - 2].build != routes_build) return;
    pop();
    s_fresh_below = false;
    rebuild_top();
    for (int i = 0; u && i < s_nroutes; i++)
        if (!strcmp(s_routes[i], s_rx_loaded)) { route_open_detail_async((void *)(intptr_t)i); break; }
}

static int s_routes_mode;   /* of the list below the route page (see routes_build): says what the button of that page does */

/* length and climb of each route for the list: read one file at a time in the background and remembered by name */
#define SPARK_N 24
typedef struct {
    char name[ROUTE_NAME_MAX];
    float len_m, climb_m;
    bool has_ele, done;
    uint8_t nspark;
    lv_point_precise_t spark[SPARK_N];   /* elevation profile, 60 x 18 */
} rstat_t;
static rstat_t s_rstat[MAX_ROUTES];
static lv_obj_t *s_rsub[MAX_ROUTES];
static lv_timer_t *s_rtimer;

static rstat_t *rstat_find(const char *name)
{
    for (int i = 0; i < MAX_ROUTES; i++)
        if (s_rstat[i].name[0] && !strcmp(s_rstat[i].name, name)) return &s_rstat[i];
    return NULL;
}

static void rstat_text(const rstat_t *r, char *t, size_t n)
{
    if (!r->len_m) { snprintf(t, n, "Non leggibile"); return; }
    char far[16], up[16];
    units_far(far, sizeof far, r->len_m, 1);
    units_near(up, sizeof up, r->climb_m);
    if (r->has_ele) snprintf(t, n, "%s  \xC2\xB7  +%s", far, up);
    else snprintf(t, n, "%s", far);
}

static void spark_from(rstat_t *r, const route_info_t *info)
{
    int32_t lo = INT32_MAX, hi = INT32_MIN;
    size_t n = info->n < SPARK_N ? info->n : SPARK_N;
    for (size_t i = 0; i < n; i++) {
        if (info->ele[i] == INT32_MIN) continue;
        if (info->ele[i] < lo) lo = info->ele[i];
        if (info->ele[i] > hi) hi = info->ele[i];
    }
    if (hi < lo || n < 2) return;
    int32_t range = hi - lo > 3000 ? hi - lo : 3000;   /* under 30 m a route looks flat */
    for (size_t i = 0; i < n; i++) {
        if (info->ele[i] == INT32_MIN) continue;
        r->spark[r->nspark].x = (int32_t)(i * 60 / (n - 1));
        r->spark[r->nspark].y = 18 - (int32_t)((int64_t)(info->ele[i] - lo) * 18 / range);
        r->nspark++;
    }
}

static void spark_add(lv_obj_t *card, const rstat_t *r)
{
    if (r->nspark < 2) return;
    lv_obj_t *l = lv_line_create(card);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_line_set_points(l, r->spark, r->nspark);
    lv_obj_set_style_line_width(l, 2, 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    lv_obj_set_style_line_color(l, theme_colors()->accent, 0);
}

/* Keeps the summary of `name` (info NULL: the file could not be read) and shows it on its row, if the row is on screen. */
static void rstat_store(const char *name, const route_info_t *info)
{
    rstat_t *slot = NULL;
    for (int k = 0; k < MAX_ROUTES && !slot; k++) if (!s_rstat[k].name[0]) slot = &s_rstat[k];
    if (!slot) slot = &s_rstat[0];   /* cache full: reuse */
    memset(slot, 0, sizeof *slot);
    if (info) {
        slot->len_m = info->len_m;
        slot->climb_m = info->climb_m;
        slot->has_ele = info->has_ele;
        if (info->has_ele) spark_from(slot, info);
    }
    strncpy(slot->name, name, sizeof slot->name - 1);
    slot->done = true;
    char txt[40];
    rstat_text(slot, txt, sizeof txt);
    for (int i = 0; i < s_nroutes; i++) {
        if (!s_rsub[i] || strcmp(s_routes[i], name)) continue;
        lv_label_set_text(s_rsub[i], txt);
        spark_add(lv_obj_get_parent(lv_obj_get_parent(s_rsub[i])), slot);
    }
}

/* A long GPX file is read a slice per tick, so the interface keeps moving; a FIT file or a failed start is read whole. */
#define SCAN_SLICE_BYTES (16 * 1024)
#define SCAN_SLICE_MS 30
static route_scan_t *s_rscan;
static char s_rscan_name[ROUTE_NAME_MAX];

static void rstat_tick(lv_timer_t *t)
{
    route_info_t info;
    if (s_rscan) {
        int r = route_scan_step(s_rscan, SCAN_SLICE_BYTES, &info);
        if (r == ROUTE_SCAN_MORE) return;
        s_rscan = NULL;                       /* done or failed: the scan is released; the next file follows at the same pace */
        rstat_store(s_rscan_name, r == ESP_OK ? &info : NULL);
        if (r == ESP_OK) route_info_free(&info);
        return;
    }
    for (int i = 0; i < s_nroutes; i++) {
        if (!s_rsub[i] || rstat_find(s_routes[i])) continue;
        strncpy(s_rscan_name, s_routes[i], sizeof s_rscan_name - 1);
        s_rscan_name[sizeof s_rscan_name - 1] = 0;
        if ((s_rscan = route_scan_begin(s_rscan_name, SPARK_N)) != NULL) {
            lv_timer_set_period(t, SCAN_SLICE_MS);
            return;
        }
        lv_timer_set_period(t, 120);          /* a whole-file read: leave the interface time between files */
        bool ok = route_scan(s_rscan_name, SPARK_N, &info) == ESP_OK;
        rstat_store(s_rscan_name, ok ? &info : NULL);
        if (ok) route_info_free(&info);
        return;   /* one file per tick */
    }
    lv_timer_pause(s_rtimer);
}

static void ride_when(const history_entry_t *e, char *out, size_t n);

static void routes_close(void)
{
    if (s_rscan) { route_scan_cancel(s_rscan); s_rscan = NULL; }
    if (s_rtimer) { lv_timer_delete(s_rtimer); s_rtimer = NULL; }
    memset(s_rsub, 0, sizeof s_rsub);
}

static void routes_build(lv_obj_t *root, int mode)   /* 0 browse, 1 choose for a new ride, 2 change during a ride */
{
    int select = mode == 1;
    s_routes_mode = mode;
    s_ud_n = 0;
    routes_close();
    title_bar(root, mode ? "Scegli percorso" : "Percorsi");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H - (select ? 0 : PIN_H));
    int total;
    s_nroutes = route_list(s_routes, MAX_ROUTES, &total);
    if (route_loaded() && config_get()->route[0]) {   /* the route in use is always listed: a ride (Storico > Usa percorso) is not
                                                       * among the files, an old route may be past the limit */
        bool there = false;
        for (int i = 0; i < s_nroutes && !there; i++) there = !strcmp(s_routes[i], config_get()->route);
        if (!there) {
            if (strchr(config_get()->route, '/') && !ov_vroute_is(config_get()->route)) total++;   /* one more than the files */
            if (s_nroutes == MAX_ROUTES) s_nroutes--;   /* the oldest makes room */
            for (int i = s_nroutes; i > 0; i--) memcpy(s_routes[i], s_routes[i - 1], sizeof s_routes[0]);
            snprintf(s_routes[0], sizeof s_routes[0], "%s", config_get()->route);
            s_nroutes++;
        }
    }
    if (!select) pinned_button(root, B_MAIN, &ov_icon_phone_22, "Ricevi dal telefono", receive_cb, NULL);
    else {
        lv_obj_t *card = swipe_row(list, ROW_H, route_tap_none, NULL, 0, NULL);
        card_text(card, "Nessun percorso", NULL, NULL);
    }
    if (s_nroutes) {
        lv_obj_t *cnt = lbl(list, &lv_font_montserrat_12, &theme_st_muted);
        if (total > s_nroutes) lv_label_set_text_fmt(cnt, ov_tr("%d di %d percorsi"), s_nroutes, total);   /* the oldest do not fit */
        else lv_label_set_text_fmt(cnt, s_nroutes == 1 ? ov_tr("%d percorso") : ov_tr("%d percorsi"), s_nroutes);
    }
    lv_obj_t *first = NULL;
    for (int i = 0; i < s_nroutes; i++) {
        char name[ROUTE_NAME_MAX];
        route_label(s_routes[i], name, sizeof name);
        bool vendor = ov_vroute_is(s_routes[i]);   /* read only: no "Elimina" */
        if (!vendor && strchr(s_routes[i], '/')) {   /* a ride of the history: named by its day */
            history_entry_t e = { .vendor = true };
            const char *base = strrchr(s_routes[i], '/') + 1;
            e.start_unix = (uint32_t)strtoul(base, NULL, 10);
            snprintf(e.name, sizeof e.name, "%.39s", s_routes[i]);
            ride_when(&e, name, sizeof name);
        }
        bool cur = route_loaded() && !strcmp(s_routes[i], config_get()->route);
        lv_obj_t *scr;
        lv_obj_t *card = swipe_row(list, ROW_H2, route_tap_browse, mode == 0 && !vendor ? route_del : NULL, i, &scr);
        rstat_t *rs = rstat_find(s_routes[i]);
        char txt[40];
        if (rs) rstat_text(rs, txt, sizeof txt);
        s_rsub[i] = card_text(card, name, rs ? txt : "...", NULL);
        if (rs) spark_add(card, rs);
        if (cur) {
            lv_obj_set_style_border_width(card, 2, 0);
            lv_obj_set_style_border_color(card, theme_colors()->accent, 0);
        }
        if (!first && mode == 0 && !vendor) first = scr;
    }
    if (!s_nroutes) {
        lv_obj_t *h = lbl(list, &lv_font_montserrat_12, &theme_st_muted);
        lv_obj_set_width(h, LV_PCT(100));
        lv_label_set_text(h, "Nessun percorso. Usa \"Ricevi dal telefono\" o copia i file .gpx in openvelo/routes.");
    }
    if (first) hint_start(first);
    s_rtimer = lv_timer_create(rstat_tick, 120, NULL);
}

void ov_pages_open_routes(void) { push(routes_build, 0, NULL, routes_close); }

/* ---- the elevation chart under the map (detail of a route or of a ride) ---- */
#define ELEV_COLS 100                  /* 2 px each */
#define ELEV_TOP  20                   /* above the highest point: its label */
#define ELEV_H    62                   /* of the drawing */
#define ELEV_FOOT 20                   /* the distances */
#define ELEV_BASE 4                    /* colour under the lowest point */
#define ELEV_FLAT_CM 10000             /* the height stands for 100 m at least: a flat route looks flat */
typedef struct {
    lv_obj_t *hi, *lo;                 /* labels of the highest and of the lowest point */
    bool rev;
    float col_m, lo_m;
    int32_t ele[ELEV_COLS + 1];
    uint8_t band[ELEV_COLS];           /* colour of the gradient, or OV_ELEV_PLAIN */
    int16_t y[ELEV_COLS + 1];          /* the line, from the top of the drawing */
} elev_t;
static lv_obj_t *s_elev;               /* of the open route page, for "Percorri al contrario" */

/* the colours first, one pixel at a time so that steep stretches have no steps, then the line over their edge */
static void elev_draw_cb(lv_event_t *e)
{
    const elev_t *p = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target(e), &a);
    const uint32_t *grade = (theme_current() == THEME_LIGHT ? &ov_palette_day : &ov_palette_night)->grade;
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    for (int i = 0; i < ELEV_COLS; i++) {
        dsc.bg_color = p->band[i] == OV_ELEV_PLAIN ? theme_colors()->line : lv_color_hex(grade[p->band[i]]);
        for (int k = 0; k < 2; k++) {
            int32_t x = a.x1 + 2 * i + k;
            lv_area_t col = { x, a.y1 + (k ? (p->y[i] + p->y[i + 1]) / 2 : p->y[i]), x, a.y2 };
            lv_draw_rect(layer, &dsc, &col);
        }
    }
    lv_draw_line_dsc_t ln;
    lv_draw_line_dsc_init(&ln);
    ln.color = theme_colors()->fg;
    ln.width = 2;
    ln.round_start = ln.round_end = 1;
    for (int i = 0; i < ELEV_COLS; i++) {
        ln.p1.x = a.x1 + 2 * i;
        ln.p1.y = a.y1 + p->y[i];
        ln.p2.x = a.x1 + 2 * i + 2;
        ln.p2.y = a.y1 + p->y[i + 1];
        lv_draw_line(layer, &ln);
    }
}

static void elev_free_cb(lv_event_t *e) { lv_free(lv_event_get_user_data(e)); }

static void elev_text(char *t, size_t n, float m)
{
    snprintf(t, n, "%.0f %s", rint(units_conv("m", m)) + 0.0, tr(units_label("m")));   /* + 0.0: -0.3 is "0", not "-0" */
}

/* Colours, line and labels from the elevations. The highest point has its label above it. The lowest too where the ground
 * around is level enough to tell which point it is; else it goes to the top, on the side away from the other, as "min". */
static void elev_place(elev_t *p)
{
    int32_t lo = p->ele[0], hi = lo;
    int at_lo = 0, at_hi = 0;
    for (int i = 1; i <= ELEV_COLS; i++) {
        if (p->ele[i] < lo) { lo = p->ele[i]; at_lo = i; }
        if (p->ele[i] > hi) { hi = p->ele[i]; at_hi = i; }
    }
    int32_t span = hi - lo > ELEV_FLAT_CM ? hi - lo : ELEV_FLAT_CM;
    for (int i = 0; i <= ELEV_COLS; i++)
        p->y[i] = (int16_t)(ELEV_H - 1 - ELEV_BASE - (int64_t)(p->ele[i] - lo) * (ELEV_H - 2 - ELEV_BASE) / span);
    ov_elev_bands(p->ele, ELEV_COLS, p->col_m, p->band, ov_grade_band);

    char v[24], t[40];
    elev_text(v, sizeof v, p->lo_m);
    lv_label_set_text(p->lo, v);
    lv_obj_update_layout(p->hi);
    int32_t left = PAD_H_S, wide = 2 * ELEV_COLS, h = lv_obj_get_height(p->hi), w = lv_obj_get_width(p->hi);
    int32_t hx = LV_CLAMP(0, 2 * at_hi - w / 2, wide - w), hy = ELEV_TOP + p->y[at_hi] - 2 - h;
    lv_obj_set_pos(p->hi, left + hx, hy);

    int32_t lw = lv_obj_get_width(p->lo), lx = 0, top = -1;
    for (int32_t x = LV_MAX(0, 2 * at_lo - lw); x <= LV_MIN(2 * at_lo, wide - lw); x += 2) {   /* over the point, where the ground is lowest */
        int32_t y = p->y[at_lo];
        for (int i = x / 2; i <= ELEV_COLS && 2 * i <= x + lw; i++) y = LV_MIN(y, p->y[i]);
        if (y > top) { top = y; lx = x; }
    }
    int32_t ly = ELEV_TOP + top - 2 - h;
    bool meet = lx < hx + w + GAP_XS && hx < lx + lw + GAP_XS && ly < hy + h && hy < ly + h;
    if (p->y[at_lo] - top > 10 || meet) {
        snprintf(t, sizeof t, ov_tr("min %s"), v);
        lv_label_set_text(p->lo, t);
        lv_obj_update_layout(p->lo);
        lx = at_hi > ELEV_COLS / 2 ? 0 : wide - lv_obj_get_width(p->lo);
        ly = ELEV_TOP - 2 - h;
    }
    lv_obj_set_pos(p->lo, left + lx, ly);
}

/* Adds the chart to `list`, with the length and the highest and lowest elevation that the page shows, in metres; NULL
 * (nothing added) for a track without elevations. */
static lv_obj_t *elev_add(lv_obj_t *list, const route_info_t *info, float len_m, float hi_m, float lo_m)
{
    elev_t *p = lv_malloc_zeroed(sizeof *p);
    if (!p) return NULL;
    if (!info->has_ele || !ov_elev_columns(info->dist_m, info->ele, info->n, p->ele, ELEV_COLS)) { lv_free(p); return NULL; }
    p->col_m = (info->dist_m[info->n - 1] - info->dist_m[0]) / ELEV_COLS;
    p->lo_m = lo_m;
    lv_obj_t *box = plain(list);
    lv_obj_set_size(box, LV_PCT(100), ELEV_TOP + ELEV_H + ELEV_FOOT);
    lv_obj_add_style(box, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, R_BOX, 0);
    lv_obj_t *g = plain(box);
    lv_obj_set_size(g, 2 * ELEV_COLS, ELEV_H);
    lv_obj_set_pos(g, PAD_H_S, ELEV_TOP);
    lv_obj_set_user_data(g, p);
    lv_obj_add_event_cb(g, elev_draw_cb, LV_EVENT_DRAW_MAIN, p);
    lv_obj_add_event_cb(g, elev_free_cb, LV_EVENT_DELETE, p);

    char t[24];
    elev_text(t, sizeof t, hi_m);
    p->hi = lbl(box, &lv_font_montserrat_12, &theme_st_text);
    lv_label_set_text(p->hi, t);
    p->lo = lbl(box, &lv_font_montserrat_12, &theme_st_text);
    for (int i = 0; i < 3; i++) {      /* start, middle, end */
        lv_obj_t *l = lbl(box, &lv_font_montserrat_12, &theme_st_muted);
        if (i == 0) snprintf(t, sizeof t, "0");
        else if (i == 1) snprintf(t, sizeof t, "%.1f", units_conv("km", len_m / 2000.0));
        else units_far(t, sizeof t, len_m, 1);
        lv_label_set_text(l, t);
        lv_obj_align(l, i == 0 ? LV_ALIGN_BOTTOM_LEFT : i == 1 ? LV_ALIGN_BOTTOM_MID : LV_ALIGN_BOTTOM_RIGHT, (1 - i) * PAD_H_S, -2);
    }
    elev_place(p);
    return g;
}

/* The chart takes DETAIL_PTS points, the outline SNAP_PTS at most: thins x20 and y20 in place (first and last stay) and
 * returns how many are left. The other arrays of `info` are not touched. */
#define DETAIL_PTS 200
#define SNAP_PTS   100
static size_t outline_thin(route_info_t *info)
{
    size_t n = info->n;
    if (n <= SNAP_PTS) return n;
    for (size_t i = 0; i < SNAP_PTS; i++) {
        size_t from = i * (n - 1) / (SNAP_PTS - 1);
        info->x20[i] = info->x20[from];
        info->y20[i] = info->y20[from];
    }
    return SNAP_PTS;
}

static void elev_reverse(lv_obj_t *g, bool rev)
{
    elev_t *p = lv_obj_get_user_data(g);
    if (p->rev == rev) return;
    p->rev = rev;
    for (int i = 0, j = ELEV_COLS; i < j; i++, j--) {
        int32_t v = p->ele[i];
        p->ele[i] = p->ele[j];
        p->ele[j] = v;
    }
    elev_place(p);
    lv_obj_invalidate(g);
}

/* route detail: outline, elevation, distance, climb; Start asks for the activity */
static lv_point_precise_t s_pts[SNAP_PTS];
static bool s_rev;   /* ride the route from its end to its start */

#define MK_START theme_status(TS_GREEN)
#define MK_END   theme_status(TS_RED)
static lv_obj_t *s_mk_first, *s_mk_last, *s_up_lbl, *s_down_lbl;   /* of the open detail page */
static char s_up_txt[16], s_down_txt[16];                         /* climb and descent as the file is written */

/* reversed: start and end swap places, and so do climb and descent */
static void rev_paint(void)
{
    if (s_mk_first) lv_obj_set_style_bg_color(s_mk_first, (s_rev ? MK_END : MK_START), 0);
    if (s_mk_last) lv_obj_set_style_bg_color(s_mk_last, (s_rev ? MK_START : MK_END), 0);
    if (s_up_lbl) lv_label_set_text(s_up_lbl, s_rev ? s_down_txt : s_up_txt);
    if (s_down_lbl) lv_label_set_text(s_down_lbl, s_rev ? s_up_txt : s_down_txt);
    if (s_elev) elev_reverse(s_elev, s_rev);
}

static void rev_cb(lv_event_t *e)
{
    s_rev = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    rev_paint();
}

static void choose_async(void *u) { push(route_choose_build, (int)(intptr_t)u, NULL, NULL); }
static void route_start_cb(lv_event_t *e) { lv_async_call(choose_async, lv_event_get_user_data(e)); }

static void apply_async(void *u)   /* the route, reversed or not, for the running ride or the one to start; back to the page below the list */
{
    load_route(s_routes[(int)(intptr_t)u], s_rev);
    pop();
    pop();
}
static void route_apply_cb(lv_event_t *e) { lv_async_call(apply_async, lv_event_get_user_data(e)); }

/* One value of a ride or of a route: a cell without a value (v empty) is not shown, and a block without cells has no title either. */
typedef struct { const char *label; char v[16]; const char *unit; lv_obj_t **out; } rcell_t;   /* out: where to keep the value's label, or NULL */

static void rc_num(rcell_t *c, const char *label, const char *unit, bool ok, const char *fmt, double val)
{
    c->label = label;
    c->unit = unit;
    c->v[0] = 0;
    c->out = NULL;
    if (ok) snprintf(c->v, sizeof c->v, fmt, val);
    if (c->v[0] == '-' && strtod(c->v, NULL) == 0) memmove(c->v, c->v + 1, strlen(c->v));   /* -0.3 rounds to "-0" */
}

static void rc_time(rcell_t *c, const char *label, uint32_t ms)
{
    c->label = label;
    c->unit = "";
    c->v[0] = 0;
    c->out = NULL;
    uint32_t s = ms / 1000;
    if (ms >= 1000) snprintf(c->v, sizeof c->v, "%lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
}

/* value with its unit, the name of the value under it */
static void rcard_cell(lv_obj_t *row, const rcell_t *c, bool big)
{
    lv_obj_t *col = plain(row);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *line = plain(col);
    lv_obj_set_size(line, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(line, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(line, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(line, GAP_XS, 0);
    lv_obj_t *v = lbl(line, big ? &ov_font_num_22 : &lv_font_montserrat_18, &theme_st_text);
    lv_label_set_text(v, c->v);
    if (c->out) *c->out = v;
    if (c->unit[0]) lv_label_set_text(lbl(line, &lv_font_montserrat_12, &theme_st_muted), tr(c->unit));
    lv_label_set_text(lbl(col, &lv_font_montserrat_12, &theme_st_muted), c->label);
}

/* A card per block: the title centred on top, the values in rows under it. */
static void ride_block(lv_obj_t *list, const char *title, const rcell_t *c, int n, bool big)
{
    int shown = 0;
    for (int i = 0; i < n; i++) shown += c[i].v[0] != 0;
    if (!shown) return;
    int per = big || shown == 4 ? 2 : 3, k = 0;
    lv_obj_t *card = plain(list);
    lv_obj_set_size(card, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_add_style(card, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, R_BOX, 0);
    lv_obj_set_style_pad_hor(card, PAD_H, 0);
    lv_obj_set_style_pad_ver(card, GAP, 0);
    lv_obj_set_style_pad_row(card, GAP, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    if (title) {
        lv_obj_t *t = lbl(card, &lv_font_montserrat_14, &theme_st_muted);
        lv_obj_set_width(t, LV_PCT(100));
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_text(t, title);
    }
    lv_obj_t *row = NULL;
    for (int i = 0; i < n; i++) {
        if (!c[i].v[0]) continue;
        if (k % per == 0) {
            row = plain(card);
            lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        }
        rcard_cell(row, &c[i], big);
        k++;
    }
}

static lv_obj_t *marker(lv_obj_t *parent, int x, int y, lv_color_t col)
{
    lv_obj_t *m = plain(parent);
    lv_obj_set_size(m, 12, 12);
    lv_obj_set_pos(m, x - 6, y - 6);
    lv_obj_set_style_radius(m, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(m, col, 0);
    lv_obj_set_style_bg_opa(m, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(m, 2, 0);
    lv_obj_set_style_border_color(m, lv_color_white(), 0);
    return m;
}

/* ---- the map behind an outline (detail of a route or of a ride) ----
 * The outline shows at once; the map is drawn by the map task (mapview_snapshot) and, when it arrives, goes behind it:
 * the outline is placed again at the zoom of the map. No map there: nothing changes.
 * One picture buffer and s_pts serve every detail page, so only one such page may be on screen at a time (they are
 * opened one from the list, never one over another); snap_close, run when a page goes or is built again, drops what is late. */
#define SNAP_PX_MAX (LCD_H_RES * 110)   /* the biggest box: full width, 110 px high */
_Static_assert((SNAP_PX_MAX * 2) % 4 == 0, "the point arrays follow the picture");
static struct {
    uint16_t *px;                     /* PSRAM, one block taken on first use: the picture, then x20 and y20 of the points */
    int32_t *x20, *y20;
    lv_image_dsc_t dsc;
    lv_obj_t *box, *img, *casing, *line, *mk_a, *mk_b;
    int32_t bx0, bx1, by0, by1;       /* box of the points, zoom 20 pixels */
    size_t n;
    int w, h;
    uintptr_t gen;                    /* a picture that arrives for another page is dropped */
} s_snap;

static void snap_close(void)
{
    s_snap.gen++;
    s_snap.box = s_snap.img = s_snap.casing = s_snap.line = s_snap.mk_a = s_snap.mk_b = NULL;
}

static void snap_done(void *ctx, bool ok)   /* in the map task, interface lock held */
{
    if ((uintptr_t)ctx != s_snap.gen || !ok || !s_snap.box) return;
    double cx, cy;
    uint8_t z = ov_fit_view(s_snap.bx0, s_snap.bx1, s_snap.by0, s_snap.by1, s_snap.w, s_snap.h,
                            OV_FIT_MARGIN, OV_FIT_ZMIN, OV_FIT_ZMAX, &cx, &cy);
    double k = 1.0 / (double)((int64_t)1 << (20 - z));
    for (size_t i = 0; i < s_snap.n; i++) {
        s_pts[i].x = (int32_t)(s_snap.w / 2.0 + (s_snap.x20[i] - cx) * k + 0.5);
        s_pts[i].y = (int32_t)(s_snap.h / 2.0 + (s_snap.y20[i] - cy) * k + 0.5);
    }
    lv_image_cache_drop(&s_snap.dsc);
    s_snap.img = lv_image_create(s_snap.box);
    lv_image_set_src(s_snap.img, &s_snap.dsc);
    lv_obj_set_pos(s_snap.img, 0, 0);
    lv_obj_move_to_index(s_snap.img, 0);                 /* behind the outline and the markers */
    lv_obj_set_style_clip_corner(s_snap.box, true, 0);   /* the picture follows the rounded corners */
    s_snap.casing = lv_line_create(s_snap.box);          /* the outline reads on any map */
    lv_line_set_points(s_snap.casing, s_pts, s_snap.n);
    lv_obj_set_style_line_width(s_snap.casing, 7, 0);
    lv_obj_set_style_line_rounded(s_snap.casing, true, 0);
    lv_obj_set_style_line_color(s_snap.casing, theme_colors()->bg, 0);
    lv_obj_move_to_index(s_snap.casing, 1);
    lv_line_set_points(s_snap.line, s_pts, s_snap.n);
    if (s_snap.mk_a) lv_obj_set_pos(s_snap.mk_a, s_pts[0].x - 6, s_pts[0].y - 6);
    if (s_snap.mk_b) lv_obj_set_pos(s_snap.mk_b, s_pts[s_snap.n - 1].x - 6, s_pts[s_snap.n - 1].y - 6);
    lv_obj_invalidate(s_snap.box);
}

/* box: the panel the outline is in (the picture fills it); line, ma, mb: the outline and its two markers */
static void snap_start(lv_obj_t *box, lv_obj_t *line, lv_obj_t *ma, lv_obj_t *mb,
                       const int32_t *x20, const int32_t *y20, size_t n)
{
    snap_close();   /* a new page: nothing of an older one may arrive here */
    if (n < 2 || n > SNAP_PTS) return;
    lv_obj_update_layout(box);
    int w = lv_obj_get_width(box), h = lv_obj_get_height(box);
    if (w < 1 || h < 1 || (size_t)w * h > SNAP_PX_MAX) return;
    if (!s_snap.px) {
        uint8_t *m = heap_caps_malloc((size_t)SNAP_PX_MAX * 2 + 2 * SNAP_PTS * sizeof(int32_t), MALLOC_CAP_SPIRAM);
        if (!m) return;
        s_snap.px = (uint16_t *)m;
        s_snap.x20 = (int32_t *)(m + (size_t)SNAP_PX_MAX * 2);
        s_snap.y20 = s_snap.x20 + SNAP_PTS;
    }
    s_snap.bx0 = s_snap.bx1 = x20[0];
    s_snap.by0 = s_snap.by1 = y20[0];
    for (size_t i = 0; i < n; i++) {
        s_snap.x20[i] = x20[i];
        s_snap.y20[i] = y20[i];
        if (x20[i] < s_snap.bx0) s_snap.bx0 = x20[i];
        if (x20[i] > s_snap.bx1) s_snap.bx1 = x20[i];
        if (y20[i] < s_snap.by0) s_snap.by0 = y20[i];
        if (y20[i] > s_snap.by1) s_snap.by1 = y20[i];
    }
    s_snap.n = n;
    s_snap.w = w;
    s_snap.h = h;
    s_snap.dsc = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
                                               .w = (uint32_t)w, .h = (uint32_t)h, .stride = (uint32_t)w * 2 },
                                   .data_size = (uint32_t)w * h * 2, .data = (const uint8_t *)s_snap.px };
    s_snap.box = box;
    s_snap.line = line;
    s_snap.mk_a = ma;
    s_snap.mk_b = mb;
    if (!mapview_snapshot(s_snap.bx0, s_snap.bx1, s_snap.by0, s_snap.by1, w, h, s_snap.px, snap_done, (void *)s_snap.gen))
        s_snap.box = NULL;   /* no map to draw: no callback will come */
}

static void route_detail_build(lv_obj_t *root, int idx)
{
    char name[ROUTE_NAME_MAX];
    route_label(s_routes[idx], name, sizeof name);
    title_bar(root, name);
    s_mk_first = s_mk_last = s_up_lbl = s_down_lbl = s_elev = NULL;
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H - PIN_H);
    s_rev = route_loaded() && config_get()->route_reverse && !strcmp(config_get()->route, s_routes[idx]);
    lv_obj_set_style_pad_row(list, GAP_XS, 0);

    lv_obj_t *box = plain(list);
    lv_obj_set_size(box, LV_PCT(100), 110);
    lv_obj_add_style(box, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, R_BOX, 0);
    lv_obj_t *rr = plain(list);   /* "al contrario" switch */
    lv_obj_set_size(rr, LV_PCT(100), ROW_COMPACT_H);
    lv_obj_add_style(rr, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(rr, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(rr, R_ROW, 0);
    lv_obj_set_style_pad_hor(rr, PAD_H, 0);
    flex_row(rr, 8);
    lv_obj_t *rl = lbl(rr, &lv_font_montserrat_14, &theme_st_text);
    lv_label_set_text(rl, "Percorri al contrario");
    lv_obj_set_flex_grow(rl, 1);
    lv_obj_t *sw = lv_switch_create(rr);
    lv_obj_set_size(sw, 40, 22);
    lv_obj_set_style_bg_color(sw, theme_colors()->accent, LV_PART_INDICATOR | LV_STATE_CHECKED);
    if (s_rev) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, rev_cb, LV_EVENT_VALUE_CHANGED, NULL);

    route_info_t info;
    memset(&info, 0, sizeof info);
    if (route_scan(s_routes[idx], DETAIL_PTS, &info) == ESP_OK && info.n >= 2) {
        int32_t x0 = info.x20[0], x1 = x0, y0 = info.y20[0], y1 = y0;
        size_t n = outline_thin(&info);
        for (size_t i = 1; i < n; i++) {
            if (info.x20[i] < x0) x0 = info.x20[i];
            if (info.x20[i] > x1) x1 = info.x20[i];
            if (info.y20[i] < y0) y0 = info.y20[i];
            if (info.y20[i] > y1) y1 = info.y20[i];
        }
        int64_t w = x1 - x0 ? x1 - x0 : 1, h = y1 - y0 ? y1 - y0 : 1;
        int64_t sc_num = 188, sc_den = w;                       /* fit in 188 x 90 */
        if (h * sc_num > 90 * sc_den) { sc_num = 90; sc_den = h; }
        int ox = 16 + (188 - (int)(w * sc_num / sc_den)) / 2, oy = 10 + (90 - (int)(h * sc_num / sc_den)) / 2;
        for (size_t i = 0; i < n; i++) {
            s_pts[i].x = ox + (int32_t)((info.x20[i] - x0) * sc_num / sc_den);
            s_pts[i].y = oy + (int32_t)((info.y20[i] - y0) * sc_num / sc_den);
        }
        lv_obj_t *ln = lv_line_create(box);
        lv_line_set_points(ln, s_pts, n);
        lv_obj_set_style_line_width(ln, 3, 0);
        lv_obj_set_style_line_rounded(ln, true, 0);
        lv_obj_set_style_line_color(ln, theme_colors()->accent, 0);
        s_mk_first = marker(box, s_pts[0].x, s_pts[0].y, MK_START);
        s_mk_last = marker(box, s_pts[n - 1].x, s_pts[n - 1].y, MK_END);
        snap_start(box, ln, s_mk_first, s_mk_last, info.x20, info.y20, n);
        s_elev = elev_add(list, &info, info.len_m, info.max_ele_m, info.min_ele_m);
        if (s_elev) lv_obj_move_to_index(lv_obj_get_parent(s_elev), lv_obj_get_index(box) + 1);   /* above the switch */
        rcell_t sum[2], ele[3];
        rc_num(&sum[0], "Distanza", units_label("km"), true, "%.1f", units_conv("km", info.len_m / 1000.0));
        rc_num(&sum[1], "Salita", units_label("m"), info.has_ele, "%.0f", units_conv("m", info.climb_m));
        rc_num(&ele[0], "Massima", units_label("m"), info.has_ele, "%.0f", units_conv("m", info.max_ele_m));
        rc_num(&ele[1], "Minima", units_label("m"), info.has_ele, "%.0f", units_conv("m", info.min_ele_m));
        rc_num(&ele[2], "Discesa", units_label("m"), info.has_ele, "%.0f", units_conv("m", info.descent_m));
        sum[1].out = &s_up_lbl;      /* rev_paint swaps these two */
        ele[2].out = &s_down_lbl;
        snprintf(s_up_txt, sizeof s_up_txt, "%s", sum[1].v);
        snprintf(s_down_txt, sizeof s_down_txt, "%s", ele[2].v);
        ride_block(list, NULL, sum, 2, true);
        ride_block(list, "Elevazione", ele, 3, false);
        if (s_routes_mode == 1) pinned_button(root, B_MAIN, &ov_icon_route_17, "Usa percorso", route_apply_cb, (void *)(intptr_t)idx);
        else if (s_routes_mode == 2) pinned_button(root, B_MAIN, &ov_icon_route_17, "Applica", route_apply_cb, (void *)(intptr_t)idx);
        else pinned_button(root, B_MAIN, &ov_icon_play_22, "Inizia", route_start_cb, (void *)(intptr_t)idx);
    } else {   /* no button: using it would only drop the route in use; nothing to turn round either */
        lv_obj_delete(rr);
        lv_obj_t *e = lbl(box, &lv_font_montserrat_12, &theme_st_muted);
        lv_label_set_text(e, "Percorso non leggibile");
        lv_obj_center(e);
    }
    route_info_free(&info);
    rev_paint();   /* the switch may already be on (route loaded reversed) */
}

/* "which activity?" after Start on a route */
static void choose_pick_async(void *u)
{
    int packed = (int)(intptr_t)u, p = packed % 10, r = packed / 10;
    load_route(s_routes[r], s_rev);
    ov_profile_select(p);
    ov_pages_close_all();
    ov_pages_open_activity(p);
}

static void choose_pick_cb(lv_event_t *e) { lv_async_call(choose_pick_async, lv_event_get_user_data(e)); }

static lv_obj_t *type_card(lv_obj_t *list, int color, int icon, const char *name, lv_event_cb_t cb, int ud)
{
    bool dark;
    uint32_t col = ov_home_profile_color(color, &dark);
    lv_color_t fg = dark ? lv_color_hex(0x14181D) : lv_color_white();
    lv_obj_t *c = plain(list);
    lv_obj_set_size(c, LV_PCT(100), 54);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(c, R_BOX, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(c, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_set_style_pad_hor(c, 14, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *n = lv_label_create(c);
    lv_obj_set_style_text_font(n, ui_font(&lv_font_montserrat_18), 0);
    lv_obj_set_style_text_color(n, fg, 0);
    lv_label_set_text(n, name);
    lv_obj_set_flex_grow(n, 1);
    img(c, ov_home_profile_icon(icon), fg);
    lv_obj_add_event_cb(c, cb, LV_EVENT_CLICKED, (void *)(intptr_t)ud);
    return c;
}

static void route_choose_build(lv_obj_t *root, int idx)
{
    title_bar(root, "Quale attivit\xC3\xA0?");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    char name[ROUTE_NAME_MAX];
    route_label(s_routes[idx], name, sizeof name);
    lv_obj_t *what = lbl(list, &lv_font_montserrat_12, &theme_st_muted);
    lv_obj_set_width(what, LV_PCT(100));
    lv_label_set_long_mode(what, LV_LABEL_LONG_DOT);
    const rstat_t *rs = rstat_find(s_routes[idx]);
    if (rs && rs->len_m) {
        char far[16];
        units_far(far, sizeof far, rs->len_m, 1);
        lv_label_set_text_fmt(what, "%s  \xC2\xB7  %s", name, far);
    } else lv_label_set_text(what, name);
    for (int p = 0; p < ov_profile_count(); p++) {
        const ov_profile_t *a = ov_profile(p);
        if (a->hidden) continue;
        lv_obj_t *c = type_card(list, a->color, a->icon, a->name, choose_pick_cb, idx * 10 + p);
        bool dark;
        ov_home_profile_color(a->color, &dark);
        lv_color_t fg = dark ? lv_color_hex(0x14181D) : lv_color_white();
        lv_obj_t *disc = plain(c);
        lv_obj_set_size(disc, 34, 34);
        lv_obj_set_style_radius(disc, R_TILE, 0);
        lv_obj_set_style_bg_color(disc, fg, 0);
        lv_obj_set_style_bg_opa(disc, LV_OPA_20, 0);
        lv_obj_move_to_index(disc, 0);
        lv_obj_t *im = lv_obj_get_child(c, -1);   /* the icon goes inside the disc */
        lv_obj_set_parent(im, disc);
        lv_obj_center(im);
        lv_obj_set_style_pad_column(c, GAP_L, 0);
        img(c, &ov_icon_chev_17, fg);
    }
}

static void note(lv_obj_t *parent, const char *text);
static lv_obj_t *val_row(lv_obj_t *list, const char *title, const char *sub, const char *value, lv_event_cb_t cb, void *ud);
/* ---- history ---------------------------------------------------------------------- */

static history_entry_t s_hist[MAX_HIST];
static int s_nhist;

/* summary of each ride, read one file at a time in the background and remembered by name */
typedef struct {
    uint32_t h;            /* hash of the ride name: the file name is not kept */
    float dist_m;
    uint32_t time_s;
    char act[17];
    bool used;
} hstat_t;
static hstat_t s_hstat[MAX_HIST];
static bool s_hloaded, s_hdirty;

/* The summaries are also kept on the card (config/hist0, hist1), so the list does not read every file again after a restart. */
#define HC_PER 16   /* 2 x 16 >= MAX_HIST; each part fits one store slot */
typedef struct { uint32_t h; float dist_m; uint32_t time_s; char act[16]; } hc_entry_t;
typedef struct { uint32_t n; hc_entry_t e[HC_PER]; } hc_part_t;
_Static_assert(sizeof(hc_part_t) <= 512, "history cache part must fit one store slot");
_Static_assert(2 * HC_PER >= MAX_HIST, "history cache must hold every row");

static uint32_t name_hash(const char *n)
{
    uint32_t h = 2166136261u;
    for (; *n; n++) h = (h ^ (uint8_t)*n) * 16777619u;
    return h ? h : 1;
}

static void hcache_load(void)
{
    if (s_hloaded) return;
    s_hloaded = true;
    int k = 0;
    for (int part = 0; part < 2; part++) {
        hc_part_t p;
        if (ov_store_load(part ? "hist1" : "hist0", &p, sizeof p) != sizeof p || p.n > HC_PER) continue;
        for (uint32_t i = 0; i < p.n && k < MAX_HIST; i++, k++) {
            s_hstat[k].h = p.e[i].h;
            s_hstat[k].dist_m = p.e[i].dist_m;
            s_hstat[k].time_s = p.e[i].time_s;
            memcpy(s_hstat[k].act, p.e[i].act, 16);
            s_hstat[k].act[16] = 0;
            s_hstat[k].used = true;
        }
    }
}

static void hcache_save(void)
{
    s_hdirty = false;
    int k = 0;
    for (int part = 0; part < 2; part++) {
        hc_part_t p;
        memset(&p, 0, sizeof p);
        for (; k < MAX_HIST && p.n < HC_PER; k++) {
            if (!s_hstat[k].used || s_hstat[k].dist_m < 0) continue;   /* a file that could not be read is tried again next time */
            hc_entry_t *e = &p.e[p.n++];
            e->h = s_hstat[k].h;
            e->dist_m = s_hstat[k].dist_m;
            e->time_s = s_hstat[k].time_s;
            memcpy(e->act, s_hstat[k].act, 16);
        }
        ov_store_save_cache(part ? "hist1" : "hist0", &p, sizeof p);
    }
}
static struct { lv_obj_t *title, *km, *dur, *disc, *icon; } s_hrow[MAX_HIST];
static lv_timer_t *s_htimer;
static route_info_t s_ride;      /* the ride of the open detail page */

static const hstat_t *hstat_find(const char *name)
{
    uint32_t h = name_hash(name);
    for (int i = 0; i < MAX_HIST; i++)
        if (s_hstat[i].used && s_hstat[i].h == h) return &s_hstat[i];
    return NULL;
}

/* the activity a ride was made with, by the name stored in its file */
static const ov_profile_t *ride_activity(const char *name)
{
    if (!name[0]) return NULL;
    for (int i = 0; i < ov_profile_count(); i++)
        if (!strncmp(ov_profile(i)->name, name, 15)) return ov_profile(i);
    return NULL;
}

/* "Oggi · 14:35", "Ieri · 09:02", "Sab 5 dic · 09:02" */
static void ride_when(const history_entry_t *e, char *out, size_t n)
{
    static const char *const wd[] = { "Dom", "Lun", "Mar", "Mer", "Gio", "Ven", "Sab" };
    static const char *const mo[] = { "gen", "feb", "mar", "apr", "mag", "giu", "lug", "ago", "set", "ott", "nov", "dic" };
    if (!e->start_unix) { history_label(e, out, n); return; }
    time_t local = (time_t)e->start_unix + config_tz_s(e->start_unix);
    struct tm tm;
    gmtime_r(&local, &tm);
    uint32_t now = 0;
    long ago = -1;
    if (utc_now(&now)) ago = (long)((now + config_tz_s(now)) / 86400) - (long)(local / 86400);
    char day[24];
    if (ago == 0) snprintf(day, sizeof day, "%s", ov_tr("Oggi"));
    else if (ago == 1) snprintf(day, sizeof day, "%s", ov_tr("Ieri"));
    else snprintf(day, sizeof day, "%s %d %s", ov_tr(wd[tm.tm_wday]), tm.tm_mday, ov_tr(mo[tm.tm_mon]));
    char hm[12];
    units_clock(hm, sizeof hm, tm.tm_hour, tm.tm_min);
    snprintf(out, n, "%s \xC2\xB7 %s%s", day, hm, !config_get()->clock12 ? "" : tm.tm_hour < 12 ? " am" : " pm");
}

static void fmt_km(char *out, size_t n, float m)
{
    units_far(out, n, m, 1);
}

static void hist_row_fill(int i, const hstat_t *st)
{
    const ov_profile_t *a = ride_activity(st->act);
    char t[24];
    lv_label_set_text(s_hrow[i].title, a ? a->name : st->act[0] && strcmp(st->act, "Ride") ? st->act : "Corsa");
    if (st->dist_m >= 0) fmt_km(t, sizeof t, st->dist_m);
    else snprintf(t, sizeof t, "--");
    lv_label_set_text(s_hrow[i].km, t);
    snprintf(t, sizeof t, "%lu:%02lu", (unsigned long)(st->time_s / 3600), (unsigned long)(st->time_s / 60 % 60));
    lv_label_set_text(s_hrow[i].dur, t);
    if (!a) return;
    bool dark;
    lv_obj_set_style_bg_color(s_hrow[i].disc, lv_color_hex(ov_home_profile_color(a->color, &dark)), 0);
    lv_image_set_src(s_hrow[i].icon, ov_home_profile_icon_small(a->icon));
    lv_obj_set_style_image_recolor(s_hrow[i].icon, dark ? lv_color_hex(0x14181D) : lv_color_white(), 0);
}

static void hist_tick(lv_timer_t *t)
{
    (void)t;
    for (int i = 0; i < s_nhist; i++) {
        if (!s_hrow[i].title || hstat_find(s_hist[i].name)) continue;
        hstat_t *slot = NULL;
        for (int k = 0; k < MAX_HIST && !slot; k++) if (!s_hstat[k].used) slot = &s_hstat[k];
        for (int k = 0; k < MAX_HIST && !slot; k++) {   /* full: reuse one no row of this list needs, or the rows would keep evicting each other */
            bool shown = false;
            for (int j = 0; j < s_nhist && !shown; j++) shown = s_hstat[k].h == name_hash(s_hist[j].name);
            if (!shown) slot = &s_hstat[k];
        }
        if (!slot) slot = &s_hstat[0];
        memset(slot, 0, sizeof *slot);
        slot->dist_m = -1;
        route_info_t info;
        fit_summary_t quick;
        char path[HISTORY_NAME_MAX + 16];
        snprintf(path, sizeof path, SD_MOUNT_POINT "/%s", s_hist[i].name);
        if (s_hist[i].vendor && fitread_vendor_summary(path, &quick) == ESP_OK) {   /* only the end of the file is read */
            slot->dist_m = quick.distance_m;
            slot->time_s = quick.timer_ms / 1000;
            memcpy(slot->act, quick.sport_name, sizeof slot->act - 1);
        } else if (route_scan(s_hist[i].name, 2, &info) == ESP_OK) {
            slot->dist_m = info.fit.distance_m;
            slot->time_s = info.fit.timer_ms / 1000;
            memcpy(slot->act, info.fit.sport_name, sizeof slot->act - 1);
            route_info_free(&info);
        }
        slot->h = name_hash(s_hist[i].name);
        slot->used = true;
        s_hdirty = true;
        hist_row_fill(i, slot);
        return;   /* one file per tick */
    }
    lv_timer_pause(s_htimer);
    if (s_hdirty) hcache_save();
}

static void history_close(void)
{
    if (s_htimer) { lv_timer_delete(s_htimer); s_htimer = NULL; }
    memset(s_hrow, 0, sizeof s_hrow);
}

static void hist_del_ok(int i)
{
    if (i < s_nhist && !s_hist[i].vendor) remove_ours(TRACKLOG_DIR, s_hist[i].name);
    rebuild_top();
}

static void hist_ask_delete(int i, void (*ok)(int))
{
    char label[48];
    if (i >= s_nhist) return;
    ride_when(&s_hist[i], label, sizeof label);
    confirm("Eliminare?", label, "Elimina", true, ok, i);
}

static void hist_del(int i) { hist_ask_delete(i, hist_del_ok); }

/* ---- one ride: time in the heart rate zones ---- */
typedef struct { uint32_t last_ts, ms[HR_ZONES + 1]; } zsum_t;
static void zone_rec(const fit_rec_t *r, void *ctx)
{
    zsum_t *z = ctx;
    uint32_t dt = z->last_ts && r->timestamp > z->last_ts ? r->timestamp - z->last_ts : 0;
    z->last_ts = r->timestamp;
    if (r->hr <= 0 || dt > 10) return;   /* a pause, not time in a zone */
    int k = health_hr_zone(r->hr);
    z->ms[k < 0 ? 0 : k > HR_ZONES ? HR_ZONES : k] += dt * 1000;
}

static void ride_zones_build(lv_obj_t *root, int idx)
{
    title_bar(root, "Zone cardio");
    info(root, "Tempo in ogni zona, calcolato dal cuore registrato nella corsa. Le zone si scelgono in Impostazioni > Zone.");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    zsum_t z = { 0 };
    fit_summary_t sum = { 0 };
    char path[ROUTE_PATH_MAX], t[24];
    route_path(s_hist[idx].name, path, sizeof path);
    bool ok = fitread_file(path, zone_rec, &z, &sum) == ESP_OK;
    if (ok && sum.calories > 0) snprintf(t, sizeof t, "%d kcal", sum.calories);
    else snprintf(t, sizeof t, "--");
    val_row(list, "Calorie", NULL, t, NULL, NULL);
    uint32_t max = 0;
    for (int k = 1; k <= HR_ZONES; k++) if (z.ms[k] > max) max = z.ms[k];
    if (!max) { note(list, "Nessun dato del cuore in questa corsa."); return; }
    for (int k = HR_ZONES; k >= 1; k--) {
        lv_obj_t *row = plain(list);
        lv_obj_set_size(row, LV_PCT(100), 30);
        flex_row(row, 8);
        lv_obj_t *n = lbl(row, &lv_font_montserrat_14, &theme_st_text);
        lv_label_set_text_fmt(n, "Z%d", k);
        lv_obj_set_width(n, 24);
        lv_obj_t *bar = plain(row);
        lv_obj_set_size(bar, 128, 16);
        lv_obj_add_style(bar, &theme_st_panel, 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(bar, 5, 0);
        if (z.ms[k]) {
            lv_obj_t *f = plain(bar);
            lv_obj_set_size(f, 6 + (int)((uint64_t)122 * z.ms[k] / max), 16);
            lv_obj_set_style_radius(f, 5, 0);
            lv_obj_set_style_bg_color(f, theme_zone(k), 0);
            lv_obj_set_style_bg_opa(f, LV_OPA_COVER, 0);
        }
        uint32_t s = z.ms[k] / 1000;
        lv_obj_t *v = lbl(row, &lv_font_montserrat_12, &theme_st_text);
        lv_label_set_text_fmt(v, "%lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60));
        lv_obj_set_flex_grow(v, 1);
        lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
    }
}

/* ---- one ride ---- */
static void ride_zones_async(void *u) { push(ride_zones_build, (int)(intptr_t)u, NULL, NULL); }
static void ride_zones_cb(lv_event_t *e) { lv_async_call(ride_zones_async, lv_event_get_user_data(e)); }

/* ---- one ride: the laps ---- */
#define LAP_ROWS_MAX 50   /* a long ride with a lap every kilometre would make hundreds of rows */
typedef struct { lv_obj_t *list; int shown, total; } laps_ctx_t;

static void lap_row(const fit_summary_t *lap, int i, void *ctx)
{
    laps_ctx_t *c = ctx;
    c->total++;
    if (c->shown >= LAP_ROWS_MAX) return;
    c->shown++;
    lv_obj_t *card = plain(c->list);
    lv_obj_set_size(card, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_add_style(card, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, R_ROW, 0);
    lv_obj_set_style_pad_hor(card, PAD_H, 0);
    lv_obj_set_style_pad_ver(card, GAP, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, GAP_XS, 0);
    lv_obj_t *top = plain(card);
    lv_obj_set_size(top, LV_PCT(100), LV_SIZE_CONTENT);
    flex_row(top, GAP);
    char t[48];
    snprintf(t, sizeof t, "%s %d", ov_tr("Giro"), i + 1);
    lv_obj_t *n = lbl(top, &lv_font_montserrat_14, &theme_st_text);
    lv_label_set_text(n, t);
    lv_obj_set_flex_grow(n, 1);
    if (lap->distance_m >= 0) {
        fmt_km(t, sizeof t, lap->distance_m);
        lv_label_set_text(lbl(top, &lv_font_montserrat_14, &theme_st_text), t);
    }
    char d[64];
    size_t k = 0;
    d[0] = 0;
    uint32_t ms = lap->moving_ms >= 1000 ? lap->moving_ms : lap->timer_ms, s = ms / 1000;
    const char *sep = " \xC2\xB7 ";
    if (ms >= 1000) k += snprintf(d + k, sizeof d - k, "%lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
    if (lap->avg_speed_ms > 0 && k < sizeof d) k += snprintf(d + k, sizeof d - k, "%s%.1f %s", k ? sep : "", units_conv("km/h", lap->avg_speed_ms * 3.6), units_label("km/h"));
    if (lap->avg_hr > 0 && k < sizeof d) k += snprintf(d + k, sizeof d - k, "%s%d bpm", k ? sep : "", lap->avg_hr);
    if (d[0]) lv_label_set_text(lbl(card, &lv_font_montserrat_12, &theme_st_muted), d);
}

static void ride_laps_build(lv_obj_t *root, int idx)
{
    title_bar(root, "Giri");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    laps_ctx_t c = { .list = list };
    char path[ROUTE_PATH_MAX];
    route_path(s_hist[idx].name, path, sizeof path);
    fit_summary_t sum;
    bool ok = fitread_file_laps(path, NULL, NULL, &sum, lap_row, &c) == ESP_OK;
    if (!ok || !c.total) { note(list, "Nessun giro in questa corsa."); return; }
    if (c.total > c.shown) {
        char t[64];
        snprintf(t, sizeof t, ov_tr("%d altri giri non mostrati"), c.total - c.shown);
        note(list, t);
    }
}
static void ride_laps_async(void *u) { push(ride_laps_build, (int)(intptr_t)u, NULL, NULL); }
static void ride_laps_cb(lv_event_t *e) { lv_async_call(ride_laps_async, lv_event_get_user_data(e)); }

static void ride_route_async(void *u)
{
    int i = (int)(intptr_t)u;
    snprintf(s_routes[0], sizeof s_routes[0], "%s", s_hist[i].name);
    s_nroutes = 1;
    s_rev = false;
    push(route_choose_build, 0, NULL, NULL);
}
static void ride_route_cb(lv_event_t *e) { lv_async_call(ride_route_async, lv_event_get_user_data(e)); }

static void ride_del_ok(int i)
{
    pop();
    hist_del_ok(i);
}
static void ride_del_cb(lv_event_t *e) { hist_ask_delete((int)(intptr_t)lv_event_get_user_data(e), ride_del_ok); }

static void ride_build(lv_obj_t *root, int idx)
{
    const history_entry_t *h = &s_hist[idx];
    route_info_free(&s_ride);
    bool ok = route_scan(h->name, DETAIL_PTS, &s_ride) == ESP_OK;
    const fit_summary_t *f = &s_ride.fit;
    const ov_profile_t *a = ok ? ride_activity(f->sport_name) : NULL;
    char when[48];
    ride_when(h, when, sizeof when);
    title_bar(root, a ? a->name : "Corsa");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H - 54);
    lv_obj_t *w = lbl(list, &lv_font_montserrat_12, &theme_st_muted);
    lv_label_set_text(w, when);
    lv_obj_set_style_pad_row(list, GAP_XS, 0);

    if (ok && s_ride.n >= 2) {   /* the track */
        lv_obj_t *box = plain(list);
        lv_obj_set_size(box, LV_PCT(100), 110);
        lv_obj_add_style(box, &theme_st_panel, 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(box, R_BOX, 0);
        size_t n = outline_thin(&s_ride);
        int32_t x0 = s_ride.x20[0], x1 = x0, y0 = s_ride.y20[0], y1 = y0;
        for (size_t i = 1; i < n; i++) {
            if (s_ride.x20[i] < x0) x0 = s_ride.x20[i];
            if (s_ride.x20[i] > x1) x1 = s_ride.x20[i];
            if (s_ride.y20[i] < y0) y0 = s_ride.y20[i];
            if (s_ride.y20[i] > y1) y1 = s_ride.y20[i];
        }
        int64_t dx = x1 - x0 ? x1 - x0 : 1, dy = y1 - y0 ? y1 - y0 : 1, num = 188, den = dx;
        if (dy * num > 90 * den) { num = 90; den = dy; }
        int ox = 16 + (188 - (int)(dx * num / den)) / 2, oy = 10 + (90 - (int)(dy * num / den)) / 2;
        for (size_t i = 0; i < n; i++) {
            s_pts[i].x = ox + (int32_t)((s_ride.x20[i] - x0) * num / den);
            s_pts[i].y = oy + (int32_t)((s_ride.y20[i] - y0) * num / den);
        }
        lv_obj_t *ln = lv_line_create(box);
        lv_line_set_points(ln, s_pts, n);
        lv_obj_set_style_line_width(ln, 3, 0);
        lv_obj_set_style_line_rounded(ln, true, 0);
        lv_obj_set_style_line_color(ln, theme_colors()->accent, 0);
        lv_obj_t *mk_a = marker(box, s_pts[0].x, s_pts[0].y, MK_START);
        lv_obj_t *mk_b = marker(box, s_pts[n - 1].x, s_pts[n - 1].y, MK_END);
        snap_start(box, ln, mk_a, mk_b, s_ride.x20, s_ride.y20, n);
        elev_add(list, &s_ride, f->distance_m >= 0 ? f->distance_m : s_ride.len_m,
                 f->has_alt ? f->max_alt_m : s_ride.max_ele_m, f->has_alt ? f->min_alt_m : s_ride.min_ele_m);
    }

    if (ok) {
        const char *deg = "\xC2\xB0""C";
        bool alt = s_ride.has_ele || f->has_alt;
        rcell_t sum[5], spd[2], hr[2], cad[2], pw[3], ele[4], gr[2], tp[2];
        rc_num(&sum[0], "Distanza", units_label("km"), f->distance_m >= 0, "%.2f", units_conv("km", f->distance_m / 1000.0));
        rc_time(&sum[1], "Tempo", f->moving_ms >= 1000 ? f->moving_ms : f->timer_ms);
        rc_time(&sum[2], "Tempo totale", f->elapsed_ms);
        rc_num(&sum[3], "Salita", units_label("m"), alt && f->ascent_m >= 0, "%.0f", units_conv("m", f->ascent_m));
        rc_num(&sum[4], "Calorie", "kcal", f->calories > 0, "%.0f", (double)f->calories);
        ride_block(list, NULL, sum, 5, true);

        rc_num(&spd[0], "Media", units_label("km/h"), f->avg_speed_ms >= 0, "%.1f", units_conv("km/h", f->avg_speed_ms * 3.6));
        rc_num(&spd[1], "Massima", units_label("km/h"), f->max_speed_ms > 0, "%.1f", units_conv("km/h", f->max_speed_ms * 3.6));
        ride_block(list, "Velocit\xC3\xA0", spd, 2, false);
        rc_num(&hr[0], "Media", "bpm", f->avg_hr > 0, "%.0f", (double)f->avg_hr);
        rc_num(&hr[1], "Massima", "bpm", f->max_hr > 0, "%.0f", (double)f->max_hr);
        ride_block(list, "Frequenza cardiaca", hr, 2, false);
        rc_num(&cad[0], "Media", "rpm", f->avg_cad >= 0, "%.0f", (double)f->avg_cad);
        rc_num(&cad[1], "Massima", "rpm", f->max_cad > 0, "%.0f", (double)f->max_cad);
        ride_block(list, "Cadenza", cad, 2, false);
        rc_num(&pw[0], "Media", "W", f->avg_power >= 0, "%.0f", (double)f->avg_power);
        rc_num(&pw[1], "Massima", "W", f->max_power > 0, "%.0f", (double)f->max_power);
        rc_num(&pw[2], "Lavoro", "kJ", f->work_j > 0, "%.0f", f->work_j / 1000.0);
        ride_block(list, "Potenza", pw, 3, false);
        rc_num(&ele[0], "Media", units_label("m"), f->has_avg_alt, "%.0f", units_conv("m", f->avg_alt_m));
        rc_num(&ele[1], "Massima", units_label("m"), f->has_alt, "%.0f", units_conv("m", f->max_alt_m));
        rc_num(&ele[2], "Minima", units_label("m"), f->has_alt, "%.0f", units_conv("m", f->min_alt_m));
        rc_num(&ele[3], "Discesa", units_label("m"), alt && f->descent_m >= 0, "%.0f", units_conv("m", f->descent_m));
        ride_block(list, "Elevazione", ele, 4, false);
        rc_num(&gr[0], "Media", "%", f->has_avg_grade, "%.1f", f->avg_grade_pct);
        rc_num(&gr[1], "Massima", "%", f->has_max_grade, "%.1f", f->max_grade_pct);
        ride_block(list, "Pendenza", gr, 2, false);
        rc_num(&tp[0], "Minima", deg, f->min_temp_c != INT_MIN, "%.0f", (double)f->min_temp_c);
        rc_num(&tp[1], "Massima", deg, f->max_temp_c != INT_MIN, "%.0f", (double)f->max_temp_c);
        ride_block(list, "Temperatura", tp, 2, false);
    } else {
        note(list, "Corsa non leggibile");
    }
    val_row(list, "Zone e calorie", NULL, "", ride_zones_cb, (void *)(intptr_t)idx);
    if (ok && f->laps > 1) {
        char n[12];
        snprintf(n, sizeof n, "%d", f->laps);
        val_row(list, "Giri", NULL, n, ride_laps_cb, (void *)(intptr_t)idx);
    }

    lv_obj_t *bar = plain(root);   /* the two actions, always at the bottom */
    lv_obj_set_size(bar, LCD_H_RES - 20, 44);
    lv_obj_set_pos(bar, 10, PAGE_H - 50);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    if (ok && s_ride.n >= 2)
        button_width(ov_button(bar, B_MAIN, NULL, "Usa percorso", BTN_H, ride_route_cb, (void *)(intptr_t)idx), h->vendor ? 220 : 128);
    if (!h->vendor) button_width(ov_button(bar, B_RED, NULL, "Elimina", BTN_H, ride_del_cb, (void *)(intptr_t)idx), ok && s_ride.n >= 2 ? 86 : 220);
}

static void ride_close(void)
{
    snap_close();
    route_info_free(&s_ride);
}
static void ride_open_async(void *u) { push(ride_build, (int)(intptr_t)u, NULL, ride_close); }
static void hist_tap(int i) { lv_async_call(ride_open_async, (void *)(intptr_t)i); }

static void history_build(lv_obj_t *root, int arg)
{
    (void)arg;
    s_ud_n = 0;
    history_close();
    title_bar(root, "Storico");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H - PIN_H);
    int total = 0;
    s_nhist = history_list(s_hist, MAX_HIST, &total);
    hcache_load();
    lv_obj_t *first = NULL;
    for (int i = 0; i < s_nhist; i++) {
        char when[48];
        ride_when(&s_hist[i], when, sizeof when);
        lv_obj_t *scr;
        lv_obj_t *card = swipe_row(list, ROW_H2, hist_tap, s_hist[i].vendor ? NULL : hist_del, i, &scr);
        lv_obj_set_style_pad_column(card, GAP, 0);
        lv_obj_t *disc = plain(card);
        lv_obj_set_size(disc, 30, 30);
        lv_obj_set_style_radius(disc, 9, 0);
        lv_obj_set_style_bg_color(disc, lv_color_hex(0x8A94A0), 0);
        lv_obj_set_style_bg_opa(disc, LV_OPA_COVER, 0);
        lv_obj_t *ic = img(disc, ov_home_profile_icon_small(0), lv_color_white());
        lv_obj_center(ic);
        lv_obj_t *col = plain(card);
        lv_obj_set_height(col, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_t *title = lbl(col, &lv_font_montserrat_14, &theme_st_text);
        lv_obj_set_width(title, LV_PCT(100));
        lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
        lv_label_set_text(title, s_hist[i].vendor ? "Magene" : "Corsa");
        lv_label_set_text(lbl(col, &lv_font_montserrat_12, &theme_st_muted), when);
        lv_obj_t *rc = plain(card);
        lv_obj_set_size(rc, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(rc, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(rc, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
        s_hrow[i].title = title;
        s_hrow[i].disc = disc;
        s_hrow[i].icon = ic;
        s_hrow[i].km = lbl(rc, &lv_font_montserrat_14, &theme_st_text);
        s_hrow[i].dur = lbl(rc, &lv_font_montserrat_12, &theme_st_muted);
        lv_label_set_text(s_hrow[i].km, "...");
        lv_label_set_text(s_hrow[i].dur, "");
        const hstat_t *st = hstat_find(s_hist[i].name);
        if (st) hist_row_fill(i, st);
        if (!first && !s_hist[i].vendor) first = scr;
    }
    if (total > s_nhist) {
        lv_obj_t *h = lbl(list, &lv_font_montserrat_12, &theme_st_muted);
        lv_label_set_text_fmt(h, ov_tr("%d corse pi\xC3\xB9 vecchie non mostrate"), total - s_nhist);
    }
    if (!s_nhist) {
        lv_obj_t *h = lbl(list, &lv_font_montserrat_12, &theme_st_muted);
        lv_obj_set_width(h, LV_PCT(100));
        lv_label_set_text(h, "Nessuna corsa registrata.");
    }
    if (s_nhist) pinned_button(root, B_MAIN, &ov_icon_phone_22, "Scarica sul telefono", receive_cb, (void *)1);
    if (first) hint_start(first);
    s_htimer = lv_timer_create(hist_tick, 120, NULL);
}

void ov_pages_open_history(void) { push(history_build, 0, NULL, history_close); }

/* ---- bikes ------------------------------------------------------------------------------ */

static void bike_name_build(lv_obj_t *root, int idx);
static lv_obj_t *val_row(lv_obj_t *parent, const char *title, const char *sub, const char *value, lv_event_cb_t cb, void *ud);
static void note(lv_obj_t *parent, const char *text);

static void bike_open_async(void *u) { push(bike_edit_build, (int)(intptr_t)u, NULL, NULL); }
static void bike_tap(int i) { lv_async_call(bike_open_async, (void *)(intptr_t)i); }

static void bike_del_ok(int i)
{
    ov_bikes_remove(i);
    rebuild_top();
}

static void bike_del(int i)
{
    char msg[120];
    const ov_bike_t *b = ov_bike(i);
    if (!b) return;
    snprintf(msg, sizeof msg, "%s", b->name);
    confirm("Eliminare?", msg, "Elimina", true, bike_del_ok, i);
}

/* a new bike is a draft: it counts only after "Salva"; leaving the page drops it (a rebuild of the page does not) */
static void bike_edit_close(void)
{
    if (s_depth && s_st[s_depth - 1].build == bike_edit_build) return;
    ov_bikes_discard();
}

static void bike_save_async(void *u)
{
    (void)u;
    if (!ov_bikes_commit()) { ov_store_take_failed(); ui_toast_icon(UI_TOAST_WARN, "Non riesco a salvare la bici"); return; }
    pop();
}
static void bike_save_cb(lv_event_t *e) { (void)e; lv_async_call(bike_save_async, NULL); }

static void bike_add_async(void *u)
{
    (void)u;
    int i = ov_bikes_add();
    if (i >= 0) push(bike_edit_build, i, NULL, bike_edit_close);
    else if (!ov_store_ready()) ui_toast_icon(UI_TOAST_SDCARD, "Memoria non preparata. Impostazioni > Sistema");
}
static void bike_add_cb(lv_event_t *e) { (void)e; lv_async_call(bike_add_async, NULL); }

static void bikes_build(lv_obj_t *root, int arg)
{
    (void)arg;
    s_ud_n = 0;
    title_bar(root, "Bici");
    int pin = ov_bikes_count() < OV_BIKES_MAX ? PIN_H : 0;
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H - pin);
    if (pin) pinned_button(root, B_MAIN, NULL, "Aggiungi bici", bike_add_cb, NULL);
    lv_obj_t *first = NULL;
    for (int i = 0; i < ov_bikes_count(); i++) {
        const ov_bike_t *b = ov_bike(i);
        lv_obj_t *scr;
        lv_obj_t *card = swipe_row(list, ROW_H2, bike_tap, ov_bikes_count() > 1 ? bike_del : NULL, i, &scr);
        img(card, ov_home_profile_icon(0), theme_colors()->muted);
        char info[32];
        snprintf(info, sizeof info, ov_tr("%d.%d kg  \xC2\xB7  %d mm"), b->kg10 / 10, b->kg10 % 10, b->wheel_mm);
        card_text(card, b->name, info, NULL);
        if (!first && ov_bikes_count() > 1) first = scr;
    }
    if (first) hint_start(first);
}

/* ---- on-screen keyboard: multi-tap, for every text the device can store -------------- */
enum { KB_RIDER, KB_BIKE, KB_ACT, KB_SSID, KB_PASS };   /* page arg = what | index << 8 | pops << 16 */

#define KB_FOUND 255   /* KB_PASS: the network is in s_kb_ssid, not among the saved ones */
static ov_t9_t s_kb;
static char s_kb_ssid[33];
static lv_obj_t *s_kb_box, *s_kb_text, *s_kb_cur, *s_kb_line, *s_kb_count, *s_kb_mode;
static lv_obj_t *s_kb_let[10];   /* the letters under each digit key: 0 = space */
static lv_timer_t *s_kb_timer;

#define KB_TEXT_W 160   /* room for the text inside the field, counter excluded */

static void kb_show(void)
{
    if (!s_kb_text) return;
    (lv_label_set_text)(s_kb_text, s_kb.text);   /* typed text: as it is */
    lv_label_set_text_fmt(s_kb_count, "%d/%d", ov_t9_length(&s_kb), (int)s_kb.max);
    static const char *const k_mode[OV_T9_MODES] = { "Abc", "abc", "ABC", "123" };
    lv_label_set_text(s_kb_mode, k_mode[s_kb.mode]);
    static const char *const k_low[10] = { "spazio", ".,?!", "abc", "def", "ghi", "jkl", "mno", "pqrs", "tuv", "wxyz" };
    static const char *const k_up[10]  = { "spazio", ".,?!", "ABC", "DEF", "GHI", "JKL", "MNO", "PQRS", "TUV", "WXYZ" };
    size_t tl = strlen(s_kb.text);
    if (ov_t9_pending(&s_kb, lv_tick_get()))               /* the character still changing is not decided yet */
        while (tl && ((unsigned char)s_kb.text[--tl] & 0xC0) == 0x80) {}
    bool cap = s_kb.mode == OV_T9_UPPER || (s_kb.mode == OV_T9_ABC_FIRST && (tl == 0 || s_kb.text[tl - 1] == ' '));
    for (int i = 0; i < 10; i++) {
        if (!s_kb_let[i]) continue;
        if (s_kb.mode == OV_T9_DIGITS) { lv_obj_add_flag(s_kb_let[i], LV_OBJ_FLAG_HIDDEN); continue; }
        lv_obj_remove_flag(s_kb_let[i], LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(s_kb_let[i], cap ? k_up[i] : k_low[i]);
    }
    lv_obj_update_layout(s_kb_box);
    int w = lv_obj_get_width(s_kb_text), x = w > KB_TEXT_W ? KB_TEXT_W - w : 0;   /* a long text shows its end */
    lv_obj_set_x(s_kb_text, x);
    lv_obj_set_x(s_kb_cur, x + w + 1);
    if (ov_t9_pending(&s_kb, lv_tick_get()) && s_kb.text[0]) {   /* underline the character still changing */
        size_t n = strlen(s_kb.text) - 1;
        while (n && ((unsigned char)s_kb.text[n] & 0xC0) == 0x80) n--;
        lv_point_t sz;
        lv_text_get_size(&sz, s_kb.text + n, lv_obj_get_style_text_font(s_kb_text, 0), 0, 0, LV_COORD_MAX, 0);
        lv_obj_set_width(s_kb_line, sz.x);
        lv_obj_set_x(s_kb_line, x + w - sz.x);
        lv_obj_remove_flag(s_kb_line, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_kb_line, LV_OBJ_FLAG_HIDDEN);
    }
}

static void kb_wait_cb(lv_timer_t *t)
{
    lv_timer_pause(t);
    ov_t9_commit(&s_kb);
    kb_show();
}

static void kb_key_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (lv_event_get_code(e) == LV_EVENT_LONG_PRESSED) ov_t9_digit(&s_kb, k);
    else ov_t9_key(&s_kb, k, lv_tick_get());
    lv_timer_reset(s_kb_timer);
    lv_timer_resume(s_kb_timer);
    kb_show();
}

static void kb_back_cb(lv_event_t *e) { (void)e; ov_t9_back(&s_kb); kb_show(); }
static void kb_mode_cb(lv_event_t *e) { (void)e; ov_t9_next_mode(&s_kb); kb_show(); }

/* why the saved networks cannot be read */
static const char *storage_text(void) { return ov_store_ready() ? "Memoria non leggibile" : "Memoria non preparata. Impostazioni > Sistema"; }

/* saves a network and says how it went; `invalid`: what to say of a name or password that cannot be */
static bool wifi_add_told(const char *ssid, const char *pass, const char *invalid)
{
    ov_wifi_add_t r = ov_wifi_add(ssid, pass);
    if (r == OV_WIFI_FAILED) ov_store_take_failed();   /* told here */
    ui_toast_icon(r == OV_WIFI_ADDED ? UI_TOAST_OK : UI_TOAST_WARN,
                  r == OV_WIFI_ADDED ? "Rete salvata" : r == OV_WIFI_INVALID ? invalid
                  : r == OV_WIFI_FULL ? "Non c'\xC3\xA8 posto per altre reti" : "Non riuscito, riprova");
    return r == OV_WIFI_ADDED;
}

static void kb_save_async(void *u)
{
    (void)u;
    if (!s_depth) return;
    int arg = s_st[s_depth - 1].arg, what = arg & 0xFF, idx = arg >> 8 & 0xFF, pops = arg >> 16;
    char text[OV_T9_MAX + 1];
    if ((what == KB_RIDER || what == KB_BIKE || what == KB_ACT) && !ov_store_ready())
        ui_toast_icon(UI_TOAST_SDCARD, "Memoria non preparata: il nome non resta. Impostazioni > Sistema");
    snprintf(text, sizeof text, "%s", s_kb.text);
    for (size_t n = strlen(text); n && text[n - 1] == ' '; ) text[--n] = 0;
    switch (what) {
    case KB_RIDER:
        snprintf(config_get()->name, sizeof config_get()->name, "%.*s", (int)sizeof config_get()->name - 1, text);
        config_save();
        break;
    case KB_BIKE: {
        if (!text[0]) { ui_toast_icon(UI_TOAST_INFO, "Scrivi un nome"); return; }
        const ov_bike_t *b = ov_bike(idx);   /* saved as it was shown: keep the stored name, it follows the language */
        if (!b || strcmp(text, ov_tr_fit(b->name, OV_BIKE_NAME - 1))) ov_bikes_set_name(idx, text);
        break;
    }
    case KB_ACT: {
        const ov_profile_t *a = ov_profile(idx);
        if (!a || strcmp(text, ov_tr_fit(a->name, OV_PROFILE_NAME - 1))) ov_profile_set_name(idx, text);   /* empty: the name of the type */
        break;
    }
    case KB_SSID:   /* then the password, on the same page */
        if (!text[0]) { ui_toast_icon(UI_TOAST_INFO, "Scrivi il nome della rete"); return; }
        snprintf(s_kb_ssid, sizeof s_kb_ssid, "%.32s", text);
        ov_t9_init(&s_kb, "", OV_T9_MAX, true, l10n_current(), OV_T9_LOWER);
        s_st[s_depth - 1].arg = KB_PASS | pops << 16;
        rebuild_top();
        return;
    case KB_PASS:
        if (!wifi_add_told(s_kb_ssid, s_kb.text, "Password")) return;
        break;
    }
    memset(&s_kb, 0, sizeof s_kb);
    pop();
    while (pops--) pop();   /* the list of ready names, if we came through it */
    lv_async_call(async_rebuild, NULL);
}
static void kb_save_cb(lv_event_t *e) { (void)e; lv_async_call(kb_save_async, NULL); }

static lv_obj_t *kb_key(lv_obj_t *root, int col, int row, const char *main, const char *letters)
{
    lv_obj_t *b = plain(root);
    lv_obj_set_pos(b, 10 + col * 74, 85 + row * 38);
    lv_obj_set_size(b, 72, 34);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_style(b, &theme_st_panel, 0);
    lv_obj_set_style_radius(b, R_TILE, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(b, LV_OPA_60, LV_STATE_PRESSED);
    flex_row(b, 5);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    if (main) lv_label_set_text(lbl(b, &lv_font_montserrat_18, &theme_st_text), main);
    if (letters) lv_label_set_text(lbl(b, &lv_font_montserrat_14, &theme_st_text), letters);
    return b;
}

static void kb_close(void)
{
    if (s_kb_timer) { lv_timer_delete(s_kb_timer); s_kb_timer = NULL; }
    s_kb_text = NULL;
    memset(s_kb_let, 0, sizeof s_kb_let);
}

static void kb_build(lv_obj_t *root, int arg)
{
    int what = arg & 0xFF;
    char title[48];
    if (what == KB_PASS) snprintf(title, sizeof title, ov_tr("Password di %s"), s_kb_ssid);
    else snprintf(title, sizeof title, "%s", what == KB_RIDER ? "Il tuo nome" : what == KB_BIKE ? "Bicicletta"
                  : what == KB_ACT ? "Nome" : "Rete");
    title_bar(root, title);

    s_kb_box = plain(root);
    lv_obj_set_pos(s_kb_box, 10, 42);
    lv_obj_set_size(s_kb_box, LCD_H_RES - 20, 38);
    lv_obj_add_style(s_kb_box, &theme_st_panel, 0);
    lv_obj_set_style_radius(s_kb_box, R_ROW, 0);
    lv_obj_set_style_bg_opa(s_kb_box, LV_OPA_COVER, 0);
    lv_obj_t *clip = plain(s_kb_box);
    lv_obj_set_pos(clip, 10, 6);
    lv_obj_set_size(clip, KB_TEXT_W + 4, 28);
    s_kb_text = lbl(clip, &lv_font_montserrat_18, &theme_st_text);
    lv_obj_set_pos(s_kb_text, 0, 2);
    s_kb_cur = plain(clip);
    lv_obj_set_size(s_kb_cur, 2, 20);
    lv_obj_set_y(s_kb_cur, 2);
    lv_obj_set_style_bg_color(s_kb_cur, theme_colors()->accent, 0);
    lv_obj_set_style_bg_opa(s_kb_cur, LV_OPA_COVER, 0);
    s_kb_line = plain(clip);
    lv_obj_set_height(s_kb_line, 3);
    lv_obj_set_y(s_kb_line, 24);
    lv_obj_set_style_bg_color(s_kb_line, theme_colors()->accent, 0);
    lv_obj_set_style_bg_opa(s_kb_line, LV_OPA_COVER, 0);
    s_kb_count = lbl(s_kb_box, &lv_font_montserrat_14, &theme_st_text);
    lv_obj_align(s_kb_count, LV_ALIGN_RIGHT_MID, -10, 0);

    static const char *const k_letters[9] = { ".,?!", "abc", "def", "ghi", "jkl", "mno", "pqrs", "tuv", "wxyz" };
    for (int i = 0; i < 9; i++) {
        char n[2] = { (char)('1' + i), 0 };
        lv_obj_t *b = kb_key(root, i % 3, i / 3, n, k_letters[i]);
        s_kb_let[i + 1] = lv_obj_get_child(b, 1);
        lv_obj_add_event_cb(b, kb_key_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)(i + 1));
        lv_obj_add_event_cb(b, kb_key_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)(i + 1));
    }
    lv_obj_t *mode = kb_key(root, 0, 3, "Abc", NULL);
    s_kb_mode = lv_obj_get_child(mode, 0);
    lv_obj_remove_style(s_kb_mode, &theme_st_text, 0);
    lv_obj_set_style_text_color(s_kb_mode, theme_colors()->accent, 0);
    lv_obj_add_event_cb(mode, kb_mode_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *zero = kb_key(root, 1, 3, "0", "spazio");
    s_kb_let[0] = lv_obj_get_child(zero, 1);
    lv_obj_add_event_cb(zero, kb_key_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)0);
    lv_obj_add_event_cb(zero, kb_key_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)0);
    lv_obj_t *del = kb_key(root, 2, 3, NULL, NULL);
    lv_obj_center(img(del, &ov_icon_backspace_22, theme_colors()->fg));
    lv_obj_add_event_cb(del, kb_back_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(del, kb_back_cb, LV_EVENT_LONG_PRESSED, NULL);
    lv_obj_add_event_cb(del, kb_back_cb, LV_EVENT_LONG_PRESSED_REPEAT, NULL);

    bool phone = what == KB_PASS || what == KB_SSID;
    if (phone) {
        lv_obj_t *t = ov_button(root, B_SOFT, NULL, "Telefono", BTN_H, receive_cb, NULL);
        lv_obj_set_pos(t, 10, PAGE_H - 52);
        lv_obj_set_width(t, 108);
    }
    lv_obj_t *ok = ov_button(root, B_MAIN, NULL, what == KB_SSID ? "Avanti" : "Salva", BTN_H, kb_save_cb, NULL);
    lv_obj_set_pos(ok, phone ? 123 : 10, PAGE_H - 52);
    lv_obj_set_width(ok, phone ? 107 : LCD_H_RES - 20);

    s_kb_timer = lv_timer_create(kb_wait_cb, OV_T9_WAIT_MS, NULL);
    lv_timer_pause(s_kb_timer);
    kb_show();
}

/* what to write: the current text is loaded first, the name as the lists show it (ov_tr_fit) */
static void kb_open_async(void *u)
{
    int arg = (int)(intptr_t)u, what = arg & 0xFF, idx = arg >> 8 & 0xFF;
    const char *now = "";
    size_t max = CFG_NAME_LEN - 1;
    bool ascii = false;
    uint8_t mode = OV_T9_ABC_FIRST;
    if (what == KB_RIDER) now = config_get()->name;
    else if (what == KB_BIKE) { const ov_bike_t *b = ov_bike(idx); max = OV_BIKE_NAME - 1; if (b) now = ov_tr_fit(b->name, max); }
    else if (what == KB_ACT) { const ov_profile_t *a = ov_profile(idx); max = OV_PROFILE_NAME - 1; if (a) now = ov_tr_fit(a->name, max); }
    else {
        ascii = true;
        max = what == KB_SSID ? 32 : OV_T9_MAX;
        if (what == KB_PASS && idx == KB_FOUND) mode = OV_T9_LOWER;   /* a network just found: s_kb_ssid is set */
        else if (what == KB_PASS) {   /* a saved network: its password is written again from scratch */
            const ov_wifi_net_t *n = ov_wifi_get(idx);
            if (!n) return;
            snprintf(s_kb_ssid, sizeof s_kb_ssid, "%s", n->ssid);
            mode = OV_T9_LOWER;
        }
    }
    ov_t9_init(&s_kb, now, max, ascii, l10n_current(), mode);
    push(kb_build, arg, NULL, kb_close);
}
static void kb_open_cb(lv_event_t *e) { lv_async_call(kb_open_async, lv_event_get_user_data(e)); }
#define KB_ARG(what, idx, pops) ((void *)(intptr_t)((what) | (idx) << 8 | (pops) << 16))

/* ready names, or one of your own: on the keyboard here, or from the phone */
static const char *const k_bike_names[] = { "La mia bici", "Bici di casa", "Bici da citt\xC3\xA0", "Bici da corsa", "Bici da viaggio",
                                            "Bici elettrica", "Bici di scorta" };
#define N_BIKE_NAMES ((int)(sizeof k_bike_names / sizeof k_bike_names[0]))

static void bike_name_cb(lv_event_t *e)
{
    int idx = s_st[s_depth - 1].arg, k = (int)(intptr_t)lv_event_get_user_data(e);
    ov_bikes_set_name(idx, k_bike_names[k]);
    lv_async_call(async_pop_rebuild, NULL);
}

static void bike_name_open_async(void *u) { push(bike_name_build, (int)(intptr_t)u, NULL, NULL); }
static void bike_name_open_cb(lv_event_t *e) { lv_async_call(bike_name_open_async, lv_event_get_user_data(e)); }

static void bike_name_build(lv_obj_t *root, int idx)
{
    const ov_bike_t *b = ov_bike(idx);
    if (!b) return;
    title_bar(root, "Bicicletta");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    val_row(list, "Scrivi un nome", NULL, "", kb_open_cb, KB_ARG(KB_BIKE, idx, 1));
    for (int k = 0; k < N_BIKE_NAMES; k++)
        row_mark(val_row(list, k_bike_names[k], NULL, "", bike_name_cb, (void *)(intptr_t)k),
                 !strcmp(b->name, k_bike_names[k]));
}

/* weight and wheel of a bike */
static void adjust_row(lv_obj_t *list, const char *const lab[4], const int d[4], lv_event_cb_t cb)
{
    lv_obj_t *steps = plain(list);
    lv_obj_set_size(steps, LV_PCT(100), 40);
    lv_obj_set_flex_flow(steps, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(steps, GAP_S, 0);
    for (int k = 0; k < 4; k++)
        lv_obj_set_width(ov_button(steps, B_SOFT, NULL, lab[k], BTN_H_SMALL, cb, (void *)(intptr_t)d[k]), 50);
}

static void bike_size(int idx, int wheel_d, int kg_d)
{
    const ov_bike_t *b = ov_bike(idx);
    if (!b) return;
    ov_bikes_set_size(idx, b->wheel_mm + wheel_d, b->kg10 + kg_d);
    config_bike_apply();
    lv_async_call(async_rebuild, NULL);
}

static void bike_kg_cb(lv_event_t *e) { bike_size(s_st[s_depth - 1].arg, 0, (int)(intptr_t)lv_event_get_user_data(e)); }
static void bike_mm_cb(lv_event_t *e) { bike_size(s_st[s_depth - 1].arg, (int)(intptr_t)lv_event_get_user_data(e), 0); }

static const struct { const char *name; uint16_t mm; } k_wheels[] = {
    { "700 x 25", 2105 }, { "700 x 28", 2136 }, { "700 x 32", 2155 }, { "700 x 40", 2200 },
    { "27.5 x 2.2", 2190 }, { "29 x 2.2", 2300 },
};

static void bike_wheel_cb(lv_event_t *e)
{
    int idx = s_st[s_depth - 1].arg;
    const ov_bike_t *b = ov_bike(idx);
    if (b) bike_size(idx, (int)(intptr_t)lv_event_get_user_data(e) - b->wheel_mm, 0);
}

static void bike_weight_build(lv_obj_t *root, int idx)
{
    const ov_bike_t *b = ov_bike(idx);
    if (!b) return;
    title_bar(root, "Peso della bici");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    lv_obj_t *v = lbl(list, &lv_font_montserrat_28, &theme_st_text);
    lv_label_set_text_fmt(v, "%d.%d kg", b->kg10 / 10, b->kg10 % 10);
    static const int d[4] = { -10, -1, 1, 10 };
    static const char *const t[4] = { "-1", "-0.1", "+0.1", "+1" };
    adjust_row(list, t, d, bike_kg_cb);
}

static void bike_wheel_build(lv_obj_t *root, int idx)
{
    const ov_bike_t *b = ov_bike(idx);
    if (!b) return;
    title_bar(root, "Ruote");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    lv_obj_t *v = lbl(list, &lv_font_montserrat_28, &theme_st_text);
    lv_label_set_text_fmt(v, "%d mm", b->wheel_mm);
    static const int d[4] = { -10, -1, 1, 10 };
    static const char *const t[4] = { "-10", "-1", "+1", "+10" };
    adjust_row(list, t, d, bike_mm_cb);
    for (int k = 0; k < (int)(sizeof k_wheels / sizeof k_wheels[0]); k++)
        row_mark(val_row(list, k_wheels[k].name, NULL, "", bike_wheel_cb, (void *)(intptr_t)k_wheels[k].mm), b->wheel_mm == k_wheels[k].mm);
    info(root, "La misura delle ruote \xC3\xA8 utilizzata per il sensore di velocit\xC3\xA0.");
}

static void bike_weight_async(void *u) { push(bike_weight_build, (int)(intptr_t)u, NULL, NULL); }
static void bike_weight_cb(lv_event_t *e) { lv_async_call(bike_weight_async, lv_event_get_user_data(e)); }
static void bike_wheel_async(void *u) { push(bike_wheel_build, (int)(intptr_t)u, NULL, NULL); }
static void bike_wheel_open_cb(lv_event_t *e) { lv_async_call(bike_wheel_async, lv_event_get_user_data(e)); }

static void bike_edit_build(lv_obj_t *root, int idx)
{
    const ov_bike_t *b = ov_bike(idx);
    if (!b) return;
    title_bar(root, b->name);
    bool draft = ov_bikes_is_draft(idx);
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H - (draft ? PIN_H : 0));
    if (draft) pinned_button(root, B_MAIN, NULL, "Salva", bike_save_cb, NULL);
    val_row(list, "Nome", NULL, b->name, bike_name_open_cb, (void *)(intptr_t)idx);
    char kg[16], mm[16];
    snprintf(kg, sizeof kg, "%d.%d kg", b->kg10 / 10, b->kg10 % 10);
    snprintf(mm, sizeof mm, "%d mm", b->wheel_mm);
    val_row(list, "Peso", NULL, kg, bike_weight_cb, (void *)(intptr_t)idx);
    val_row(list, "Ruote", NULL, mm, bike_wheel_open_cb, (void *)(intptr_t)idx);
}

/* ---- activity page ------------------------------------------------------------------- */

static lv_obj_t *s_act_sens, *s_act_sens_sub, *s_act_gps, *s_act_route_sub;

/* "name · length" of the route in use, or the empty answer */
static void act_route_text(char *out, size_t n)
{
    if (!route_loaded()) { snprintf(out, n, "Nessun percorso scelto"); return; }
    char rn[ROUTE_NAME_MAX];
    route_label(route_name(), rn, sizeof rn);
    if (config_get()->route_reverse && strlen(rn) < sizeof rn - 12) strcat(rn, ov_tr(" (inverso)"));
    char far[16];
    units_far(far, sizeof far, route_length_m(), 1);
    snprintf(out, n, "%s  \xC2\xB7  %s", rn, far);
}

/* "Nessun sensore" / "Nessuno collegato" / the kinds that are live, e.g. "Fascia cardio, Potenza" */
static void sens_summary(char *out, size_t n)
{
    int paired;
    int live = sensors_live(&paired);
    if (!paired) { snprintf(out, n, "Nessun sensore"); return; }
    if (!live) { snprintf(out, n, ov_tr("Nessuno collegato")); return; }
    out[0] = 0;
    for (int i = 0; i < config_get()->nsensors; i++) {
        bool l;
        sens_state(&config_get()->sensors[i], &l);
        if (!l) continue;
        const char *nm = sens_type_name(config_get()->sensors[i].dev_type);
        if (strlen(out) + strlen(nm) + 3 >= n) break;
        if (out[0]) strcat(out, ", ");
        strcat(out, nm);
    }
}

static void act_tick(void)
{
    int paired, live = sensors_live(&paired);
    char b[64];
    sens_summary(b, sizeof b);
    if (s_act_sens_sub && strcmp(lv_label_get_text(s_act_sens_sub), b)) lv_label_set_text(s_act_sens_sub, b);
    snprintf(b, sizeof b, "%d/%d", live, paired);
    if (s_act_sens && strcmp(lv_label_get_text(s_act_sens), b)) lv_label_set_text(s_act_sens, b);
    if (s_act_route_sub) {
        char r[ROUTE_NAME_MAX + 24];
        act_route_text(r, sizeof r);
        if (strcmp(lv_label_get_text(s_act_route_sub), r)) lv_label_set_text(s_act_route_sub, r);
    }
    gps_fix_t g;
    gps_get(&g);
    if (s_act_gps) {
        if (g.baud == 0) snprintf(b, sizeof b, "GPS: nessun dato");
        else if (g.valid) snprintf(b, sizeof b, ov_tr("GPS agganciato - %u satelliti"), g.sats_used);
        else snprintf(b, sizeof b, ov_tr("GPS in ricerca - %u satelliti"), g.sats_in_view);
        if (strcmp(lv_label_get_text(s_act_gps), b)) lv_label_set_text(s_act_gps, b);
    }
}

static void act_go_async(void *u)
{
    ov_profile_select((int)(intptr_t)u);
    ov_pages_close_all();
    if (s_start) s_start();
}

/* waiting for the GPS before the ride starts ("Cerco il GPS", design canvas): starts by itself at the first fix */
static int s_gps_profile;
static lv_obj_t *s_gps_sub;

static void gps_wait_tick(void)
{
    gps_fix_t g;
    gps_get(&g);
    if (g.valid) { lv_async_call(act_go_async, (void *)(intptr_t)s_gps_profile); return; }
    if (!s_gps_sub) return;
    char b[64];
    snprintf(b, sizeof b, ov_tr("%u %s \xC2\xB7 serve un cielo aperto"), g.sats_in_view, g.sats_in_view == 1 ? ov_tr("satellite") : ov_tr("satelliti"));
    if (strcmp(lv_label_get_text(s_gps_sub), b)) lv_label_set_text(s_gps_sub, b);
}

static void gps_go_cb(lv_event_t *e) { lv_async_call(act_go_async, lv_event_get_user_data(e)); }

static void gps_wait_close(void) { s_gps_sub = NULL; }

static void gps_wait_build(lv_obj_t *root, int profile)
{
    s_gps_profile = profile;
    title_bar(root, "GPS");
    lv_obj_t *c = plain(root);
    lv_obj_set_size(c, LCD_H_RES, 150);
    lv_obj_set_pos(c, 0, TITLE_H + 20);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(c, GAP_M, 0);
    img(c, &ov_icon_gps_14, theme_colors()->accent);
    lv_obj_t *t = lbl(c, &lv_font_montserrat_18, &theme_st_text);
    lv_label_set_text(t, "Cerco il GPS...");
    s_gps_sub = lbl(c, &lv_font_montserrat_12, &theme_st_muted);
    lv_obj_set_width(s_gps_sub, 200);
    lv_obj_set_style_text_align(s_gps_sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(s_gps_sub, "");
    lv_obj_t *b = ov_button(root, B_SOFT, NULL, "Inizia comunque", BTN_H, gps_go_cb, (void *)(intptr_t)profile);
    lv_obj_set_pos(b, 10, PAGE_H - 56);
    lv_obj_set_width(b, LCD_H_RES - 20);
    gps_wait_tick();
}

static void act_start_async(void *u)
{
    gps_fix_t g;
    gps_get(&g);
    if (g.valid) { act_go_async(u); return; }
    ov_profile_select((int)(intptr_t)u);   /* the page below shows the right activity while waiting */
    push(gps_wait_build, (int)(intptr_t)u, gps_wait_tick, gps_wait_close);
}
static void act_start_cb(lv_event_t *e) { lv_async_call(act_start_async, lv_event_get_user_data(e)); }

static void act_sens_async(void *u) { (void)u; ov_pages_open_sensors(); }
static void act_sens_cb(lv_event_t *e) { (void)e; lv_async_call(act_sens_async, NULL); }
static void act_route_async(void *u) { (void)u; push(routes_build, 1, NULL, routes_close); }
static void act_route_cb(lv_event_t *e) { (void)e; lv_async_call(act_route_async, NULL); }

static lv_obj_t *s_nav_sub;   /* subtitle label of the row nav_row just made */

static lv_obj_t *nav_row(lv_obj_t *parent, const lv_image_dsc_t *ic, uint32_t color, const char *title,
                         const char *sub, lv_event_cb_t cb, lv_obj_t **right_out, const char *right)
{
    lv_obj_t *r = plain(parent);
    lv_obj_set_size(r, LV_PCT(100), ROW_NAV_H);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_style(r, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(r, R_NAV, 0);
    lv_obj_set_style_pad_hor(r, PAD_H_S, 0);
    lv_obj_set_style_bg_color(r, theme_colors()->line, LV_STATE_PRESSED);
    flex_row(r, 10);
    lv_obj_t *dot = plain(r);
    lv_obj_set_size(dot, 30, 30);
    lv_obj_set_style_radius(dot, 9, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_center(img(dot, ic, lv_color_white()));
    s_nav_sub = card_text(r, title, sub, NULL);
    if (right) {
        lv_obj_t *rl = lbl(r, &lv_font_montserrat_12, &theme_st_muted);
        lv_label_set_text(rl, right);
        if (right_out) *right_out = rl;
    }
    img(r, &ov_icon_chev_17, theme_colors()->muted);
    lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, NULL);
    return r;
}

static void activity_build(lv_obj_t *root, int p)
{
    bool dark;
    uint32_t col = ov_home_profile_color(ov_profile(p)->color, &dark);
    lv_color_t fg = dark ? lv_color_hex(0x14181D) : lv_color_white();
    lv_obj_t *band = plain(root);
    lv_obj_set_size(band, LCD_H_RES, TITLE_H);   /* as thick as every other title bar */
    lv_obj_add_flag(band, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(band, lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(band, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(band, PAD_H, 0);
    flex_row(band, 10);
    img(band, &ov_icon_back_22, fg);
    lv_obj_t *n = lv_label_create(band);
    lv_obj_set_style_text_font(n, ui_font(&lv_font_montserrat_18), 0);
    lv_obj_set_style_text_color(n, fg, 0);
    lv_label_set_text(n, ov_profile(p)->name);
    lv_obj_set_flex_grow(n, 1);
    img(band, ov_home_profile_icon(ov_profile(p)->icon), fg);
    lv_obj_add_event_cb(band, back_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *col_box = plain(root);
    lv_obj_set_pos(col_box, 0, TITLE_H);
    lv_obj_set_size(col_box, LCD_H_RES, PAGE_H - TITLE_H - 74);
    lv_obj_set_flex_flow(col_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(col_box, 10, 0);
    lv_obj_set_style_pad_row(col_box, GAP, 0);
    int paired, live = sensors_live(&paired);
    char b[24];
    snprintf(b, sizeof b, "%d/%d", live, paired);
    nav_row(col_box, &ov_icon_sens_17, DISC_SENSOR, "Sensori", "", act_sens_cb, &s_act_sens, b);
    s_act_sens_sub = s_nav_sub;
    char rsub[ROUTE_NAME_MAX + 24];
    act_route_text(rsub, sizeof rsub);
    nav_row(col_box, &ov_icon_route_17, DISC_ROUTE, "Percorso", rsub, act_route_cb, NULL, NULL);
    s_act_route_sub = s_nav_sub;
    lv_obj_t *g = plain(col_box);
    lv_obj_set_size(g, LV_PCT(100), LV_SIZE_CONTENT);
    flex_row(g, 6);
    lv_obj_set_style_pad_left(g, 6, 0);
    img(g, &ov_icon_gps_14, theme_status(TS_GREEN));
    s_act_gps = lbl(g, &lv_font_montserrat_12, &theme_st_muted);
    lv_label_set_text(s_act_gps, "");
    act_tick();

    lv_obj_t *bt = plain(root);
    lv_obj_set_size(bt, LCD_H_RES, 64);
    lv_obj_set_pos(bt, 0, PAGE_H - 64);
    lv_obj_set_style_pad_hor(bt, PAD_H_S, 0);
    lv_obj_set_style_pad_bottom(bt, 10, 0);
    lv_obj_set_flex_flow(bt, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(bt, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    ov_button(bt, B_MAIN, &ov_icon_play_22, "Inizia", BTN_H_MAIN, act_start_cb, (void *)(intptr_t)p);
}

void ov_pages_open_activity(int p)
{
    if (p < 0 || p >= ov_profile_count()) return;
    push(activity_build, p, act_tick, NULL);
}

void ov_pages_forget_route(void)
{
    if (ride_mode() != RIDE_IDLE || !route_loaded()) return;
    config_get()->route[0] = 0;   /* memory only: no config_save() */
    route_clear();
}

static void route_off_ok(int unused)
{
    (void)unused;
    load_route(NULL, false);
}

void ov_pages_ask_remove_route(void)
{
    confirm("Rimuovere il percorso?", "Il percorso viene rimosso. La registrazione continua.", "Rimuovi", true, route_off_ok, 0);
}

void ov_pages_open_activity_fresh(int p)
{
    ov_pages_forget_route();
    ov_pages_open_activity(p);
}

/* ---- pause page ---------------------------------------------------------------------- */

static lv_obj_t *s_pause_lbl;

static void pause_tick(void)
{
    if (!s_pause_lbl) return;
    char t[24], b[48];
    field_value(FIELD_SESSION_TIME, t, sizeof t);
    snprintf(b, sizeof b, ov_tr("In pausa · %s"), t);
    if (strcmp(lv_label_get_text(s_pause_lbl), b)) lv_label_set_text(s_pause_lbl, b);
}

static void pause_resume_async(void *u) { (void)u; ride_resume(); ov_pages_close_all(); }
static void pause_resume_cb(lv_event_t *e) { (void)e; lv_async_call(pause_resume_async, NULL); }
static void pause_route_async(void *u) { (void)u; push(routes_build, 2, NULL, routes_close); }
static void pause_lock_cb(lv_event_t *e) { (void)e; ov_lock_set(true); }
static void pause_poi_async(void *u)
{
    (void)u;
    rebuild_top();   /* the tile shows the other icon */
}
static void pause_poi_cb(lv_event_t *e)
{
    (void)e;
    app_cfg_t *c = config_get();
    c->map_poi_hidden = !c->map_poi_hidden;
    config_save();
    lv_async_call(pause_poi_async, NULL);
}
static void pause_route_cb(lv_event_t *e) { (void)e; lv_async_call(pause_route_async, NULL); }
static void pause_end_async(void *u)
{
    (void)u;
    ov_pages_close_all();
    ui_show_end_ride_popup();   /* Salva / Scarta / Annulla, as with the hold of the ride key */
}
static void pause_end_cb(lv_event_t *e) { (void)e; lv_async_call(pause_end_async, NULL); }

#define PAUSE_TILE_H 50   /* two rows of icon tiles, the end and resume buttons and the title fit the page */
static lv_obj_t *tile(lv_obj_t *parent, const lv_image_dsc_t *ic, lv_event_cb_t cb)
{
    lv_obj_t *t = plain(parent);
    lv_obj_set_size(t, 1, PAUSE_TILE_H);
    lv_obj_set_flex_grow(t, 1);   /* the tiles of a row share its width */
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_style(t, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(t, R_BOX, 0);
    lv_obj_set_style_bg_color(t, theme_colors()->line, LV_STATE_PRESSED);
    lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(t, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(t, GAP_XS, 0);
    img(t, ic, theme_colors()->fg);
    lv_obj_add_event_cb(t, cb, LV_EVENT_CLICKED, NULL);
    return t;
}

static void sens_open_cb(lv_event_t *e) { (void)e; lv_async_call(act_sens_async, NULL); }

static void pause_build(lv_obj_t *root, int arg)
{
    (void)arg;
    lv_obj_t *col = list_area(root, 0, PAGE_H);
    lv_obj_set_style_pad_top(col, 10, 0);
    s_pause_lbl = lbl(col, &lv_font_montserrat_14, &theme_st_muted);
    lv_obj_set_width(s_pause_lbl, LV_PCT(100));
    lv_obj_set_style_text_align(s_pause_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(s_pause_lbl, "");
    pause_tick();
    /* end sits at the top, away from the thumb; resume at the bottom */
    lv_obj_t *e = ov_button(col, B_SOFT, &ov_icon_stop_22, "Termina la corsa", BTN_H_MAIN, pause_end_cb, NULL);
    lv_obj_set_style_text_color(lv_obj_get_child(e, 1), theme_status(TS_RED), 0);
    lv_obj_set_style_image_recolor(lv_obj_get_child(e, 0), theme_status(TS_RED), 0);
    lv_obj_t *gap = plain(col);
    lv_obj_set_size(gap, 1, 1);
    lv_obj_set_flex_grow(gap, 1);
    /* icons only, two and two */
    lv_obj_t *row = plain(col);
    lv_obj_set_size(row, LV_PCT(100), PAUSE_TILE_H);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, GAP, 0);
    tile(row, &ov_icon_route_22, pause_route_cb);
    tile(row, &ov_icon_sens_22, sens_open_cb);
    row = plain(col);
    lv_obj_set_size(row, LV_PCT(100), PAUSE_TILE_H);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, GAP, 0);
    tile(row, &ov_icon_lock_22, pause_lock_cb);
    bool poi_idle = !mapview_any_poi_on();   /* every point layer is off in the settings: nothing to hide, grey tile */
    lv_obj_t *pt = tile(row, config_get()->map_poi_hidden && !poi_idle ? &ov_icon_pinoff_22 : &ov_icon_pin_22, pause_poi_cb);
    if (poi_idle) {
        lv_obj_remove_flag(pt, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_image_recolor(lv_obj_get_child(pt, 0), theme_colors()->muted, 0);
    }
    ov_button(col, B_MAIN, &ov_icon_play_22, "Riprendi", BTN_H_MAIN, pause_resume_cb, NULL);
    lv_obj_set_style_pad_bottom(col, 10, 0);
}

void ov_pages_open_pause(void)
{
    if (s_depth) return;
    push(pause_build, 0, pause_tick, NULL);
}


/* ---- settings ---------------------------------------------------------------- */
/* The list of the design canvas ("Impostazioni"). Every row has its own page here;
 * the older c606-oss menu (menu.c) was removed on 2026-12-11 (copy kept outside the project). */

static void (*s_backlight_cb)(void);
void ov_pages_set_backlight_cb(void (*cb)(void)) { s_backlight_cb = cb; }

static void settings_build(lv_obj_t *root, int arg);
static void stepper_build(lv_obj_t *root, int id);
static void picker_build(lv_obj_t *root, int id);

/* a page popped: the one below shows the new values. rebuild_top() runs the close hook too, so it must not ask again */
static bool s_refreshing;
static void refresh_async(void *u)
{
    (void)u;
    s_refreshing = true;
    rebuild_top();
    s_refreshing = false;
}
static void wifi_nets_async(void *u);
static void page_closed(void) { if (!s_refreshing) lv_async_call(refresh_async, NULL); }

/* row with a title, a value and a chevron, no icon */
static lv_obj_t *val_row(lv_obj_t *parent, const char *title, const char *sub, const char *value, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *r = plain(parent);
    lv_obj_set_size(r, LV_PCT(100), sub ? ROW_H2 : ROW_H);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_style(r, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(r, R_ROW, 0);
    lv_obj_set_style_pad_hor(r, PAD_H, 0);
    lv_obj_set_style_bg_color(r, theme_colors()->line, LV_STATE_PRESSED);
    flex_row(r, 8);
    card_text(r, title, sub, NULL);
    lv_obj_t *vl = lbl(r, &lv_font_montserrat_12, &theme_st_muted);
    lv_label_set_text(vl, value);
    if (cb) {
        img(r, &ov_icon_chev_17, theme_colors()->muted);
        lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, ud);
    } else {
        lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE);   /* information only */
    }
    return r;
}

/* A title (line 0) or a subtitle (line 1) already in the language in use: as it is. Translated again, the German "Tempo"
 * (speed) would become "Zeit", because "Tempo" is also an Italian text. */
static void row_as_is(lv_obj_t *row, int line, const char *text)
{
    (lv_label_set_text)(lv_obj_get_child(lv_obj_get_child(row, 0), line), text);
}

static lv_obj_t *tog_row(lv_obj_t *parent, const char *title, bool on, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *r = plain(parent);
    lv_obj_set_size(r, LV_PCT(100), ROW_H);
    lv_obj_add_style(r, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(r, R_ROW, 0);
    lv_obj_set_style_pad_hor(r, PAD_H, 0);
    flex_row(r, 8);
    lv_obj_t *l = lbl(r, &lv_font_montserrat_14, &theme_st_text);
    lv_label_set_text(l, title);
    lv_obj_set_flex_grow(l, 1);
    lv_obj_t *sw = lv_switch_create(r);
    lv_obj_set_size(sw, 40, 22);
    lv_obj_set_style_bg_color(sw, theme_colors()->accent, LV_PART_INDICATOR | LV_STATE_CHECKED);
    if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, ud);
    return r;
}

static void note(lv_obj_t *parent, const char *text)
{
    lv_obj_t *l = lbl(parent, &lv_font_montserrat_12, &theme_st_muted);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_label_set_text(l, text);
}

/* values with a stepper page ------------------------------------------------ */
enum { ST_PAUSE_SPEED, ST_LAPS, ST_CLIMB_LEN, ST_CLIMB_GRAD, ST_WEIGHT, ST_HEIGHT, ST_BIRTH, ST_MAXHR, ST_LTHR, ST_FTP, ST_TZ, ST_AUTOLOCK, ST_SCREENOFF, ST_AUTOOFF, ST_RESTHR, ST_CLIMB_WARN, ST_GOAL_KM, ST_GOAL_MIN, ST_GOAL_ZONE, ST_CLIMB_GAIN, ST_DRINK, ST_EAT };

typedef struct {
    const char *title;
    int min, max, step;
} stepper_t;

static const stepper_t k_stepper[] = {
    [ST_PAUSE_SPEED] = {"Soglia di pausa", CFG_AUTO_PAUSE_MIN, CFG_AUTO_PAUSE_MAX, 5},
    [ST_LAPS] = {"Giri automatici", 0, CFG_LAP_MAX_M, CFG_LAP_STEP_M},
    [ST_CLIMB_LEN] = {"Lunghezza min.", CFG_CLIMB_LEN_MIN, CFG_CLIMB_LEN_MAX, 1},
    [ST_CLIMB_GRAD] = {"Pendenza minima", CFG_CLIMB_GRAD_MIN, CFG_CLIMB_GRAD_MAX, 5},
    [ST_WEIGHT] = {"Peso", CFG_WEIGHT_MIN_KG, CFG_WEIGHT_MAX_KG, 1},
    [ST_HEIGHT] = {"Altezza", CFG_HEIGHT_MIN_CM, CFG_HEIGHT_MAX_CM, 1},
    [ST_BIRTH] = {"Anno di nascita", CFG_BIRTH_MIN, CFG_BIRTH_MAX, 1},
    [ST_MAXHR] = {"FC massima", 0, CFG_HR_MAX, 1},
    [ST_LTHR] = {"Soglia FC", 0, CFG_HR_MAX, 1},
    [ST_FTP] = {"FTP", 0, CFG_FTP_MAX_W, 5},
    [ST_TZ] = {"Fuso orario", -12 * 60, 14 * 60, 30},
    [ST_AUTOLOCK] = {"Blocco schermo", 0, CFG_AUTOLOCK_MAX_S, 5},
    [ST_SCREENOFF] = {"Spegni schermo", 0, CFG_SCREEN_OFF_MAX_S, 15},
    [ST_AUTOOFF] = {"Spegni da solo", 0, CFG_AUTOOFF_MAX_MIN, 5},
    [ST_RESTHR] = {"FC a riposo", 0, CFG_REST_HR_MAX, 1},
    [ST_CLIMB_WARN] = {"Avviso a", CFG_CLIMB_WARN_MIN, CFG_CLIMB_WARN_MAX, 1},
    [ST_GOAL_KM] = {"Distanza", 5, 300, 5},
    [ST_GOAL_MIN] = {"Tempo", 5, 600, 5},
    [ST_GOAL_ZONE] = {"Zona cardio", 1, 5, 1},
    [ST_CLIMB_GAIN] = {"Dislivello min.", 0, CFG_CLIMB_GAIN_MAX, 1},
    [ST_DRINK] = {"Bere", 0, CFG_REMIND_MAX_MIN, CFG_REMIND_STEP_MIN},
    [ST_EAT] = {"Mangiare", 0, CFG_REMIND_MAX_MIN, CFG_REMIND_STEP_MIN},
};

/* id = ST_* | activity << 8; the activity values are read and written in the per-activity arrays */
static int st_get(int id)
{
    const app_cfg_t *c = config_get();
    int a = id >> 8;
    switch (id & 255) {
    case ST_PAUSE_SPEED: return ov_profile(a)->pause10;
    case ST_LAPS: return ov_profile(a)->lap_m;
    case ST_CLIMB_LEN: return c->climb_len_100m;
    case ST_CLIMB_WARN: return c->climb_warn_100m;
    case ST_CLIMB_GAIN: return c->climb_gain_10m;
    case ST_WEIGHT: return c->weight_kg;
    case ST_HEIGHT: return c->height_cm;
    case ST_BIRTH: return c->birth_year;
    case ST_MAXHR: return c->max_hr;
    case ST_LTHR: return c->lthr;
    case ST_FTP: return c->ftp_w;
    case ST_TZ: return c->tz_min;
    case ST_AUTOLOCK: return c->autolock_s;
    case ST_SCREENOFF: return c->screen_off_5s * 5;
    case ST_AUTOOFF: return c->autooff_min;
    case ST_RESTHR: return c->rest_hr;
    case ST_GOAL_KM: return c->goal_km;
    case ST_GOAL_MIN: return c->goal_min;
    case ST_GOAL_ZONE: return c->goal_zone;
    case ST_DRINK: return c->remind_min[OV_REMIND_DRINK];
    case ST_EAT: return c->remind_min[OV_REMIND_EAT];
    default: return c->climb_grad10;
    }
}

/* new values for an activity; they are in use at once when it is the current one */
static void act_values(int a, bool pause_on, uint8_t pause10, uint16_t lap_m)
{
    ov_profile_set_values(a, pause_on, pause10, lap_m);
    config_activity_apply(ov_profile_current());
}

static void st_set(int id, int v)
{
    app_cfg_t *c = config_get();
    int a = id >> 8;
    switch (id & 255) {
    case ST_PAUSE_SPEED: act_values(a, ov_profile(a)->pause_on, (uint8_t)v, ov_profile(a)->lap_m); break;
    case ST_LAPS: act_values(a, ov_profile(a)->pause_on, ov_profile(a)->pause10, (uint16_t)v); break;
    case ST_CLIMB_LEN: c->climb_len_100m = (uint8_t)v; break;
    case ST_CLIMB_WARN: c->climb_warn_100m = (uint8_t)v; break;
    case ST_CLIMB_GAIN: c->climb_gain_10m = (uint8_t)v; break;
    case ST_WEIGHT: c->weight_kg = (uint8_t)v; break;
    case ST_HEIGHT: c->height_cm = (uint8_t)v; break;
    case ST_BIRTH: c->birth_year = (uint16_t)v; break;
    case ST_MAXHR: c->max_hr = (uint8_t)v; break;
    case ST_LTHR: c->lthr = (uint8_t)v; break;
    case ST_FTP: c->ftp_w = (uint16_t)v; break;
    case ST_TZ: c->tz_min = (int16_t)v; break;
    case ST_AUTOLOCK: c->autolock_s = (uint8_t)v; break;
    case ST_SCREENOFF: c->screen_off_5s = (uint8_t)(v / 5); break;
    case ST_AUTOOFF: c->autooff_min = (uint8_t)v; break;
    case ST_RESTHR: c->rest_hr = (uint8_t)v; break;
    case ST_GOAL_KM: c->goal_km = (uint16_t)v; break;
    case ST_GOAL_MIN: c->goal_min = (uint16_t)v; break;
    case ST_GOAL_ZONE: c->goal_zone = (uint8_t)v; break;
    case ST_DRINK: c->remind_min[OV_REMIND_DRINK] = (uint8_t)v; break;
    case ST_EAT: c->remind_min[OV_REMIND_EAT] = (uint8_t)v; break;
    default: c->climb_grad10 = (uint8_t)v; break;
    }
    config_save();
}

static void st_text(int id, int v, char *b, size_t n)
{
    switch (id & 255) {
    case ST_PAUSE_SPEED: snprintf(b, n, "%.1f %s", units_conv("km/h", v / 10.0), tr(units_label("km/h"))); break;
    case ST_LAPS:
        if (!v) snprintf(b, n, "Spento");
        else units_far(b, n, v, config_get()->imperial ? 2 : v % 1000 ? 1 : 0);
        break;
    case ST_CLIMB_LEN:
        if (v >= 10) units_far(b, n, v * 100, 1);
        else units_near(b, n, v * 100);
        break;
    case ST_CLIMB_WARN: units_near(b, n, v * 100); break;
    case ST_CLIMB_GAIN: units_near(b, n, v * 10); break;
    case ST_SCREENOFF:
        if (!v) snprintf(b, n, "Mai");
        else if (v >= 60 && v % 60 == 0) snprintf(b, n, ov_tr("%d min"), v / 60);
        else snprintf(b, n, "%d s", v);
        break;
    case ST_AUTOOFF:
        if (v) snprintf(b, n, ov_tr("%d min"), v);
        else snprintf(b, n, "Mai");
        break;
    case ST_DRINK:
    case ST_EAT:
        if (v) snprintf(b, n, ov_tr("%d min"), v);
        else snprintf(b, n, "Spento");
        break;
    case ST_AUTOLOCK:
        if (v) snprintf(b, n, "%d s", v);
        else snprintf(b, n, "Spento");
        break;
    case ST_TZ: snprintf(b, n, "UTC%c%d:%02d", v < 0 ? '-' : '+', abs(v) / 60, abs(v) % 60); break;
    case ST_WEIGHT: snprintf(b, n, ov_tr("%d kg"), v); break;
    case ST_HEIGHT: snprintf(b, n, ov_tr("%d cm"), v); break;
    case ST_BIRTH: snprintf(b, n, "%d", v); break;
    case ST_GOAL_KM: units_far(b, n, v * 1000.0f, 0); break;
    case ST_GOAL_MIN:
        if (v < 60) snprintf(b, n, ov_tr("%d min"), v);
        else snprintf(b, n, "%d:%02d h", v / 60, v % 60);
        break;
    case ST_GOAL_ZONE: snprintf(b, n, ov_tr("Zona %d"), v); break;
    case ST_MAXHR:
        if (v) snprintf(b, n, "%d bpm", v);
        else snprintf(b, n, "Auto %d", health_max_hr());
        break;
    case ST_LTHR:
        if (v) snprintf(b, n, "%d bpm", v);
        else snprintf(b, n, "Auto %d", health_lthr());
        break;
    case ST_RESTHR:
        if (v) snprintf(b, n, "%d bpm", v);
        else snprintf(b, n, "Non impostata");
        break;
    case ST_FTP:
        if (v) snprintf(b, n, "%d W", v);
        else snprintf(b, n, "Non impostato");
        break;
    default: snprintf(b, n, "%d.%d %%", v / 10, v % 10); break;
    }
}

/* the big value of a stepper page: "Auto" alone, the estimate is on the row; "Not set" does not fit in every language */
static void st_text_big(int id, int v, char *b, size_t n)
{
    int k = id & 255;
    if (!v && (k == ST_MAXHR || k == ST_LTHR)) snprintf(b, n, "%s", ov_tr("Auto"));
    else if (!v && (k == ST_RESTHR || k == ST_FTP)) snprintf(b, n, "--");
    else if (k == ST_TZ) snprintf(b, n, "%c%d:%02d", v < 0 ? '-' : '+', abs(v) / 60, abs(v) % 60);   /* "UTC" does not fit */
    else st_text(id, v, b, n);
}

static lv_obj_t *s_st_value;
static int s_st_id;

static void st_step_cb(lv_event_t *e)
{
    const stepper_t *d = &k_stepper[s_st_id & 255];
    int v = st_get(s_st_id) + (int)(intptr_t)lv_event_get_user_data(e) * d->step;
    int kind = s_st_id & 255;
    if (kind == ST_MAXHR || kind == ST_LTHR) {   /* 0 = automatic, else a real value */
        int cur = st_get(s_st_id);
        if (cur == 0 && v > 0) v = CFG_HR_MIN;
        else if (v < CFG_HR_MIN) v = 0;
    } else if (kind == ST_RESTHR) {   /* 0 = not set, else a real value */
        int cur = st_get(s_st_id);
        if (cur == 0 && v > 0) v = CFG_REST_HR_MIN;
        else if (v < CFG_REST_HR_MIN) v = 0;
    } else if (kind == ST_FTP && v > 0 && v < 5) {
        v = 0;
    }
    if (v < d->min) v = d->min;
    if (v > d->max) v = d->max;
    st_set(s_st_id, v);
    char b[24];
    st_text_big(s_st_id, v, b, sizeof b);
    lv_label_set_text(s_st_value, b);
}

static void st_button(lv_obj_t *parent, const char *sym, int dir)
{
    lv_obj_t *b = plain(parent);
    lv_obj_set_size(b, 52, 52);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_style(b, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(b, R_CTRL, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, theme_colors()->line, 0);
    lv_obj_set_style_bg_color(b, theme_colors()->line, LV_STATE_PRESSED);
    lv_obj_t *l = lbl(b, &lv_font_montserrat_28, &theme_st_text);
    lv_label_set_text(l, sym);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, st_step_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)dir);
    lv_obj_add_event_cb(b, st_step_cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)dir);
}

static void stepper_build(lv_obj_t *root, int id)
{
    s_st_id = id;
    const stepper_t *d = &k_stepper[id & 255];
    title_bar(root, d->title);
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    lv_obj_t *box = plain(list);
    lv_obj_set_size(box, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_add_style(box, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, R_BOX, 0);
    lv_obj_set_style_pad_all(box, 12, 0);
    lv_obj_set_style_pad_row(box, GAP, 0);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *row = plain(box);
    lv_obj_set_size(row, LV_PCT(100), 60);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, GAP_XS, 0);
    st_button(row, "-", -1);
    s_st_value = lbl(row, &lv_font_montserrat_18, &theme_st_text);
    lv_obj_set_flex_grow(s_st_value, 1);
    lv_obj_set_style_text_align(s_st_value, LV_TEXT_ALIGN_CENTER, 0);
    char b[24];
    st_text_big(id, st_get(id), b, sizeof b);
    lv_label_set_text(s_st_value, b);
    st_button(row, "+", 1);
    if ((id & 255) == ST_PAUSE_SPEED) info(root, "Sotto questa velocità la corsa va in pausa da sola.");
}

static void step_async(void *u) { push(stepper_build, (int)(intptr_t)u, NULL, page_closed); }
static void step_cb(lv_event_t *e) { lv_async_call(step_async, lv_event_get_user_data(e)); }

/* choices ---------------------------------------------------------------------- */
enum { PK_THEME, PK_SEX, PK_ZONES, PK_TURNS, PK_LANG, PK_DIST, PK_CLOCK, PK_KEY_RIDE, PK_KEY_HOME = PK_KEY_RIDE + OV_KEY_COUNT,
       PK_KEY_MENU = PK_KEY_HOME + OV_KEY_COUNT, PK_COUNT = PK_KEY_MENU + OV_KEY_COUNT };   /* each PK_KEY_*: three, in the order of OV_KEY_* */

static int theme_choice(void)   /* 0 light, 1 dark, 2 follow the sun */
{
    if (config_get()->theme_auto) return 2;
    return config_get()->theme == THEME_LIGHT ? 0 : 1;
}

typedef struct {
    const char *title;
    int n;
    const char *name[LANG_COUNT > 4 ? LANG_COUNT : 4], *sub[LANG_COUNT > 4 ? LANG_COUNT : 4];
} picker_t;

/* the actions of the keys, by the value stored */
#define KEYS_RIDE KEYACT_COUNT, {"Nessuna azione", "Cambia pagina", "Pausa", "Giro"}, {NULL}
#define KEYS_HOME KEYHOME_COUNT, {"Nessuna azione", "Inizia corsa", "Spegni schermo", "Centro di controllo"}, {NULL}
#define KEYS_MENU KEYMENU_COUNT, {"Nessuna azione", "Indietro", "Vai alla Home", "Inizia corsa", "Spegni schermo"}, {NULL}
_Static_assert(KEYACT_COUNT == 4 && KEYHOME_COUNT == 4 && KEYMENU_COUNT == 5, "a name for every action");

static const picker_t k_picker[PK_COUNT] = {
    [PK_KEY_RIDE + OV_KEY_LEFT] = {"Tasto sinistro", KEYS_RIDE},
    [PK_KEY_RIDE + OV_KEY_RIGHT] = {"Tasto destro", KEYS_RIDE},
    [PK_KEY_RIDE + OV_KEY_POWER] = {"Tasto accensione", KEYS_RIDE},
    [PK_KEY_HOME + OV_KEY_LEFT] = {"Tasto sinistro", KEYS_HOME},
    [PK_KEY_HOME + OV_KEY_RIGHT] = {"Tasto destro", KEYS_HOME},
    [PK_KEY_HOME + OV_KEY_POWER] = {"Tasto accensione", KEYS_HOME},
    [PK_KEY_MENU + OV_KEY_LEFT] = {"Tasto sinistro", KEYS_MENU},
    [PK_KEY_MENU + OV_KEY_RIGHT] = {"Tasto destro", KEYS_MENU},
    [PK_KEY_MENU + OV_KEY_POWER] = {"Tasto accensione", KEYS_MENU},
    [PK_THEME] = {"Tema", 3, {"Chiaro", "Scuro", "Automatico"}, {NULL, NULL, NULL}},
    [PK_SEX] = {"Sesso", 2, {"Uomo", "Donna"}, {NULL, NULL}},
    [PK_ZONES] = {"Zone cardio", 2, {"% della FC massima", "% della soglia FC"}, {NULL, NULL}},
    [PK_LANG] = {"Lingua", LANG_COUNT, {NULL}, {NULL}},   /* names: l10n_name() */
    [PK_DIST] = {"Distanza", 2, {"Chilometri", "Miglia"}, {NULL, NULL}},
    [PK_CLOCK] = {"Formato ora", 2, {"24 ore", "12 ore"}, {NULL, NULL}},
    [PK_TURNS] = {"Indicazioni", 3, {"Spente", "Solo freccia", "Con nomi delle strade"}, {NULL, NULL, NULL}},
};

static uint8_t *pk_key(int kind)   /* the setting of a PK_KEY_*, NULL for the others */
{
    app_cfg_t *c = config_get();
    if (kind < PK_KEY_RIDE) return NULL;
    if (kind < PK_KEY_HOME) return &c->key_act[kind - PK_KEY_RIDE];
    if (kind < PK_KEY_MENU) return &c->key_home[kind - PK_KEY_HOME];
    return &c->key_menu[kind - PK_KEY_MENU];
}

static int pk_get(int kind)
{
    if (pk_key(kind)) return *pk_key(kind);
    switch (kind) {
    case PK_THEME: return theme_choice();
    case PK_SEX: return config_get()->sex;
    case PK_TURNS: return ov_nav_mode();
    case PK_LANG: return config_get()->language;
    case PK_DIST: return config_get()->imperial;
    case PK_CLOCK: return config_get()->clock12;
    default: return config_get()->hr_zone_mode;
    }
}

static void pk_set(int kind, int v)
{
    app_cfg_t *c = config_get();
    if (kind == PK_SEX) { c->sex = (uint8_t)v; }
    else if (kind == PK_ZONES) { c->hr_zone_mode = (uint8_t)v; }
    else if (kind == PK_LANG) {
        c->language = (uint8_t)v;
        l10n_set((language_t)v);   /* the menus of the older kind and the field names follow; these pages are in Italian */
        s_ride_stale = true;       /* the data pages keep their texts */
    }
    else if (kind == PK_DIST) { c->imperial = (uint8_t)v; }
    else if (kind == PK_CLOCK) { c->clock12 = (uint8_t)v; }
    else if (pk_key(kind)) { *pk_key(kind) = (uint8_t)v; }
    else if (kind == PK_TURNS) { ov_nav_set_mode((ov_nav_mode_t)v); return; }   /* kept by ov_nav */
    else if (v == 2) {
        c->theme_auto = 1;
        bool day;
        theme_id_t want = c->theme;
        if (sun_is_day(&day)) want = day ? THEME_LIGHT : THEME_DARK;
        if (want != theme_current()) theme_set(want);
    } else {
        c->theme_auto = 0;
        c->theme = v == 0 ? THEME_LIGHT : THEME_DARK;
        theme_set(c->theme);
    }
    config_save();
}

static void pick_async(void *u)   /* kind << 8 | choice */
{
    pk_set((int)(intptr_t)u >> 8, (int)(intptr_t)u & 255);
    rebuild_top();
}
static void pick_cb(lv_event_t *e) { lv_async_call(pick_async, lv_event_get_user_data(e)); }

/* "Indicazioni": every choice shows how the card would look instead of a sentence. */
static void turns_picker_build(lv_obj_t *list)
{
    int cur = pk_get(PK_TURNS);
    static const char *const name[3] = { "Spente", "Solo freccia", "Con nomi delle strade" };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *r = plain(list);
        lv_obj_set_size(r, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_style(r, &theme_st_panel, 0);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(r, R_ROW, 0);
        lv_obj_set_style_pad_hor(r, PAD_H, 0);
        lv_obj_set_style_pad_ver(r, 6, 0);
        lv_obj_set_style_pad_row(r, GAP_XS, 0);
        lv_obj_set_style_bg_color(r, theme_colors()->line, LV_STATE_PRESSED);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_COLUMN);
        lv_obj_t *top = plain(r);
        lv_obj_set_size(top, LV_PCT(100), 26);
        flex_row(top, 8);
        lv_obj_t *t = lbl(top, &lv_font_montserrat_14, &theme_st_text);
        lv_label_set_text(t, name[i]);
        lv_obj_set_flex_grow(t, 1);
        if (i == cur) {
            lv_obj_t *dot = plain(top);
            lv_obj_set_size(dot, 14, 14);
            lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(dot, theme_colors()->accent, 0);
            lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        }
        if (i == 1) ov_nav_preview(r, OV_NAV_ARROW, NULL, 0);
        if (i == 2) ov_nav_preview(r, OV_NAV_STREET, "Via Roma", 196);
        lv_obj_add_event_cb(r, pick_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(PK_TURNS << 8 | i));
    }
}

/* languages as listed: alphabetical by their own name, Cyrillic last (the enum order is stored in the config) */
static const uint8_t k_lang_order[] = { LANG_CS, LANG_DE, LANG_EN, LANG_ES, LANG_FR, LANG_IT, LANG_RU };
_Static_assert(sizeof k_lang_order == LANG_COUNT, "every language in the lists");

/* a long list opens with the chosen row on the screen */
static void show_row(lv_obj_t *list, lv_obj_t *row)
{
    lv_obj_update_layout(list);
    lv_obj_scroll_to_view(row, LV_ANIM_OFF);
}

static void picker_build(lv_obj_t *root, int kind)
{
    const picker_t *d = &k_picker[kind];
    title_bar(root, d->title);
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    if (kind == PK_TURNS) { turns_picker_build(list); return; }
    if (kind == PK_DIST) info(root, "Con le miglia la quota \xC3\xA8 in piedi.");
    if (kind == PK_THEME) info(root, "Automatico segue il sole: chiaro di giorno, scuro di notte.");
    int cur = pk_get(kind);
    lv_obj_t *chosen = NULL;
    for (int i = 0; i < d->n; i++) {
        int v = kind == PK_LANG ? k_lang_order[i] : i;
        lv_obj_t *r = val_row(list, kind == PK_LANG ? l10n_name((language_t)v) : d->name[v], d->sub[v], "", pick_cb, (void *)(intptr_t)(kind << 8 | v));
        lv_obj_t *chev = lv_obj_get_child(r, -1);
        if (v == cur) {   /* the chevron becomes a mark on the chosen row */
            chosen = r;
            lv_obj_delete(chev);
            lv_obj_t *dot = plain(r);
            lv_obj_set_size(dot, 14, 14);
            lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(dot, theme_colors()->accent, 0);
            lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        } else {
            lv_obj_add_flag(chev, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (kind == PK_LANG && chosen) show_row(list, chosen);
}

static void pick_open_async(void *u) { push(picker_build, (int)(intptr_t)u, NULL, page_closed); }
static void pick_open_cb(lv_event_t *e) { lv_async_call(pick_open_async, lv_event_get_user_data(e)); }

/* pages ------------------------------------------------------------------------- */
static void st_row(lv_obj_t *list, int id)
{
    char b[24];
    st_text(id, st_get(id), b, sizeof b);
    val_row(list, k_stepper[id & 255].title, NULL, b, step_cb, (void *)(intptr_t)id);
}

/* data pages: list, one page (layout + fields), layout choice, field choice ---------- */
static void page_edit_build(lv_obj_t *root, int page);
static void models_build(lv_obj_t *root, int page);
static void field_pick_build(lv_obj_t *root, int arg);
static void move_build(lv_obj_t *root, int page);

static const char *page_name(int page, char *b, size_t n)
{
    snprintf(b, n, ov_tr("Pagina %d"), page + 1);
    return b;
}

/* "Velocità · Distanza · Tempo" for the first widgets */
static void page_fields_text(const page_cfg_t *p, char *b, size_t n)
{
    b[0] = 0;
    for (int i = 0; i < p->n && i < 2; i++) {
        size_t l = strlen(b);
        snprintf(b + l, n - l, "%s%s", i ? " \xC2\xB7 " : "", field_name(p->w[i].field));
    }
}

static void models_open_async(void *u) { push(models_build, (int)(intptr_t)u, NULL, page_closed); }
static void models_open_cb(lv_event_t *e) { lv_async_call(models_open_async, lv_event_get_user_data(e)); }

/* ---- the data pages of one activity: the editor works on those of the activity it was opened from ---- */
static int s_pg_act = -1;                 /* activity whose pages the editor shows */
static page_cfg_t s_pg_copy[CFG_PAGES];   /* its pages while it is not the one in use */

static page_cfg_t s_cl;                   /* the climb page of that activity (index CFG_PAGES) */

static page_cfg_t *edit_page(int i)
{
    if (i == CFG_PAGES) return &s_cl;
    return (s_pg_act == ov_profile_current() ? config_get()->page : s_pg_copy) + i;
}

/* the pages of any activity: the ones in use, the stored ones or, without any, the factory ones */
static void pages_of(int act, page_cfg_t out[CFG_PAGES])
{
    if (act == ov_profile_current()) memcpy(out, config_get()->page, sizeof(page_cfg_t) * CFG_PAGES);
    else if (!ov_actpages_load(ov_profile(act)->id, out)) ov_actpages_factory(out);
}

static lv_timer_t *s_save_later;   /* a change not saved yet: pages_changed_soon() */

static void pages_changed(int page)
{
    if (s_save_later) { lv_timer_delete(s_save_later); s_save_later = NULL; }   /* it goes with this one */
    if (page == CFG_PAGES) ov_climbpage_save(ov_profile(s_pg_act)->id, &s_cl);
    else if (s_pg_act == ov_profile_current()) { s_ride_stale = true; config_save(); }
    else ov_actpages_save(ov_profile(s_pg_act)->id, s_pg_copy);
}

/* several taps in a row (the format) are one write to the eMMC: it waits until they stop, or the page closes */
#define SAVE_LATER_MS 1500
static void save_later_cb(lv_timer_t *t) { pages_changed((int)(intptr_t)lv_timer_get_user_data(t)); }

static void pages_changed_soon(int page)
{
    if (s_save_later) lv_timer_reset(s_save_later);
    else s_save_later = lv_timer_create(save_later_cb, SAVE_LATER_MS, (void *)(intptr_t)page);
    if (!s_save_later) pages_changed(page);
}

void ov_pages_save_now(void) { if (s_save_later) save_later_cb(s_save_later); }

#define EDIT_BAR_H 44   /* strip under the page with its controls, four areas in a row */
#define EDIT_KEY_W 60
static datapage_t s_dp_edit;

#define UNDO_STEPS 8
static page_cfg_t s_undo[UNDO_STEPS];   /* the page before each of the last changes, the newest last; lost on leaving the editor */
static int s_undo_n;
static bool s_undo_fmt;     /* the newest is a change of format of the chosen widget: more taps on Format belong to it */
static int s_sel = -1;      /* the chosen widget: yellow frame, and the strip acts on it; -1: none */
static uint8_t s_sel_fmt;   /* its format when it was chosen: always offered again, also one no longer in the list */
/* what the field picker chooses for: a widget's data (idx >= 0) or a new widget on the free cell (col,row) */
static struct { int page, idx, col, row; } s_pick;

static bool page_same(const page_cfg_t *a, const page_cfg_t *b)
{
    return a->enabled == b->enabled && a->n == b->n && !memcmp(a->w, b->w, sizeof(grid_widget_t) * a->n);
}

/* the page changed: the undo arrow can go back to `was` */
static void undo_note(const page_cfg_t *was, const page_cfg_t *now)
{
    s_undo_fmt = false;
    if (page_same(was, now)) return;
    if (s_undo_n == UNDO_STEPS) memmove(s_undo, s_undo + 1, sizeof s_undo[0] * --s_undo_n);   /* the oldest goes */
    s_undo[s_undo_n++] = *was;
}

static void field_pick_async(void *u) { (void)u; push(field_pick_build, s_pick.page, NULL, page_closed); }

static void edit_cell_cb(datapage_t *dp, int cell, void *ctx)
{
    (void)dp;
    int page = (int)(intptr_t)ctx, was = s_sel;
    s_sel = -1;
    s_undo_fmt = false;
    if (cell < 0) {   /* a free cell: pick the data of a new widget */
        int k = -1 - cell;
        s_pick.page = page; s_pick.idx = -1; s_pick.col = k % GRID_COLS; s_pick.row = k / GRID_COLS;
        lv_async_call(field_pick_async, NULL);
    } else if (edit_page(page)->w[cell].field == FIELD_NONE) {   /* the "+" of a model: straight to the data too */
        s_pick.page = page; s_pick.idx = cell;
        lv_async_call(field_pick_async, NULL);
    } else {
        if (cell != was) { s_sel = cell; s_sel_fmt = edit_page(page)->w[cell].fmt; }   /* a second tap lets it go */
        lv_async_call(async_rebuild, NULL);
    }
}

/* the strip under the page */
static lv_obj_t *edit_bar(lv_obj_t *root)
{
    lv_obj_t *bar = plain(root);
    lv_obj_set_pos(bar, 0, PAGE_H - EDIT_BAR_H);
    lv_obj_set_size(bar, LCD_H_RES, EDIT_BAR_H);
    lv_obj_add_style(bar, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_color(bar, theme_colors()->line, 0);
    return bar;
}

/* one area of the strip: all of it takes the tap; no cb: dimmed */
static lv_obj_t *edit_key(lv_obj_t *bar, int slot, const lv_image_dsc_t *ic, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = plain(bar);
    lv_obj_set_pos(b, slot * EDIT_KEY_W, 0);
    lv_obj_set_size(b, EDIT_KEY_W, EDIT_BAR_H - 1);
    if (ic) lv_obj_center(img(b, ic, theme_colors()->fg));
    if (cb) {
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
        lv_obj_set_style_bg_color(b, theme_colors()->line, LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    } else {
        lv_obj_set_style_opa(b, LV_OPA_40, 0);
    }
    return b;
}

/* the same with a word under the icon, when the word fits the area in this language */
static lv_obj_t *edit_key_word(lv_obj_t *bar, int slot, const lv_image_dsc_t *ic, const char *word, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = edit_key(bar, slot, ic, cb, ud);
    lv_obj_t *l = lbl(b, &lv_font_montserrat_12, &theme_st_text);
    lv_label_set_text(l, word);
    lv_obj_update_layout(l);
    if (lv_obj_get_width(l) > EDIT_KEY_W - 2) {
        lv_obj_delete(l);
    } else {
        lv_obj_align(lv_obj_get_child(b, 0), LV_ALIGN_TOP_MID, 0, 4);
        lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -2);
    }
    return b;
}

static void page_edit_close(void)
{
    if (!s_in_rebuild) ov_pages_save_now();
    datapage_delete(&s_dp_edit);
    page_closed();
}

static void page_en_cb(lv_event_t *e)
{
    int page = (int)(intptr_t)lv_event_get_user_data(e);
    page_cfg_t *p = edit_page(page), was = *p;
    p->enabled = !p->enabled;
    undo_note(&was, p);
    pages_changed(page);
    lv_async_call(async_rebuild, NULL);   /* the undo arrow follows */
}

static void undo_cb(lv_event_t *e)
{
    int page = (int)(intptr_t)lv_event_get_user_data(e);
    if (!s_undo_n) return;
    *edit_page(page) = s_undo[--s_undo_n];
    s_undo_fmt = false;
    pages_changed(page);
    lv_async_call(async_rebuild, NULL);
}

/* the left key lets the chosen widget go before it leaves the page; false: nothing was chosen */
static bool edit_deselect(void)
{
    if (!s_depth || s_st[s_depth - 1].build != page_edit_build || s_sel < 0) return false;
    s_sel = -1;
    rebuild_top();
    return true;
}

/* ---- the strip of the chosen widget: data, format, move, delete ---- */

static void sel_data_cb(lv_event_t *e)
{
    if (s_sel < 0) return;
    s_pick.page = (int)(intptr_t)lv_event_get_user_data(e);
    s_pick.idx = s_sel;
    lv_async_call(field_pick_async, NULL);
}

/* each tap: the next format that fits where the widget stands, then again from the first */
static void sel_format_cb(lv_event_t *e)
{
    int page = (int)(intptr_t)lv_event_get_user_data(e);
    page_cfg_t *p = edit_page(page);
    if (s_sel < 0 || s_sel >= p->n) return;
    const grid_widget_t *g = &p->w[s_sel];
    int f = grid_next_fmt(p, s_sel, field_offers(g->field) | GRID_BIT(s_sel_fmt));
    if (f < 0) { ui_toast_icon(UI_TOAST_INFO, "Libera spazio accanto"); return; }
    page_cfg_t was = *p;
    if (grid_set_format(p, s_sel, f)) {
        if (!s_undo_fmt) {
            undo_note(&was, p);
            s_undo_fmt = true;
        } else if (page_same(p, &s_undo[s_undo_n - 1])) {   /* all the way round: nothing to undo */
            s_undo_n--;
            s_undo_fmt = false;
        }
        pages_changed_soon(page);
    }
    lv_async_call(async_rebuild, NULL);
}

static void sel_move_async(void *u) { push(move_build, (int)(intptr_t)u, NULL, page_edit_close); }
static void sel_move_cb(lv_event_t *e) { lv_async_call(sel_move_async, lv_event_get_user_data(e)); }

static void sel_delete_cb(lv_event_t *e)
{
    int page = (int)(intptr_t)lv_event_get_user_data(e);
    page_cfg_t *p = edit_page(page), was = *p;
    grid_remove(p, s_sel);
    undo_note(&was, p);
    s_sel = -1;
    pages_changed(page);
    lv_async_call(async_rebuild, NULL);
}

/* The page itself, as it looks in a ride, with a strip of controls under it. A tap on a widget chooses it and the strip
 * becomes its own, a tap on a free cell ("+") picks the data of a new widget. */
static void page_edit_build(lv_obj_t *root, int page)
{
    page_cfg_t *p = edit_page(page);
    datapage_set_edit(&s_dp_edit, true);
    datapage_set_click_cb(&s_dp_edit, edit_cell_cb, (void *)(intptr_t)page);
    datapage_build(&s_dp_edit, root, p, 0, 0, LCD_H_RES, PAGE_H - EDIT_BAR_H);
    datapage_refresh(&s_dp_edit);

    void *ud = (void *)(intptr_t)page;
    lv_obj_t *bar = edit_bar(root);
    if (s_sel >= p->n) s_sel = -1;
    if (s_sel >= 0) {
        datapage_highlight(&s_dp_edit, s_sel);
        edit_key_word(bar, 0, &ov_icon_edit_22, "Dato", sel_data_cb, ud);
        edit_key_word(bar, 1, &ov_icon_resize_22, "Formato", sel_format_cb, ud);
        edit_key_word(bar, 2, &ov_icon_move_22, "Sposta", grid_places(p, s_sel) ? sel_move_cb : NULL, ud);
        lv_obj_t *del = edit_key(bar, 3, &ov_icon_trash_22, sel_delete_cb, ud);
        lv_obj_set_style_image_recolor(lv_obj_get_child(del, 0), theme_status(TS_RED), 0);
        return;
    }
    edit_key(bar, 0, &ov_icon_back_22, back_cb, NULL);
    edit_key(bar, 1, &ov_icon_undo_32, s_undo_n ? undo_cb : NULL, ud);

    lv_obj_t *q4 = plain(edit_key(bar, 2, NULL, models_open_cb, ud));   /* four little squares: the models */
    lv_obj_set_size(q4, 22, 22);
    lv_obj_center(q4);
    for (int i = 0; i < 4; i++) {
        lv_obj_t *q = plain(q4);
        lv_obj_set_size(q, 9, 9);
        lv_obj_set_pos(q, (i % 2) * 13, (i / 2) * 13);
        lv_obj_set_style_radius(q, 2, 0);
        lv_obj_set_style_bg_color(q, theme_colors()->accent, 0);
        lv_obj_set_style_bg_opa(q, LV_OPA_COVER, 0);
    }

    lv_obj_t *sw = lv_switch_create(edit_key(bar, 3, NULL, page_en_cb, ud));
    lv_obj_set_size(sw, 40, 22);
    lv_obj_remove_flag(sw, LV_OBJ_FLAG_CLICKABLE);   /* the area around it takes the tap */
    lv_obj_set_style_bg_color(sw, theme_colors()->accent, LV_PART_INDICATOR | LV_STATE_CHECKED);
    if (p->enabled) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_center(sw);
}

/* ---- move: the page without the widget, a yellow frame where it was, and lit the places it can go to: free cells, and
 * widgets of the same format to swap with ---- */
static page_cfg_t s_mv;

static void move_cell_cb(datapage_t *dp, int cell, void *ctx)
{
    (void)dp;
    int page = (int)(intptr_t)ctx, k = -1 - cell;
    page_cfg_t *p = edit_page(page), t = *p;
    int col = cell >= 0 ? s_mv.w[cell].col : k % GRID_COLS, row = cell >= 0 ? s_mv.w[cell].row : k / GRID_COLS;
    if (!grid_place(&t, s_sel, col, row)) { ui_toast_icon(UI_TOAST_INFO, "Non entra qui"); return; }
    if (!page_same(p, &t)) {   /* the same: put back where it was */
        undo_note(p, &t);
        *p = t;
        pages_changed(page);
    }
    lv_async_call(async_pop, NULL);
}

static void move_build(lv_obj_t *root, int page)
{
    page_cfg_t *p = edit_page(page);
    if (s_sel < 0 || s_sel >= p->n) return;
    uint16_t places = grid_places(p, s_sel);
    s_mv = *p;
    grid_remove(&s_mv, s_sel);
    datapage_set_edit(&s_dp_edit, true);
    datapage_set_click_cb(&s_dp_edit, move_cell_cb, (void *)(intptr_t)page);
    datapage_build(&s_dp_edit, root, &s_mv, 0, 0, LCD_H_RES, PAGE_H - EDIT_BAR_H);
    datapage_refresh(&s_dp_edit);
    for (int i = 0; i < s_dp_edit.ncells; i++) {
        int col = i < s_mv.n ? s_mv.w[i].col : s_dp_edit.cell[i].col, row = i < s_mv.n ? s_mv.w[i].row : s_dp_edit.cell[i].row;
        if (!(places & (1u << (row * GRID_COLS + col)))) continue;
        lv_obj_t *hl = plain(s_dp_edit.cell[i].box);
        lv_obj_set_size(hl, LV_PCT(100), LV_PCT(100));
        lv_obj_set_style_border_width(hl, 2, 0);
        lv_obj_set_style_border_color(hl, theme_colors()->accent, 0);
        lv_obj_set_style_bg_color(hl, theme_colors()->accent, 0);
        lv_obj_set_style_bg_opa(hl, LV_OPA_20, 0);
    }
    int x, y, w, h;
    grid_rect(&p->w[s_sel], LCD_H_RES, PAGE_H - EDIT_BAR_H, &x, &y, &w, &h);
    lv_obj_t *was = plain(s_dp_edit.cont);
    lv_obj_set_pos(was, x, y);
    lv_obj_set_size(was, w, h);
    lv_obj_set_style_border_width(was, 3, 0);
    lv_obj_set_style_border_color(was, theme_colors()->sel, 0);
    lv_obj_t *bar = edit_bar(root);
    edit_key(bar, 0, &ov_icon_back_22, back_cb, NULL);
    lv_obj_t *hint = lbl(bar, &lv_font_montserrat_12, &theme_st_text);
    lv_label_set_text(hint, "Tocca dove metterlo");
    lv_obj_align(hint, LV_ALIGN_LEFT_MID, EDIT_KEY_W, 0);
}

static void page_edit_open(int page)
{
    s_sel = -1;
    s_undo_n = 0;
    s_undo_fmt = false;
    push(page_edit_build, page, NULL, page_edit_close);
}

static void pages_set_async_page(void *u) { page_edit_open((int)(intptr_t)u); }
static void page_open_cb(lv_event_t *e) { lv_async_call(pages_set_async_page, lv_event_get_user_data(e)); }

static void pages_copy_open_cb(lv_event_t *e);

/* ---- order: every page with an arrow up and one down, a tap swaps it with its neighbour ---- */
static int s_moved = -1;    /* the page moved last: yellow frame, so that the eye follows it */

static void order_cb(lv_event_t *e)
{
    int ud = (int)(intptr_t)lv_event_get_user_data(e), from = ud >> 1, to = from + (ud & 1 ? 1 : -1);
    if (to < 0 || to >= CFG_PAGES) return;
    page_cfg_t t = *edit_page(from);
    *edit_page(from) = *edit_page(to);
    *edit_page(to) = t;
    s_moved = to;
    pages_changed_soon(0);
    lv_async_call(async_rebuild, NULL);
}

static void order_key(lv_obj_t *row, int page, bool down)
{
    lv_obj_t *b = plain(row);
    lv_obj_set_size(b, 42, LV_PCT(100));
    lv_obj_t *i = img(b, &ov_icon_chev_17, theme_colors()->fg);
    lv_image_set_rotation(i, down ? 900 : 2700);
    lv_obj_center(i);
    if (page == (down ? CFG_PAGES - 1 : 0)) {
        lv_obj_set_style_opa(b, LV_OPA_40, 0);
        return;
    }
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, order_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(page << 1 | down));
    lv_obj_set_style_radius(b, R_ROW, 0);
    lv_obj_set_style_bg_color(b, theme_colors()->line, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
}

static void order_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Riordina");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    lv_obj_set_style_pad_row(list, GAP_XS, 0);   /* all the pages in sight */
    lv_obj_set_style_pad_top(list, GAP_XS, 0);
    lv_obj_set_style_pad_bottom(list, 0, 0);
    for (int i = 0; i < CFG_PAGES; i++) {
        const page_cfg_t *p = edit_page(i);
        char nb[24], fb[96], sub[128];
        page_fields_text(p, fb, sizeof fb);
        if (p->enabled) snprintf(sub, sizeof sub, "%s", fb);
        else snprintf(sub, sizeof sub, "%s%s%s", ov_tr("Spenta"), fb[0] ? " \xC2\xB7 " : "", fb);
        lv_obj_t *r = plain(list);
        lv_obj_set_size(r, LV_PCT(100), ROW_H);
        lv_obj_add_style(r, &theme_st_panel, 0);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(r, R_ROW, 0);
        lv_obj_set_style_pad_left(r, PAD_H, 0);
        if (i == s_moved) {   /* an outline takes no room: the texts do not shift */
            lv_obj_set_style_outline_width(r, 2, 0);
            lv_obj_set_style_outline_color(r, theme_colors()->sel, 0);
        }
        flex_row(r, 0);
        card_text(r, page_name(i, nb, sizeof nb), "", NULL);
        row_as_is(r, 1, sub);
        order_key(r, i, false);
        order_key(r, i, true);
    }
}

static void order_close(void)
{
    if (s_in_rebuild) return;
    ov_pages_save_now();
    page_closed();   /* the list below shows the new order */
}

static void order_open_async(void *u) { (void)u; s_moved = -1; push(order_build, 0, NULL, order_close); }
static void order_open_cb(lv_event_t *e) { (void)e; lv_async_call(order_open_async, NULL); }

static void pages_set_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Pagine dati");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    for (int i = 0; i < CFG_PAGES; i++) {
        page_cfg_t *p = edit_page(i);
        char nb[24], fb[96], cnt[8];
        int cells = p->n;
        snprintf(cnt, sizeof cnt, "%d", cells);
        const char *sub;
        if (!p->enabled) sub = "Spenta";
        else { page_fields_text(p, fb, sizeof fb); sub = fb; }
        lv_obj_t *r = val_row(list, page_name(i, nb, sizeof nb), sub, cells ? cnt : "", page_open_cb, (void *)(intptr_t)i);
        if (p->enabled) row_as_is(r, 1, fb);
    }
    val_row(list, "Riordina", "Cambia l'ordine", "", order_open_cb, NULL);
    if (ov_profile_count() > 1) val_row(list, "Copia da...", "Da un'altra attivit\xC3\xA0", "", pages_copy_open_cb, NULL);
    info(root, "Le pagine dati valgono solo per questa attivit\xC3\xA0.");
}

/* "Copia da...": the pages of another activity replace these, after the rider confirms */
static void pages_copy_ok(int src_act)
{
    page_cfg_t src[CFG_PAGES];
    pages_of(src_act, src);
    memcpy(edit_page(0), src, sizeof src);
    pages_changed(0);
    pop();
    rebuild_top();
    ui_toast_icon(UI_TOAST_OK, "Pagine copiate");
}

static void pages_copy_pick_async(void *u)
{
    static char msg[96];
    snprintf(msg, sizeof msg, ov_tr("Le pagine di %s prendono il posto di queste."), ov_profile((int)(intptr_t)u)->name);
    confirm("Sostituire le pagine?", msg, "Copia", true, pages_copy_ok, (int)(intptr_t)u);
}
static void pages_copy_pick_cb(lv_event_t *e) { lv_async_call(pages_copy_pick_async, lv_event_get_user_data(e)); }

static void pages_copy_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Copia da...");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    for (int i = 0; i < ov_profile_count(); i++) {
        if (i != s_pg_act) val_row(list, ov_profile(i)->name, NULL, "", pages_copy_pick_cb, (void *)(intptr_t)i);
    }
}

static void pages_copy_open_async(void *u) { (void)u; push(pages_copy_build, 0, NULL, NULL); }
static void pages_copy_open_cb(lv_event_t *e) { (void)e; lv_async_call(pages_copy_open_async, NULL); }

/* Settings > Activities > one > Data pages: the pages of that activity only */
static void pages_menu_async(void *u)
{
    s_pg_act = (int)(intptr_t)u;
    if (s_pg_act != ov_profile_current()) pages_of(s_pg_act, s_pg_copy);
    push(pages_set_build, 0, NULL, NULL);
}
static void pages_menu_cb(lv_event_t *e) { lv_async_call(pages_menu_async, lv_event_get_user_data(e)); }

/* ---- the climb page of one activity: Settings > Activities > one > Climb page ---- */
static void climb_edit_async(void *u) { (void)u; page_edit_open(CFG_PAGES); }
static void climb_edit_cb(lv_event_t *e) { (void)e; lv_async_call(climb_edit_async, NULL); }

static void climb_copy_ok(int src_act)
{
    if (src_act < 0) ov_climbpage_factory(&s_cl);
    else if (!ov_climbpage_load(ov_profile(src_act)->id, &s_cl)) ov_climbpage_factory(&s_cl);
    pages_changed(CFG_PAGES);
    if (src_act >= 0) pop();   /* back from the list of activities; a reset stays on the menu */
    rebuild_top();
}

static void climb_reset_async(void *u)
{
    (void)u;
    confirm("Ripristinare la pagina?", "La pagina salita torna al layout iniziale.", "Ripristina", true, climb_copy_ok, -1);
}
static void climb_reset_cb(lv_event_t *e) { (void)e; lv_async_call(climb_reset_async, NULL); }

static void climb_copy_pick_async(void *u)
{
    static char msg[96];
    snprintf(msg, sizeof msg, ov_tr("La pagina salita di %s prende il posto di questa."), ov_profile((int)(intptr_t)u)->name);
    confirm("Sostituire la pagina?", msg, "Copia", true, climb_copy_ok, (int)(intptr_t)u);
}
static void climb_copy_pick_cb(lv_event_t *e) { lv_async_call(climb_copy_pick_async, lv_event_get_user_data(e)); }

static void climb_copy_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Copia da...");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    for (int i = 0; i < ov_profile_count(); i++) {
        if (i != s_pg_act) val_row(list, ov_profile(i)->name, NULL, "", climb_copy_pick_cb, (void *)(intptr_t)i);
    }
}
static void climb_copy_open_async(void *u) { (void)u; push(climb_copy_build, 0, NULL, NULL); }
static void climb_copy_open_cb(lv_event_t *e) { (void)e; lv_async_call(climb_copy_open_async, NULL); }

static void climb_menu_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Pagina salita");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    val_row(list, "Modifica", "Layout e dati", "", climb_edit_cb, NULL);
    if (ov_profile_count() > 1) val_row(list, "Copia da...", "Da un'altra attivit\xC3\xA0", "", climb_copy_open_cb, NULL);
    val_row(list, "Ripristina predefinita", "Layout di fabbrica", "", climb_reset_cb, NULL);
    info(root, "Compare solo se il percorso ha salite. Vale solo per questa attivit\xC3\xA0.");
}

static void climb_menu_async(void *u)
{
    s_pg_act = (int)(intptr_t)u;
    if (!ov_climbpage_load(ov_profile(s_pg_act)->id, &s_cl)) ov_climbpage_factory(&s_cl);
    push(climb_menu_build, 0, NULL, NULL);
}
static void climb_menu_cb(lv_event_t *e) { lv_async_call(climb_menu_async, lv_event_get_user_data(e)); }

/* models: where to start a page; the data it has stays, in reading order, where a model has a place for it, and the
 * usual data take the places left */
static void model_set_cb(lv_event_t *e)
{
    int v = (int)(intptr_t)lv_event_get_user_data(e);   /* page << 8 | model */
    page_cfg_t *pg = edit_page(v >> 8), was = *pg;
    uint8_t vals[GRID_MAX_WIDGETS];
    int nv = 0;
    for (int i = 0; i < pg->n; i++) {
        uint8_t f = pg->w[i].field;
        if (f != FIELD_NONE && !field_unique(f)) vals[nv++] = f;
    }
    ov_model_apply(v & 255, pg, vals, nv);
    undo_note(&was, pg);
    pages_changed(v >> 8);
    lv_async_call(async_pop, NULL);
}

static void models_build(lv_obj_t *root, int page)
{
    title_bar(root, "Modelli");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    lv_obj_t *hint = lbl(list, &lv_font_montserrat_12, &theme_st_muted);
    lv_obj_set_width(hint, LV_PCT(100));
    lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
    lv_label_set_text(hint, "Parti da un modello, poi cambia tutto.");
    lv_obj_t *grid = plain(list);
    lv_obj_set_size(grid, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(grid, GAP, 0);
    for (int m = 0; m < grid_model_count(); m++) {
        page_cfg_t pic = { 0 };
        grid_model_apply(m, &pic, NULL, 0, FIELD_MAP, FIELD_CLIMB_PROFILE);
        lv_obj_t *it = plain(grid);
        lv_obj_set_size(it, GRID_MODEL_W, 100);   /* three in a row */
        lv_obj_add_flag(it, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_flex_flow(it, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(it, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(it, 3, 0);
        lv_obj_add_event_cb(it, model_set_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(page << 8 | m));
        lv_obj_t *box = plain(it);   /* the model drawn on the 2 x 5 grid */
        lv_obj_set_size(box, 62, 63);
        lv_obj_add_style(box, &theme_st_panel, 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(box, 8, 0);
        lv_obj_set_style_border_width(box, 1, 0);
        lv_obj_set_style_border_color(box, theme_colors()->line, 0);
        for (int i = 0; i < pic.n; i++) {
            const grid_widget_t *g = &pic.w[i];
            lv_obj_t *r = plain(box);
            lv_obj_set_pos(r, 4 + g->col * 27 + 1, 4 + g->row * 11 + 1);
            lv_obj_set_size(r, grid_fmt_cols(g->fmt) * 27 - 2, grid_fmt_rows(g->fmt) * 11 - 2);
            lv_obj_set_style_radius(r, 2, 0);
            lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(r, g->field ? theme_colors()->accent : theme_colors()->line, 0);
            if (g->field) lv_obj_set_style_bg_opa(r, LV_OPA_50, 0);
        }
        lv_obj_t *nm = lbl(it, &lv_font_montserrat_12, &theme_st_text);
        lv_obj_set_width(nm, LV_PCT(100));
        lv_label_set_long_mode(nm, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(nm, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_text(nm, grid_model_name(m));
    }
}

static void field_group_build(lv_obj_t *root, int group);

/* chosen: back to the page, over the groups */
static void pick_done(void *u)
{
    if (s_depth && s_st[s_depth - 1].build == field_group_build) pop();
    async_pop(u);
}

/* the widget goes, its cells are free: back to the page */
static void field_remove(void)
{
    page_cfg_t *p = edit_page(s_pick.page), was = *p;
    grid_remove(p, s_pick.idx);
    undo_note(&was, p);
    pages_changed(s_pick.page);
    s_sel = -1;
    lv_async_call(pick_done, NULL);
}

static void field_remove_cb(lv_event_t *e) { (void)e; field_remove(); }

/* field choice: the groups as tiles, then the fields of the chosen one */
static void field_set_cb(lv_event_t *e)
{
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    if (id == FIELD_NONE && s_pick.idx >= 0) { field_remove(); return; }
    page_cfg_t *pg = edit_page(s_pick.page);
    page_cfg_t t = *pg;   /* worked on aside: nothing changes when it does not fit */
    int idx = s_pick.idx;
    if (field_unique(id)) {   /* one per page: it moves here */
        for (int i = 0; i < t.n; i++) {
            if (t.w[i].field != id || i == idx) continue;
            grid_remove(&t, i);
            if (idx > i) idx--;
            break;
        }
    }
    bool ok = true;
    if (idx >= 0) {
        grid_mask_t may = t.w[idx].field == id ? field_formats((field_id_t)id) : field_offers((field_id_t)id);   /* the same data again: as it is */
        t.w[idx].field = (uint8_t)id;
        int f = grid_nearest_fmt(&t, idx, may);
        ok = f >= 0;
        if (ok) t.w[idx].fmt = (uint8_t)f;
    } else if (id != FIELD_NONE) {
        ok = grid_add(&t, (uint8_t)id, s_pick.col, s_pick.row, field_offers((field_id_t)id), field_pref_format((field_id_t)id)) >= 0;
    }
    if (!ok) { ui_toast_icon(UI_TOAST_INFO, "Non c'\xC3\xA8 posto per questo dato qui"); return; }
    undo_note(pg, &t);
    *pg = t;
    if (s_sel >= 0) { s_sel = idx; s_sel_fmt = t.w[idx].fmt; }   /* the chosen widget stays chosen, even if one before it went */
    pages_changed(s_pick.page);
    lv_async_call(pick_done, NULL);
}

_Static_assert(2 * GROUP_W + GAP + 2 * PAD_H_S == LCD_H_RES, "two groups in a row");
static field_id_t pick_current(void) { return s_pick.idx >= 0 ? edit_page(s_pick.page)->w[s_pick.idx].field : FIELD_NONE; }

static void field_group_build(lv_obj_t *root, int group)
{
    field_id_t cur = pick_current();
    title_bar(root, "");
    (lv_label_set_text)(lv_obj_get_child(lv_obj_get_child(root, 0), 1), field_group_name(group));   /* already translated, see row_as_is() */
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    const field_id_t *ids;
    int n = field_group_items(group, &ids);
    for (int i = 0; i < n; i++) {
        const char *head = field_group_heading(group, ids[i]);
        if (head) {
            lv_obj_t *h = lbl(list, &lv_font_montserrat_12, &theme_st_muted);
            (lv_label_set_text)(h, head);   /* already translated, see row_as_is() */
            if (i) lv_obj_set_style_margin_top(h, GAP_S, 0);
        }
        lv_obj_t *r = val_row(list, "", NULL, "", field_set_cb, (void *)(intptr_t)ids[i]);
        row_as_is(r, 0, field_name(ids[i]));
        row_mark(r, ids[i] == cur && (cur != FIELD_NONE || s_pick.idx >= 0));
    }
}

static void field_group_async(void *u) { push(field_group_build, (int)(intptr_t)u, NULL, NULL); }
static void field_group_cb(lv_event_t *e) { lv_async_call(field_group_async, lv_event_get_user_data(e)); }

static void field_pick_build(lv_obj_t *root, int arg)
{
    (void)arg;
    field_id_t cur = pick_current();
    title_bar(root, "Dato");
    if (s_pick.idx >= 0 && cur == FIELD_NONE) {   /* the empty place of a model: it can go without being filled first */
        lv_obj_t *del = plain(lv_obj_get_child(root, 0));
        lv_obj_set_size(del, 44, TITLE_H);
        lv_obj_add_flag(del, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_center(img(del, &ov_icon_trash_22, theme_status(TS_RED)));
        lv_obj_add_event_cb(del, field_remove_cb, LV_EVENT_CLICKED, NULL);
    }

    lv_obj_t *grid = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(grid, GAP, 0);
    for (int g = 0; g < field_group_count(); g++) {
        const field_id_t *ids;
        int n = field_group_items(g, &ids);
        bool on = false;   /* the group of the data in use */
        for (int i = 0; cur != FIELD_NONE && i < n; i++) on |= ids[i] == cur;
        lv_obj_t *t = plain(grid);
        lv_obj_set_size(t, GROUP_W, GROUP_H);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_style(t, &theme_st_panel, 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(t, R_ROW, 0);
        if (on) lv_obj_set_style_bg_color(t, theme_colors()->accent, 0);
        lv_obj_set_style_bg_color(t, theme_colors()->line, LV_STATE_PRESSED);
        lv_obj_t *l = lbl(t, &lv_font_montserrat_14, &theme_st_text);
        if (on) lv_obj_set_style_text_color(l, lv_color_white(), 0);
        lv_obj_set_width(l, GROUP_TEXT_W);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        (lv_label_set_text)(l, field_group_name(g));   /* already translated, see row_as_is() */
        lv_obj_center(l);
        lv_obj_add_event_cb(t, field_group_cb, LV_EVENT_CLICKED, (void *)(intptr_t)g);
    }
}

static void bikes_async2(void *u) { (void)u; push(bikes_build, 0, NULL, NULL); }
static void bikes_cb2(lv_event_t *e) { (void)e; lv_async_call(bikes_async2, NULL); }

/* which bike this activity uses */
static void act_bike_pick_cb(lv_event_t *e)
{
    ov_profile_set_bike(s_st[s_depth - 1].arg, (int)(intptr_t)lv_event_get_user_data(e));
    config_bike_apply();
    lv_async_call(async_pop_rebuild, NULL);
}

static void act_bike_build(lv_obj_t *root, int p)
{
    const ov_profile_t *a = ov_profile(p);
    if (!a) return;
    title_bar(root, "Bici usata");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    int cur = ov_bikes_find(a->bike);
    for (int i = 0; i < ov_bikes_count(); i++)
        row_mark(val_row(list, ov_bike(i)->name, NULL, "", act_bike_pick_cb, (void *)(intptr_t)ov_bike(i)->id), i == cur);
    val_row(list, "Gestisci le bici", NULL, "", bikes_cb2, NULL);
}

static void act_bike_open_async(void *u) { push(act_bike_build, (int)(intptr_t)u, NULL, NULL); }
static void act_bike_open_cb(lv_event_t *e) { lv_async_call(act_bike_open_async, lv_event_get_user_data(e)); }

static int s_cur_act;   /* activity whose settings page is open */

static void auto_pause_cb(lv_event_t *e)
{
    const ov_profile_t *p = ov_profile(s_cur_act);
    act_values(s_cur_act, lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED), p->pause10, p->lap_m);
    config_save();
}

static const char *const k_act_names[] = { "Allenamento", "Citt\xC3\xA0", "Lavoro", "Viaggio", "Giro lungo", "Gara", "Salita" };
#define N_ACT_NAMES ((int)(sizeof k_act_names / sizeof k_act_names[0]))

static void act_name_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    ov_profile_set_name(s_st[s_depth - 1].arg, k < 0 ? NULL : k_act_names[k]);
    lv_async_call(async_pop_rebuild, NULL);
}

static void act_name_build(lv_obj_t *root, int p)
{
    const ov_profile_t *a = ov_profile(p);
    if (!a) return;
    title_bar(root, "Nome");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    const char *type = ov_type_name(a->type);
    val_row(list, "Scrivi un nome", NULL, "", kb_open_cb, KB_ARG(KB_ACT, p, 1));
    row_mark(val_row(list, type, NULL, "", act_name_cb, (void *)(intptr_t)-1), !strcmp(a->name, type));
    for (int k = 0; k < N_ACT_NAMES; k++)
        row_mark(val_row(list, k_act_names[k], NULL, "", act_name_cb, (void *)(intptr_t)k), !strcmp(a->name, k_act_names[k]));
}

static void act_name_open_async(void *u) { push(act_name_build, (int)(intptr_t)u, NULL, NULL); }
static void act_name_open_cb(lv_event_t *e) { lv_async_call(act_name_open_async, lv_event_get_user_data(e)); }

static void act_icon_cb(lv_event_t *e)
{
    ov_profile_set_icon(s_st[s_depth - 1].arg, (int)(intptr_t)lv_event_get_user_data(e));
    lv_async_call(async_pop_rebuild, NULL);
}

static void act_icon_build(lv_obj_t *root, int p)
{
    const ov_profile_t *a = ov_profile(p);
    if (!a) return;
    title_bar(root, "Icona");
    lv_obj_t *grid = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(grid, GAP, 0);
    bool dark;
    uint32_t col = ov_home_profile_color(a->color, &dark);
    for (int i = 0; i < OV_TYPES; i++) {
        bool on = a->icon == i;
        lv_obj_t *c = plain(grid);
        lv_obj_set_size(c, 106, 72);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(c, R_BOX, 0);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(c, on ? lv_color_hex(col) : theme_colors()->panel, 0);
        lv_obj_set_style_opa(c, LV_OPA_70, LV_STATE_PRESSED);
        lv_obj_t *im = img(c, ov_home_profile_icon(i), on ? (dark ? lv_color_hex(0x14181D) : lv_color_white()) : theme_colors()->fg);
        lv_obj_center(im);
        lv_obj_add_event_cb(c, act_icon_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
}

static void act_icon_open_async(void *u) { push(act_icon_build, (int)(intptr_t)u, NULL, NULL); }
static void act_icon_open_cb(lv_event_t *e) { lv_async_call(act_icon_open_async, lv_event_get_user_data(e)); }

static void act_color_cb(lv_event_t *e)
{
    ov_profile_set_color(s_st[s_depth - 1].arg, (int)(intptr_t)lv_event_get_user_data(e));
    lv_async_call(async_pop_rebuild, NULL);
}

/* round swatch; the chosen one has a ring */
static lv_obj_t *swatch(lv_obj_t *parent, int color, int size)
{
    lv_obj_t *c = plain(parent);
    lv_obj_set_size(c, size, size);
    lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(ov_home_profile_color(color, NULL)), 0);
    return c;
}

static void act_color_build(lv_obj_t *root, int p)
{
    const ov_profile_t *a = ov_profile(p);
    if (!a) return;
    title_bar(root, "Colore");
    lv_obj_t *grid = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(grid, GAP, 0);
    lv_obj_set_style_pad_row(grid, GAP_L, 0);
    for (int i = 0; i < OV_COLORS; i++) {
        lv_obj_t *c = swatch(grid, i, 49);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_opa(c, LV_OPA_70, LV_STATE_PRESSED);
        if (a->color == i) {
            lv_obj_set_style_border_width(c, 4, 0);
            lv_obj_set_style_border_color(c, theme_colors()->fg, 0);
        }
        lv_obj_add_event_cb(c, act_color_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
}

static void act_color_open_async(void *u) { push(act_color_build, (int)(intptr_t)u, NULL, NULL); }
static void act_color_open_cb(lv_event_t *e) { lv_async_call(act_color_open_async, lv_event_get_user_data(e)); }

static void act_del_ok(int p)
{
    if (ov_profile_remove(p)) lv_async_call(async_pop_rebuild, NULL);
}

static void act_del_cb(lv_event_t *e)
{
    int p = (int)(intptr_t)lv_event_get_user_data(e);
    confirm("Eliminare?", ov_profile(p)->name, "Elimina", true, act_del_ok, p);
}

static void act_detail_cb(lv_event_t *e);
static void act_type_open_cb(lv_event_t *e);

/* title band in the activity's colour, with its icon */
static void activity_band(lv_obj_t *root, const ov_profile_t *a)
{
    bool dark;
    uint32_t col = ov_home_profile_color(a->color, &dark);
    lv_color_t fg = dark ? lv_color_hex(0x14181D) : lv_color_white();
    lv_obj_t *band = plain(root);
    lv_obj_set_size(band, LCD_H_RES, TITLE_H);   /* as thick as every other title bar */
    lv_obj_add_flag(band, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(band, lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(band, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(band, PAD_H, 0);
    flex_row(band, 10);
    img(band, &ov_icon_back_22, fg);
    lv_obj_t *n = lv_label_create(band);
    lv_obj_set_style_text_font(n, ui_font(&lv_font_montserrat_18), 0);
    lv_obj_set_style_text_color(n, fg, 0);
    lv_label_set_text(n, a->name);
    lv_obj_set_flex_grow(n, 1);
    img(band, ov_home_profile_icon(a->icon), fg);
    lv_obj_add_event_cb(band, back_cb, LV_EVENT_CLICKED, NULL);
}

static void act_shown_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target(e);
    int p = (int)(intptr_t)lv_event_get_user_data(e);
    if (!ov_profile_set_shown(p, lv_obj_has_state(sw, LV_STATE_CHECKED))) {
        lv_obj_add_state(sw, LV_STATE_CHECKED);
        ui_toast_icon(UI_TOAST_INFO, "Almeno una resta nella Home");
    }
}

/* one activity of the list: its disc, name, "on Home" switch; a tap elsewhere opens it */
static void act_row(lv_obj_t *list, int p)
{
    const ov_profile_t *a = ov_profile(p);
    lv_obj_t *r = tog_row(list, a->name, !a->hidden, act_shown_cb, (void *)(intptr_t)p);
    lv_obj_set_height(r, ROW_H2);
    lv_obj_set_style_pad_hor(r, PAD_H_S, 0);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, act_detail_cb, LV_EVENT_CLICKED, (void *)(intptr_t)p);
    bool dark;
    ov_home_profile_color(a->color, &dark);
    lv_obj_t *disc = swatch(r, a->color, 34);
    lv_obj_set_style_radius(disc, R_TILE, 0);   /* square tile like the other icons */
    lv_obj_remove_flag(disc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *im = img(disc, ov_home_profile_icon_small(a->icon), dark ? lv_color_hex(0x14181D) : lv_color_white());
    lv_obj_center(im);
    lv_obj_move_to_index(disc, 0);
    img(r, &ov_icon_chev_17, theme_colors()->muted);
}

static void act_detail_build(lv_obj_t *root, int p)
{
    const ov_profile_t *a = ov_profile(p);
    if (!a) return;
    s_cur_act = p;
    config_activity_store(ov_profile_current());   /* the values in use may have changed elsewhere */
    bool many = ov_profile_count() > 1;
    activity_band(root, a);
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    val_row(list, "Nome", NULL, a->name, act_name_open_cb, (void *)(intptr_t)p);
    lv_obj_t *ir = val_row(list, "Icona", NULL, "", act_icon_open_cb, (void *)(intptr_t)p);
    lv_obj_move_to_index(img(ir, ov_home_profile_icon(a->icon), theme_colors()->fg), 1);
    lv_obj_t *cr = val_row(list, "Colore", NULL, "", act_color_open_cb, (void *)(intptr_t)p);
    lv_obj_move_to_index(swatch(cr, a->color, 22), 1);
    tog_row(list, "Pausa automatica", a->pause_on, auto_pause_cb, NULL);
    st_row(list, ST_PAUSE_SPEED | p << 8);
    st_row(list, ST_LAPS | p << 8);
    val_row(list, "Pagine dati", NULL, "", pages_menu_cb, (void *)(intptr_t)p);
    val_row(list, "Pagina salita", NULL, "", climb_menu_cb, (void *)(intptr_t)p);
    val_row(list, "Tipo di percorso", NULL, ov_type_name(a->type), act_type_open_cb, (void *)(intptr_t)p);
    val_row(list, "Bici", NULL, ov_bike(ov_bikes_find(a->bike))->name, act_bike_open_cb, (void *)(intptr_t)p);
    if (many) end_button(list, B_RED, NULL, "Elimina", act_del_cb, (void *)(intptr_t)p);
}

static void act_detail_async(void *u) { push(act_detail_build, (int)(intptr_t)u, NULL, page_closed); }
static void act_detail_cb(lv_event_t *e) { lv_async_call(act_detail_async, lv_event_get_user_data(e)); }

/* a new activity: made at once, with a name nobody uses yet, and opened to be set up */
static void act_new_name(char *out, size_t size)
{
    int start = (int)(lv_tick_get() / 7 % N_ACT_NAMES);
    for (int k = 0; k < N_ACT_NAMES; k++) {
        const char *n = k_act_names[(start + k) % N_ACT_NAMES];
        bool taken = false;
        for (int i = 0; i < ov_profile_count(); i++) taken |= !strcmp(ov_profile(i)->name, n);
        if (!taken) { snprintf(out, size, "%s", n); return; }
    }
    for (int n = 2;; n++) {   /* every name is taken: "Gara 2" */
        bool taken = false;
        snprintf(out, size, "%s %d", k_act_names[start], n);
        for (int i = 0; i < ov_profile_count(); i++) taken |= !strcmp(ov_profile(i)->name, out);
        if (!taken) return;
    }
}

static void act_new_async(void *u)
{
    (void)u;
    int p = ov_profile_add(0);
    if (p < 0) return;
    char name[OV_PROFILE_NAME];
    act_new_name(name, sizeof name);
    ov_profile_set_name(p, name);
    push(act_detail_build, p, NULL, page_closed);
}
static void act_new_cb(lv_event_t *e) { (void)e; lv_async_call(act_new_async, NULL); }

/* the kind of route of an activity */
static void act_type_set_cb(lv_event_t *e)
{
    ov_profile_set_type(s_st[s_depth - 1].arg, (int)(intptr_t)lv_event_get_user_data(e));
    lv_async_call(async_pop_rebuild, NULL);
}

static void act_type_build(lv_obj_t *root, int p)
{
    const ov_profile_t *a = ov_profile(p);
    if (!a) return;
    title_bar(root, "Tipo di percorso");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    for (int t = 0; t < OV_TYPES; t++)
        row_mark(val_row(list, ov_type_name(t), NULL, "", act_type_set_cb, (void *)(intptr_t)t), t == a->type);
}

static void act_type_open_async(void *u) { push(act_type_build, (int)(intptr_t)u, NULL, NULL); }
static void act_type_open_cb(lv_event_t *e) { lv_async_call(act_type_open_async, lv_event_get_user_data(e)); }

static void act_set_build(lv_obj_t *root, int arg)
{
    (void)arg;
    config_activity_store(ov_profile_current());
    title_bar(root, "Attivit\xC3\xA0");
    bool room = ov_profile_count() < OV_PROFILES_MAX;
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H - (room ? PIN_H : 0));
    for (int p = 0; p < ov_profile_count(); p++) act_row(list, p);
    if (room) pinned_button(root, B_MAIN, NULL, "Nuova attivit\xC3\xA0", act_new_cb, NULL);
}

static void profile_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Profilo");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    static const char *k_sex[] = {"Uomo", "Donna"};
    static const char *k_zone[] = {"% FC max", "% soglia"};
    val_row(list, "Nome", NULL, config_get()->name[0] ? config_get()->name : "Non impostato", kb_open_cb, KB_ARG(KB_RIDER, 0, 0));
    val_row(list, "Sesso", NULL, k_sex[config_get()->sex & 1], pick_open_cb, (void *)(intptr_t)PK_SEX);
    st_row(list, ST_BIRTH);
    st_row(list, ST_WEIGHT);
    st_row(list, ST_HEIGHT);
    st_row(list, ST_MAXHR);
    st_row(list, ST_LTHR);
    st_row(list, ST_RESTHR);
    st_row(list, ST_FTP);
    val_row(list, "Zone cardio", NULL, k_zone[config_get()->hr_zone_mode & 1], pick_open_cb, (void *)(intptr_t)PK_ZONES);
    info(root, "Utilizzati per calorie, zone e file FIT.");
}

/* first boot ------------------------------------------------------------------- */
static void first_store_build(lv_obj_t *root, int arg);
static void first_data_build(lv_obj_t *root, int arg);

static void first_title(lv_obj_t *root, const char *text)   /* no way back from the first page */
{
    lv_obj_t *l = lbl(root, &lv_font_montserrat_18, &theme_st_text);
    lv_label_set_text(l, text);
    lv_obj_set_pos(l, 10, 10);
}

static void first_lang_cb(lv_event_t *e)
{
    lv_async_call(pick_async, (void *)(intptr_t)(PK_LANG << 8 | (int)(intptr_t)lv_event_get_user_data(e)));
}
static bool s_store_failed;   /* preparing did not work: the page offers a way out */
static void first_data_async(void *u)   /* the storage first: without it the data would be lost */
{
    (void)u;
    s_store_failed = false;
    push(ov_store_can_create() ? first_store_build : first_data_build, 0, NULL, NULL);
}
static void first_next_cb(lv_event_t *e) { (void)e; lv_async_call(first_data_async, NULL); }

static void first_lang_build(lv_obj_t *root, int arg)
{
    (void)arg;
    first_title(root, "Lingua");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H - PIN_H);
    note(list, "Benvenuto. Scegli la lingua.");
    lv_obj_t *chosen = NULL;
    for (int i = 0; i < LANG_COUNT; i++) {
        int v = k_lang_order[i];
        lv_obj_t *r = val_row(list, l10n_name((language_t)v), NULL, "", first_lang_cb, (void *)(intptr_t)v);
        row_mark(r, v == pk_get(PK_LANG));
        if (v == pk_get(PK_LANG)) chosen = r;
    }
    if (chosen) show_row(list, chosen);
    pinned_button(root, B_MAIN, NULL, "Avanti", first_next_cb, NULL);
}

/* Makes openvelo/ and stores what the rider set until now, which was only in memory. *saved: all of it was stored */
static ov_store_create_t store_make(bool *saved)
{
    int64_t t0 = esp_timer_get_time();
    *saved = true;
    ov_store_create_t r = ov_store_create();
    if (r != OV_STORE_CREATED) return r;
    config_store_created();
    if (ov_nav_mode() != OV_NAV_STREET) ov_nav_set_mode(ov_nav_mode());   /* the starting values need no file */
    if (!ov_townsign_enabled()) ov_townsign_enable(false);
    *saved = !ov_store_take_failed();   /* told by store_tell() */
    ESP_LOGI("ov_pages", "storage prepared in %d ms", (int)((esp_timer_get_time() - t0) / 1000));
    return r;
}

static void store_tell(ov_store_create_t r, bool saved)   /* after the page changed: a new page covers a message */
{
    switch (r) {
    case OV_STORE_CREATED:
        if (saved) ui_toast_icon(UI_TOAST_OK, "Memoria preparata");
        else ui_toast_icon(UI_TOAST_WARN, "Non riesco a salvare");
        break;
    case OV_STORE_READY: ui_toast_icon(UI_TOAST_OK, "Già pronta"); break;
    case OV_STORE_FOREIGN: ui_toast_icon(UI_TOAST_WARN, "Esiste già una cartella openvelo"); break;
    default: ui_toast_icon(UI_TOAST_WARN, "Memoria non scrivibile"); break;
    }
}

static void first_store_async(void *u)
{
    (void)u;
    bool saved;
    ov_store_create_t r = store_make(&saved);
    if (r == OV_STORE_CREATED || r == OV_STORE_READY) {
        pop();   /* done: back from the data goes to the language */
        push(first_data_build, 0, NULL, NULL);
    } else {
        s_store_failed = true;
        rebuild_top();
    }
    store_tell(r, saved);
}
static void first_store_cb(lv_event_t *e) { (void)e; lv_async_call(first_store_async, NULL); }
static void first_skip_async(void *u)
{
    (void)u;
    ov_pages_close_all();
    ui_toast_icon(UI_TOAST_SDCARD, "Memoria non preparata: nulla si salva. Impostazioni > Sistema");
}
static void first_skip_cb(lv_event_t *e) { (void)e; lv_async_call(first_skip_async, NULL); }

static void first_store_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Prepara la memoria");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H - PIN_H);
    lv_obj_t *l = lbl(list, &lv_font_montserrat_14, &theme_st_text);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_label_set_text(l, "Crea la cartella openvelo sulla memoria del dispositivo, per salvare impostazioni, bici e corse. Non tocca nient'altro.");
    if (s_store_failed) ov_button(list, B_SOFT, NULL, "Continua senza salvare", BTN_H, first_skip_cb, NULL);
    pinned_button(root, B_MAIN, NULL, "Prepara", first_store_cb, NULL);
}

static void first_done_async(void *u) { (void)u; config_save(); ov_pages_close_all(); }
static void first_done_cb(lv_event_t *e) { (void)e; lv_async_call(first_done_async, NULL); }

static void first_data_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "I tuoi dati");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H - PIN_H);
    note(list, "Per calorie e zone.");
    static const char *const k_sex[] = {"Uomo", "Donna"};
    val_row(list, "Sesso", NULL, k_sex[config_get()->sex & 1], pick_open_cb, (void *)(intptr_t)PK_SEX);
    st_row(list, ST_BIRTH);
    st_row(list, ST_WEIGHT);
    st_row(list, ST_HEIGHT);
    lv_obj_set_style_pad_row(list, GAP_XS, 0);
    for (uint32_t i = 1; i < lv_obj_get_child_count(list); i++)   /* all four above the button */
        lv_obj_set_height(lv_obj_get_child(list, i), 38);   /* four rows plus the note must fit above the button: not ROW_COMPACT_H */
    pinned_button(root, B_MAIN, NULL, "Avanti", first_done_cb, NULL);
}

void ov_pages_open_first_run(void) { push(first_lang_build, 0, NULL, NULL); }

/* the goal of the ride ("Allenamento") ------------------------------------------ */
static void goal_async(void *u)
{
    int kind = (int)(intptr_t)u;
    config_get()->goal_kind = (uint8_t)kind;
    config_save();
    rebuild_top();
    static const uint8_t st[] = { 0, ST_GOAL_KM, ST_GOAL_MIN, ST_GOAL_ZONE };
    if (kind != GOAL_NONE) push(stepper_build, st[kind], NULL, page_closed);
}
static void goal_cb(lv_event_t *e) { lv_async_call(goal_async, lv_event_get_user_data(e)); }

static void goal_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Allenamento");
    info(root, "Distanza e tempo: una linea sotto la barra di stato mostra quanto hai fatto. Zona cardio: ti avvisa se esci dalla zona.");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    static const char *const name[] = { "Libero", "Distanza", "Tempo", "Zona cardio" };
    static const uint8_t order[] = { GOAL_KM, GOAL_TIME, GOAL_ZONE, GOAL_NONE };
    int cur = config_get()->goal_kind;
    for (int i = 0; i < 4; i++) {
        int k = order[i];
        char v[16] = "";
        if (k == cur && k != GOAL_NONE) ov_goal_label(v, sizeof v);
        row_mark(val_row(list, name[k], NULL, v, goal_cb, (void *)(intptr_t)k), k == cur);
    }
}

void ov_pages_open_goal(void) { push(goal_build, 0, NULL, NULL); }

/* map settings ----------------------------------------------------------------- */
static void layer_cb(lv_event_t *e)
{
    config_get()->map_layers ^= 1u << (int)(intptr_t)lv_event_get_user_data(e);
    config_save();
}

static int layers_on(bool poi, int *total)
{
    int on = 0, n = 0;
    for (int i = 0; i < mapview_layer_count(); i++) {
        if (mapview_layer_is_poi(i) != poi || !mapview_layer_name_it(i)[0]) continue;
        n++;
        if (config_get()->map_layers & (1u << i)) on++;
    }
    *total = n;
    return on;
}

static lv_obj_t *poi_disc(lv_obj_t *parent, int layer)
{
    lv_obj_t *d = plain(parent);
    lv_obj_set_size(d, 30, 30);
    lv_obj_set_style_radius(d, 9, 0);
    lv_obj_set_style_bg_color(d, lv_color_hex(mapview_poi_rgb(layer)), 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(d, 2, 0);
    lv_obj_set_style_border_color(d, lv_color_white(), 0);
    lv_obj_t *g = img(d, mapview_poi_glyph(layer), lv_color_white());
    lv_obj_center(g);
    return d;
}

static void layers_build(lv_obj_t *root, int poi)
{
    title_bar(root, poi ? "Punti utili" : "Strati mappa");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    for (int i = 0; i < mapview_layer_count(); i++) {
        if (mapview_layer_is_poi(i) != (bool)poi || !mapview_layer_name_it(i)[0]) continue;
        lv_obj_t *r = tog_row(list, mapview_layer_name_it(i), config_get()->map_layers & (1u << i), layer_cb, (void *)(intptr_t)i);
        if (poi) lv_obj_move_to_index(poi_disc(r, i), 0);
    }
    info(root, poi ? "Si vedono sulla mappa solo con lo zoom vicino." : "Scegli cosa vedere sulla mappa. I punti utili sono in Impostazioni > Mappa > Punti utili.");
}

static void layers_async(void *u) { push(layers_build, (int)(intptr_t)u, NULL, page_closed); }
static void layers_open_cb(lv_event_t *e) { lv_async_call(layers_async, lv_event_get_user_data(e)); }

static void townsign_cb(lv_event_t *e) { (void)e; ov_townsign_enable(!ov_townsign_enabled()); }
static void autozoom_cb(lv_event_t *e)
{
    config_get()->map_auto_zoom = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED) ? 1 : 0;
    config_save();
}

static void turnbeep_cb(lv_event_t *e)
{
    config_get()->turn_mute = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED) ? 0 : 1;
    config_save();
}

static void rejoin_cb(lv_event_t *e)
{
    config_get()->rejoin_off = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED) ? 0 : 1;
    config_save();
}

static void streetnames_cb(lv_event_t *e)
{
    config_get()->map_no_street_names = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED) ? 0 : 1;
    config_save();
}

static void placenames_cb(lv_event_t *e)
{
    config_get()->map_no_place_names = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED) ? 0 : 1;
    config_save();
}

#include "ov_mappages.inc"
static void maps_async(void *u) { (void)u; push(maps_build, 0, NULL, NULL); }
static void maps_cb(lv_event_t *e) { (void)e; lv_async_call(maps_async, NULL); }

static void map_set_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Mappa");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    static const char *k_turn[] = {"Spente", "Solo freccia", "Con nomi"};
    val_row(list, "Indicazioni", NULL, k_turn[ov_nav_mode()], pick_open_cb, (void *)(intptr_t)PK_TURNS);
    tog_row(list, "Cartello paese", ov_townsign_enabled(), townsign_cb, NULL);
    tog_row(list, "Segnale acustico", !config_get()->turn_mute, turnbeep_cb, NULL);
    tog_row(list, "Nomi delle vie", !config_get()->map_no_street_names, streetnames_cb, NULL);
    tog_row(list, "Nomi dei paesi", !config_get()->map_no_place_names, placenames_cb, NULL);
    tog_row(list, "Zoom automatico", config_get()->map_auto_zoom, autozoom_cb, NULL);
    tog_row(list, "Rientro", !config_get()->rejoin_off, rejoin_cb, NULL);
    char b[16];
    int n, on = layers_on(true, &n);
    snprintf(b, sizeof b, "%d/%d", on, n);
    val_row(list, "Punti utili", NULL, b, layers_open_cb, (void *)(intptr_t)1);
    on = layers_on(false, &n);
    snprintf(b, sizeof b, "%d/%d", on, n);
    val_row(list, "Strati mappa", NULL, b, layers_open_cb, (void *)(intptr_t)0);
    snprintf(b, sizeof b, "%d", mapview_map_count());
    val_row(list, "Gestisci mappe", NULL, b, maps_cb, NULL);
}

static void map_set_async(void *u) { (void)u; push(map_set_build, 0, NULL, NULL); }
static void map_set_cb(lv_event_t *e) { (void)e; lv_async_call(map_set_async, NULL); }

/* language and system ---------------------------------------------------------- */
static void dst_cb(lv_event_t *e)
{
    config_get()->dst_eu = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED) ? 1 : 0;
    config_save();
}

static void wifi_run_cb(lv_event_t *e);

static void lang_set_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Lingua e regione");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    val_row(list, "Lingua", NULL, l10n_name(config_get()->language), pick_open_cb, (void *)(intptr_t)PK_LANG);
    val_row(list, "Distanza", NULL, config_get()->imperial ? "mi" : "km", pick_open_cb, (void *)(intptr_t)PK_DIST);
    val_row(list, "Formato ora", NULL, config_get()->clock12 ? "12 ore" : "24 ore", pick_open_cb, (void *)(intptr_t)PK_CLOCK);
    st_row(list, ST_TZ);
    tog_row(list, "Ora legale automatica", config_get()->dst_eu, dst_cb, NULL);
    val_row(list, "Aggiorna l'ora", NULL, "", wifi_run_cb, (void *)(intptr_t)0);
    info(root, "Come fuso orario scegli quello dell'ora solare: l'ora legale si aggiunge da sola.");   /* the "i" button of the title bar */
}
static void lang_set_async(void *u) { (void)u; push(lang_set_build, 0, NULL, NULL); }
static void lang_set_cb(lv_event_t *e) { (void)e; lv_async_call(lang_set_async, NULL); }

#define OV_USB_DISK 1

static void (*s_usb_cb)(void);
void ov_pages_set_usb_cb(void (*cb)(void)) { s_usb_cb = cb; }

static void usb_do(int unused)
{
    (void)unused;
    if (ov_mapnet_busy()) { ui_toast(ov_tr("Il download si sta fermando. Riprova tra poco.")); return; }
    ov_pages_close_all();
    if (s_usb_cb) s_usb_cb();
}
static void usb_async(void *u) { (void)u; confirm("Disco USB", "La memoria diventa visibile al computer.\nPer tornare all'uso normale riavvia il dispositivo.", "Collega", false, usb_do, 0); }
static void usb_cb(lv_event_t *e) { (void)e; lv_async_call(usb_async, NULL); }

static void store_do(int unused)
{
    (void)unused;
    bool saved;
    ov_store_create_t r = store_make(&saved);
    store_tell(r, saved);
    lv_async_call(async_rebuild, NULL);
}
static void store_async(void *u) { (void)u; confirm("Preparare la memoria?", "Crea la cartella openvelo sulla memoria del dispositivo, per salvare impostazioni, bici e corse. Non tocca nient'altro.", "Prepara", false, store_do, 0); }
static void store_cb(lv_event_t *e) { (void)e; lv_async_call(store_async, NULL); }

static void stats_do(int unused)
{
    (void)unused;
    stats_reset();
    health_reset();
    ov_hist_reset();
    ov_home_refresh();
}
static void stats_async(void *u) { (void)u; confirm("Azzerare le statistiche?", "I totali della Home ripartono da zero. Le corse restano.", "Azzera", true, stats_do, 0); }
static void stats_cb(lv_event_t *e) { (void)e; lv_async_call(stats_async, NULL); }

static void reset_do(int unused)
{
    (void)unused;
    config_defaults(config_get());
    config_save();
    theme_set(config_get()->theme);
    l10n_set(config_get()->language);
    if (s_backlight_cb) s_backlight_cb();
    ov_bt_apply();
    ov_bar_apply();
    ov_pages_close_all();
    ui_settings_closed();   /* rebuilds the ride pages */
}
static void reset_async(void *u) { (void)u; confirm("Ripristinare le impostazioni?", "Pagine, profilo, tema e luminosità tornano ai valori iniziali. Percorsi e corse restano.", "Ripristina", true, reset_do, 0); }
static void reset_cb(lv_event_t *e) { (void)e; lv_async_call(reset_async, NULL); }

static void debug_cb(lv_event_t *e)
{
    config_get()->debug_log = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED) ? 1 : 0;
    config_save();
    dbglog_set_enabled(config_get()->debug_log);
}

/* ---- diagnostics: what the hardware reports (design canvas "Diagnostica") ------------------------------------ */

#define DIAG_KEYS 3
typedef struct {
    lv_timer_t *timer;
    lv_obj_t *bat_pct, *bat_v, *bat_fill, *bat_track;
    lv_obj_t *gps_fix, *gps_sats, *gps_hdop;
    lv_obj_t *nrf, *temp, *press, *light, *ant;
    lv_obj_t *sd, *sd_size;
    lv_obj_t *touch, *key[DIAG_KEYS];
    lv_obj_t *up, *mem;
    int16_t tx, ty;
    bool touched;
} diag_t;
static diag_t s_dg;

static lv_obj_t *diag_card(lv_obj_t *list, const char *title)
{
    lv_obj_t *c = plain(list);
    lv_obj_set_width(c, LV_PCT(100));
    lv_obj_set_height(c, LV_SIZE_CONTENT);
    lv_obj_add_style(c, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, R_ROW, 0);
    lv_obj_set_style_pad_hor(c, PAD_H, 0);
    lv_obj_set_style_pad_ver(c, 8, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *t = lbl(c, &lv_font_montserrat_12, &theme_st_muted);
    lv_label_set_text(t, title);
    return c;
}

/* one "caption ... value" row; returns the value label */
static lv_obj_t *diag_row(lv_obj_t *card, const char *caption)
{
    lv_obj_t *r = plain(card);
    lv_obj_set_size(r, LV_PCT(100), 22);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *k = lbl(r, &lv_font_montserrat_12, &theme_st_muted);
    lv_label_set_text(k, caption);
    return lbl(r, &lv_font_montserrat_14, &theme_st_text);
}

static void diag_set(lv_obj_t *l, bool good, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void diag_set(lv_obj_t *l, bool good, const char *fmt, ...)
{
    char b[48];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    lv_label_set_text(l, b);
    if (good) lv_obj_set_style_text_color(l, theme_status(TS_GREEN), 0);
    else lv_obj_remove_local_style_prop(l, LV_STYLE_TEXT_COLOR, 0);
}

static void diag_tick_cb(lv_timer_t *t)
{
    (void)t;
    diag_t *d = &s_dg;
    ui_diag_t u;
    ui_diag_get(&u);
    gps_fix_t g;
    gps_get(&g);

    diag_set(d->bat_pct, false, "%u %%", u.bat_pct);
    diag_set(d->bat_v, false, "%u.%02u V", u.bat_mv / 1000, (u.bat_mv % 1000) / 10);
    lv_obj_set_width(d->bat_fill, lv_pct(u.bat_pct > 100 ? 100 : u.bat_pct));

    if (g.baud == 0) diag_set(d->gps_fix, false, "Cerco il segnale...");
    else if (g.valid) diag_set(d->gps_fix, true, g.fix_quality == 2 ? "DGPS" : "Fix");
    else diag_set(d->gps_fix, false, "Nessun fix");
    diag_set(d->gps_sats, false, ov_tr("%u su %u"), g.sats_used, g.sats_in_view);
    int h = (int)(g.hdop * 10.0f + 0.5f);
    diag_set(d->gps_hdop, false, g.baud ? "HDOP %d.%d" : "-", h / 10, h % 10);

    if (u.nrf_alive) diag_set(d->nrf, true, ov_tr("Risponde  v%u.%u.%u"), u.nrf_fw[0], u.nrf_fw[1], u.nrf_fw[2]);
    else diag_set(d->nrf, false, "Nessuna risposta");
    if (u.env_ok) {
        int t10 = u.temp_c100 / 10;
        diag_set(d->temp, false, "%d.%d \xC2\xB0""C", t10 / 10, abs(t10 % 10));
        diag_set(d->press, false, "%lu hPa", (unsigned long)(u.press_pa100 / 10000));
    } else {
        diag_set(d->temp, false, "-");
        diag_set(d->press, false, "-");
    }
    uint32_t lr;
    uint16_t lv;
    ov_autobl_last(&lr, &lv);
    /* sensor range (the curve uses it), automatic level / level in use (with the user's correction); short: the row is 240 px */
    (void)lv;
    if (ov_autobl_level()) diag_set(d->light, false, "r%lu  %d/%d", (unsigned long)lr, ov_autobl_level(),
                                 ov_autobl_shown(config_get()->backlight_auto, config_get()->backlight, config_get()->backlight_bias));
    else diag_set(d->light, false, "-");
    if (u.ant_n) diag_set(d->ant, false, ov_tr("%d di %d collegati"), u.ant_live, u.ant_n);
    else diag_set(d->ant, false, "Nessun sensore");

    diag_set(d->sd, u.sd_ok, u.sd_ok ? "Montata" : "Assente");
    if (u.sd_ok) diag_set(d->sd_size, false, "%lu.%lu GB", (unsigned long)(u.sd_mb / 1024), (unsigned long)((u.sd_mb % 1024) * 10 / 1024));
    else diag_set(d->sd_size, false, "-");

    int16_t x, y;
    if (ui_port_touch_state(&x, &y)) { d->tx = x; d->ty = y; d->touched = true; }
    if (d->touched) diag_set(d->touch, false, "%d , %d", d->tx, d->ty);
    else diag_set(d->touch, false, "nessuno");
    static const int k_idx[DIAG_KEYS] = { KEY_POWER, KEY_NEXT_PAGE, KEY_RIDE };
    uint32_t now = lv_tick_get();
    for (int i = 0; i < DIAG_KEYS; i++) {
        int k = k_idx[i];
        bool on = k < 5 && (u.key_held[k] || (int32_t)(u.key_until_ms[k] - now) > 0);
        lv_obj_set_style_bg_color(d->key[i], on ? theme_colors()->accent : theme_colors()->bg, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(d->key[i], 0), on ? lv_color_white() : theme_colors()->muted, 0);
    }

    uint32_t s = (uint32_t)(esp_timer_get_time() / 1000000);
    diag_set(d->up, false, "%lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
    diag_set(d->mem, false, "%u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
}

static void diag_close(void)
{
    if (s_dg.timer) { lv_timer_delete(s_dg.timer); s_dg.timer = NULL; }
}

static void diag_build(lv_obj_t *root, int arg)
{
    (void)arg;
    diag_t *d = &s_dg;
    memset(d, 0, sizeof *d);
    title_bar(root, "Diagnostica");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);

    lv_obj_t *c = diag_card(list, "BATTERIA");
    d->bat_pct = diag_row(c, "Carica");
    d->bat_v = diag_row(c, "Tensione");
    d->bat_track = plain(c);
    lv_obj_set_size(d->bat_track, LV_PCT(100), 6);
    lv_obj_set_style_radius(d->bat_track, 3, 0);
    lv_obj_set_style_bg_color(d->bat_track, theme_colors()->bg, 0);
    lv_obj_set_style_bg_opa(d->bat_track, LV_OPA_COVER, 0);
    d->bat_fill = plain(d->bat_track);
    lv_obj_set_height(d->bat_fill, 6);
    lv_obj_set_style_radius(d->bat_fill, 3, 0);
    lv_obj_set_style_bg_color(d->bat_fill, theme_status(TS_GREEN), 0);
    lv_obj_set_style_bg_opa(d->bat_fill, LV_OPA_COVER, 0);

    c = diag_card(list, "GPS");
    d->gps_fix = diag_row(c, "Segnale");
    d->gps_sats = diag_row(c, "Satelliti");
    d->gps_hdop = diag_row(c, "Precisione");

    c = diag_card(list, "SENSORI DEL DISPOSITIVO");
    d->nrf = diag_row(c, "nRF");
    d->temp = diag_row(c, "Temperatura");
    d->press = diag_row(c, "Pressione");
    d->light = diag_row(c, "Luce ambiente");
    d->ant = diag_row(c, "ANT+");

    c = diag_card(list, "MEMORIA");
    d->sd = diag_row(c, "Memoria");
    d->sd_size = diag_row(c, "Spazio");

    c = diag_card(list, "TASTI E TOCCO");
    d->touch = diag_row(c, "Ultimo tocco");
    lv_obj_t *kr = plain(c);
    lv_obj_set_size(kr, LV_PCT(100), 34);
    lv_obj_set_style_pad_top(kr, 6, 0);
    lv_obj_set_height(kr, 40);
    lv_obj_set_flex_flow(kr, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(kr, GAP_S, 0);
    static const char *const k_names[DIAG_KEYS] = { "Power", "Sinistro", "Destro" };
    for (int i = 0; i < DIAG_KEYS; i++) {
        d->key[i] = plain(kr);
        lv_obj_set_height(d->key[i], 34);
        lv_obj_set_flex_grow(d->key[i], 1);
        lv_obj_set_style_radius(d->key[i], R_TILE, 0);
        lv_obj_set_style_bg_opa(d->key[i], LV_OPA_COVER, 0);
        lv_obj_t *l = lbl(d->key[i], &lv_font_montserrat_12, &theme_st_muted);
        lv_label_set_text(l, k_names[i]);
        lv_obj_center(l);
    }

    c = diag_card(list, "SISTEMA");
    lv_obj_t *v = diag_row(c, "Versione");
    lv_label_set_text(v, esp_app_get_description()->version);
    d->up = diag_row(c, "Acceso da");
    d->mem = diag_row(c, "RAM libera");

    diag_tick_cb(NULL);
    d->timer = lv_timer_create(diag_tick_cb, 250, NULL);
}

void ov_pages_open_diagnostics(void)
{
    push(diag_build, 0, NULL, diag_close);
}

static void about_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Informazioni");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    const esp_app_desc_t *d = esp_app_get_description();
    lv_obj_t *l = lbl(list, &lv_font_montserrat_14, &theme_st_text);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_label_set_text_fmt(l, ov_tr("%s\nversione %s\n\nESP-IDF %s\ncompilato %s\n\nRAM libera %u KB, PSRAM %u KB\nacceso da %lu s"),
                          BOARD_NAME, d->version, d->idf_ver, d->date,
                          (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                          (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                          (unsigned long)(esp_timer_get_time() / 1000000));
}
#include "ov_updatepages.inc"
static void update_async(void *u) { (void)u; push(update_build, 0, NULL, NULL); }
static void update_cb(lv_event_t *e) { (void)e; lv_async_call(update_async, NULL); }

/* a new version is told once, on Home; if this is not the moment it waits (the row in Sistema is there at once) */
static void news_ok(int unused) { (void)unused; update_async(NULL); }
static void news_cb(lv_timer_t *t)
{
    (void)t;
    char v[OV_NEWVER_LEN], text[160];
    if (!config_get()->auto_update || s_dlg || !ui_home_free()) return;
    if (!ov_newver_take(esp_app_get_description()->version, v)) return;
    snprintf(text, sizeof text, ov_tr("Versione %s. La trovi anche in Impostazioni > Sistema > Aggiornamento."), v);
    ask("Aggiornamento disponibile", text, "Vedi", "Dopo", false, news_ok, 0);
    s_dlg_news = true;
}

static void about_async(void *u) { (void)u; push(about_build, 0, NULL, NULL); }
static void about_cb(lv_event_t *e) { (void)e; lv_async_call(about_async, NULL); }

static void diag_async(void *u)
{
    (void)u;
    ov_pages_open_diagnostics();   /* over Sistema: the back arrow returns there */
}
static void diag_cb(lv_event_t *e) { (void)e; lv_async_call(diag_async, NULL); }

static char s_sys_ver[OV_NEWVER_LEN];   /* the new version in the row, "" = none */
static void system_set_build(lv_obj_t *root, int arg)
{
    (void)arg;
    ov_newver_available(esp_app_get_description()->version, s_sys_ver);
    title_bar(root, "Sistema");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    if (!ov_store_ready()) val_row(list, "Prepara la memoria", NULL, "", store_cb, NULL);
    if (OV_USB_DISK) val_row(list, "Disco USB", NULL, "", usb_cb, NULL);
    val_row(list, "Azzera statistiche", NULL, "", stats_cb, NULL);
    tog_row(list, "Registro tecnico", config_get()->debug_log, debug_cb, NULL);
    val_row(list, "Informazioni", NULL, "", about_cb, NULL);
    val_row(list, "Aggiornamento", s_sys_ver[0] ? "Aggiornamento disponibile" : NULL, s_sys_ver, update_cb, NULL);
    val_row(list, "Aiuto GPS", NULL, "", wifi_run_cb, (void *)(intptr_t)1);
    val_row(list, "Diagnostica", NULL, "", diag_cb, NULL);
    val_row(list, "Ripristina impostazioni", NULL, "", reset_cb, NULL);
    info(root, "Aiuto GPS fa agganciare i satelliti pi\xC3\xB9 in fretta. Azzerare le statistiche o ripristinare le impostazioni non cancella corse e percorsi.");
}
static void system_set_tick(void)
{
    char v[OV_NEWVER_LEN];
    ov_newver_available(esp_app_get_description()->version, v);
    if (!s_dlg && strcmp(v, s_sys_ver)) rebuild_top();
}
static void system_set_async(void *u) { (void)u; push(system_set_build, 0, system_set_tick, NULL); }
static void system_set_cb(lv_event_t *e) { (void)e; lv_async_call(system_set_async, NULL); }

static void climb_on_cb(lv_event_t *e)
{
    config_get()->climb_off = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED) ? 0 : 1;
    config_save();
}

static void climb_page_cb(lv_event_t *e)
{
    config_get()->climb_page = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED) ? 1 : 0;
    config_save();
}

static void climb_set_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Salite");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    tog_row(list, "ClimbPro in corsa", !config_get()->climb_off, climb_on_cb, NULL);
    tog_row(list, "Mostra pagina salita", config_get()->climb_page, climb_page_cb, NULL);
    st_row(list, ST_CLIMB_WARN);
    st_row(list, ST_CLIMB_LEN);
    st_row(list, ST_CLIMB_GRAD);
    st_row(list, ST_CLIMB_GAIN);
    info(root, "Avviso a: quanto prima della salita si apre la sua pagina, con un bip. Lunghezza, pendenza e dislivello scelgono quali salite contare.");
}

static void remind_set_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Promemoria");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    st_row(list, ST_DRINK);
    st_row(list, ST_EAT);
    info(root, "Ogni quanti minuti di corsa ricordarti di bere e di mangiare. Le pause non contano. Vicino a una svolta l'avviso aspetta.");
}

static void bar_item_cb(lv_event_t *e)
{
    uint8_t bit = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    if (lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED)) config_get()->bar_hide &= (uint8_t)~bit;
    else config_get()->bar_hide |= bit;
    config_save();
    ov_bar_apply();
}

static void bar_set_build(lv_obj_t *root, int arg)
{
    (void)arg;
    static const struct { const char *name; uint8_t bit; } k[] = {
        { "Temperatura", BAR_HIDE_TEMP }, { "GPS", BAR_HIDE_GPS }, { "Sensori", BAR_HIDE_SENSORS },
        { "Numero batteria", BAR_HIDE_BATPCT },
    };
    title_bar(root, "Barra di stato");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    for (int i = 0; i < (int)(sizeof k / sizeof *k); i++)
        tog_row(list, k[i].name, !(config_get()->bar_hide & k[i].bit), bar_item_cb, (void *)(intptr_t)k[i].bit);
    info(root, "Ora, registrazione e blocco restano sempre.");
}

static void bar_set_async(void *u) { (void)u; push(bar_set_build, 0, NULL, NULL); }
static void bar_set_cb(lv_event_t *e) { (void)e; lv_async_call(bar_set_async, NULL); }

static void progress_cb(lv_event_t *e)
{
    config_get()->progress_off = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED) ? 0 : 1;
    config_save();
}

/* the Schermo page: a slider like the one of the control center; with the automatic brightness on it follows the sensor */
static lv_obj_t *s_scr_bl_sl, *s_scr_bl_val;
static void cc_light_cb(lv_event_t *e);
static void scr_bl_text(int v)
{
    char b[16];
    snprintf(b, sizeof b, "%d %%", v);
    lv_label_set_text(s_scr_bl_val, b);
}
static void scr_bl_cb(lv_event_t *e)
{
    cc_light_cb(e);   /* the manual level or the correction, applied at once, saved when the finger leaves */
    scr_bl_text((int)lv_slider_get_value(lv_event_get_target(e)));
}
static void scr_bl_row(lv_obj_t *list)
{
    const app_cfg_t *c = config_get();
    int v = ov_autobl_shown(c->backlight_auto, c->backlight, c->backlight_bias);
    lv_obj_t *r = plain(list);
    lv_obj_set_size(r, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_add_style(r, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(r, R_ROW, 0);
    lv_obj_set_style_pad_hor(r, PAD_H, 0);
    lv_obj_set_style_pad_ver(r, 10, 0);
    lv_obj_set_style_pad_row(r, GAP_L, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *top = plain(r);
    lv_obj_set_size(top, LV_PCT(100), LV_SIZE_CONTENT);
    flex_row(top, 8);
    lv_obj_t *t = lbl(top, &lv_font_montserrat_14, &theme_st_text);
    lv_label_set_text(t, ov_tr("Luminosità"));
    lv_obj_set_flex_grow(t, 1);
    s_scr_bl_val = lbl(top, &lv_font_montserrat_12, &theme_st_muted);
    s_scr_bl_sl = lv_slider_create(r);
    lv_obj_set_size(s_scr_bl_sl, LV_PCT(100), 10);
    lv_slider_set_range(s_scr_bl_sl, OV_AUTOBL_MIN, OV_AUTOBL_MAX);
    lv_slider_set_value(s_scr_bl_sl, v, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_scr_bl_sl, theme_colors()->bg, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_scr_bl_sl, theme_colors()->accent, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_scr_bl_sl, theme_colors()->accent, LV_PART_KNOB);
    lv_obj_set_ext_click_area(s_scr_bl_sl, 12);
    lv_obj_add_event_cb(s_scr_bl_sl, scr_bl_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_scr_bl_sl, scr_bl_cb, LV_EVENT_RELEASED, NULL);
    scr_bl_text(v);
}
static void screen_set_tick(void)
{
    if (!s_scr_bl_sl || lv_obj_has_state(s_scr_bl_sl, LV_STATE_PRESSED)) return;
    const app_cfg_t *c = config_get();
    int v = ov_autobl_shown(c->backlight_auto, c->backlight, c->backlight_bias);
    lv_slider_set_value(s_scr_bl_sl, v, LV_ANIM_OFF);
    scr_bl_text(v);
}
static void screen_set_close(void) { s_scr_bl_sl = s_scr_bl_val = NULL; }

static void autobl_cb(lv_event_t *e)
{
    app_cfg_t *c = config_get();
    c->backlight_auto = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    if (c->backlight_auto) c->backlight_bias = 0;   /* starts from what the sensor says */
    config_save();
    if (s_backlight_cb) s_backlight_cb();
}

static void screen_set_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Schermo");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    static const char *k_theme[] = {"Chiaro", "Scuro", "Automatico"};
    val_row(list, "Tema", NULL, k_theme[theme_choice()], pick_open_cb, (void *)(intptr_t)PK_THEME);
    scr_bl_row(list);
    tog_row(list, "Luminosità auto", config_get()->backlight_auto, autobl_cb, NULL);
    st_row(list, ST_AUTOLOCK);
    st_row(list, ST_SCREENOFF);
    st_row(list, ST_AUTOOFF);
    val_row(list, "Barra di stato", NULL, "", bar_set_cb, NULL);
    tog_row(list, "Barra di avanzamento", !config_get()->progress_off, progress_cb, NULL);
    info(root, "Mentre pedali lo schermo non si spegne e il blocco vale. Spento, il primo tocco o tasto lo riaccende. Il dispositivo si spegne da solo solo senza una corsa.");
}

/* training zones ---------------------------------------------------------------- */
static void zone_row(lv_obj_t *list, int z, const char *name, const char *range)
{
    lv_obj_t *r = plain(list);
    lv_obj_set_size(r, LV_PCT(100), ROW_COMPACT_H);
    lv_obj_add_style(r, &theme_st_panel, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(r, R_ROW, 0);
    lv_obj_set_style_pad_hor(r, PAD_H, 0);
    flex_row(r, 8);
    lv_obj_t *dot = plain(r);
    lv_obj_set_size(dot, 10, 10);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(dot, theme_zone(z), 0);
    lv_obj_t *n = lbl(r, &lv_font_montserrat_14, &theme_st_text);
    lv_label_set_text_fmt(n, "%d  %s", z, ov_tr(name));
    lv_obj_set_flex_grow(n, 1);
    lv_obj_t *v = lbl(r, &lv_font_montserrat_12, &theme_st_muted);
    lv_label_set_text(v, range);
}

static void zone_range(char *b, size_t n, int z, int zones, int (*low)(int), const char *unit)
{
    if (z < zones) snprintf(b, n, "%d-%d %s", low(z), low(z + 1) - 1, unit);
    else snprintf(b, n, "%d+ %s", low(z), unit);
}

static void zones_hr_build(lv_obj_t *root, int arg)
{
    (void)arg;
    static const char *k_name[HR_ZONES] = {"Recupero", "Fondo", "Ritmo", "Soglia", "Massimo"};
    title_bar(root, "Zone cardio");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    for (int z = 1; z <= HR_ZONES; z++) {
        char b[24];
        zone_range(b, sizeof b, z, HR_ZONES, health_hr_zone_low, "bpm");
        zone_row(list, z, k_name[z - 1], b);
    }
    info(root, "I limiti seguono la FC massima e la soglia del Profilo.");
}

static void zones_pwr_build(lv_obj_t *root, int arg)
{
    (void)arg;
    static const char *k_name[PWR_ZONES] = {"Recupero", "Resistenza", "Ritmo", "Soglia", "VO2", "Anaerobica", "Sprint"};
    title_bar(root, "Zone di potenza");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    if (!health_pwr_zones_available()) {
        note(list, "Imposta la FTP nel Profilo per vedere le zone di potenza.");
        return;
    }
    for (int z = 1; z <= PWR_ZONES; z++) {
        char b[24];
        zone_range(b, sizeof b, z, PWR_ZONES, health_pwr_zone_low, "W");
        zone_row(list, z, k_name[z - 1], b);
    }
    info(root, "Zone di Coggan, in percentuale della FTP.");
}

static void zones_hr_async(void *u) { (void)u; push(zones_hr_build, 0, NULL, NULL); }
static void zones_hr_cb(lv_event_t *e) { (void)e; lv_async_call(zones_hr_async, NULL); }
static void zones_pwr_async(void *u) { (void)u; push(zones_pwr_build, 0, NULL, NULL); }
static void zones_pwr_cb(lv_event_t *e) { (void)e; lv_async_call(zones_pwr_async, NULL); }

static void zones_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Zone");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    nav_row(list, &ov_icon_heart_17, DISC_HEART, "Zone cardio", NULL, zones_hr_cb, NULL, NULL);
    nav_row(list, &ov_icon_bike_17, DISC_POWER, "Zone di potenza", NULL, zones_pwr_cb, NULL, NULL);
}
static void zones_async(void *u) { (void)u; push(zones_build, 0, NULL, NULL); }
static void zones_cb(lv_event_t *e) { (void)e; lv_async_call(zones_async, NULL); }

/* Wi-Fi: the sync of time and GPS help, saved networks, one network ---------------------------------- */
static lv_obj_t *s_wr_text;

static void wifi_run_tick(void)
{
    if (!s_wr_text) return;
    char t[96];
    wifi_aid_status(t, sizeof t);
    lv_label_set_text(s_wr_text, t[0] ? tr(t) : "...");
}

static void wifi_run_close(void)
{
    s_wr_text = NULL;
    wifi_aid_stop();
}

static void wifi_run_build(lv_obj_t *root, int arg)   /* 1 = GPS help too */
{
    title_bar(root, "Collegamento");
    s_wr_text = lbl(root, &lv_font_montserrat_14, &theme_st_text);
    lv_obj_set_pos(s_wr_text, 10, TITLE_H + 10);
    lv_obj_set_width(s_wr_text, LCD_H_RES - 20);
    lv_label_set_long_mode(s_wr_text, LV_LABEL_LONG_WRAP);
    esp_err_t err = arg ? wifi_aid_start_epo() : wifi_aid_start();   /* one still running goes on */
    if (err != ESP_OK) {
        lv_label_set_text(s_wr_text, err == ESP_ERR_INVALID_STATE ? "Wi-Fi occupato, riprova tra poco" : "Non riesco ad avviare il Wi-Fi.");
        s_wr_text = NULL;   /* the tick would write the outcome of an older sync over it */
        return;
    }
    wifi_run_tick();
}

static void wifi_run_async(void *u)
{
    if (!wifi_gate()) return;
    ov_wifi_set_t set;
    if (!ov_wifi_copy(&set)) { ui_toast_icon(UI_TOAST_WARN, storage_text()); return; }
    if (!set.n) { ui_toast_icon(UI_TOAST_INFO, "Nessuna rete salvata."); return; }
    push(wifi_run_build, (int)(intptr_t)u, wifi_run_tick, wifi_run_close);
}
static void wifi_run_cb(lv_event_t *e) { lv_async_call(wifi_run_async, lv_event_get_user_data(e)); }

static void wifi_forget_ok(int i)
{
    if (!ov_wifi_remove(i)) {
        ov_store_take_failed();   /* told here */
        ui_toast_icon(UI_TOAST_WARN, "Non riuscito, riprova");
        return;
    }
    pop();   /* this network's page; its close hook refreshes the list */
}

static void wifi_forget_async(void *u)
{
    confirm("Dimenticare la rete?", "Il dispositivo cancella nome e password. Si potr\xC3\xA0 aggiungerla di nuovo dal telefono.", "Dimentica", true, wifi_forget_ok, (int)(intptr_t)u);
}
static void wifi_forget_cb(lv_event_t *e) { lv_async_call(wifi_forget_async, lv_event_get_user_data(e)); }

static void wifi_net_build(lv_obj_t *root, int i)
{
    const ov_wifi_net_t *n = ov_wifi_get(i);
    title_bar(root, n ? n->ssid : "Rete");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    if (!n) return;
    val_row(list, "Cambia password", NULL, "", kb_open_cb, KB_ARG(KB_PASS, i, 0));
    end_button(list, B_RED, &ov_icon_trash_22, "Dimentica la rete", wifi_forget_cb, (void *)(intptr_t)i);
}

static void wifi_net_async(void *u) { push(wifi_net_build, (int)(intptr_t)u, NULL, page_closed); }
static void wifi_net_cb(lv_event_t *e) { lv_async_call(wifi_net_async, lv_event_get_user_data(e)); }

/* networks nearby: a saved one is used, an open one saved at once, the others ask for the password */
static bool s_wscan;

static void wscan_pick_async(void *u)
{
    const ov_wifi_seen_t *s = ov_scan_get((int)(intptr_t)u);
    if (!s) return;
    for (int i = 0; i < ov_wifi_count(); i++)
        if (!strcmp(ov_wifi_get(i)->ssid, s->ssid)) {
            push(wifi_net_build, i, NULL, page_closed);
            return;
        }
    snprintf(s_kb_ssid, sizeof s_kb_ssid, "%s", s->ssid);
    if (s->open) {
        wifi_add_told(s_kb_ssid, "", "Rete non valida");
        rebuild_top();
        return;
    }
    kb_open_async(KB_ARG(KB_PASS, KB_FOUND, 1));
}
static void wscan_pick_cb(lv_event_t *e) { lv_async_call(wscan_pick_async, lv_event_get_user_data(e)); }

static bool wscan_start(void)
{
    esp_err_t err = ov_scan_start();
    s_wscan = err == ESP_OK;
    if (err == ESP_ERR_INVALID_STATE) ui_toast_icon(UI_TOAST_INFO, "Wi-Fi occupato, riprova tra poco");
    else if (err != ESP_OK) ui_toast_icon(UI_TOAST_WARN, "Non riesco ad accendere il Wi-Fi.");
    return s_wscan;
}

static void wscan_again_async(void *u) { (void)u; if (wifi_gate() && wscan_start()) rebuild_top(); }
static void wscan_again_cb(lv_event_t *e) { (void)e; if (!s_wscan) lv_async_call(wscan_again_async, NULL); }

static void wscan_tick(void)
{
    if (!s_wscan || ov_scan_busy()) return;
    s_wscan = false;
    rebuild_top();
}

static void wscan_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Reti vicine");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    ov_button(list, B_MAIN, NULL, "Cerca di nuovo", BTN_H, wscan_again_cb, NULL);
    if (s_wscan) { note(list, "Cerco le reti..."); return; }
    for (int i = 0; i < ov_scan_count(); i++) {
        const ov_wifi_seen_t *s = ov_scan_get(i);
        bool saved = false;
        for (int k = 0; k < ov_wifi_count(); k++) saved |= !strcmp(ov_wifi_get(k)->ssid, s->ssid);
        val_row(list, s->ssid, saved ? "Salvata" : s->open ? "Aperta" : "Serve la password", "", wscan_pick_cb, (void *)(intptr_t)i);
    }
    if (!ov_scan_count())
        note(list, ov_scan_failed() ? "Non riesco ad accendere il Wi-Fi." : "Nessuna rete trovata.");
}

static void wscan_async(void *u)
{
    (void)u;
    if (!wifi_gate() || !wscan_start()) return;
    push(wscan_build, 0, wscan_tick, NULL);
}
static void wscan_cb(lv_event_t *e) { (void)e; lv_async_call(wscan_async, NULL); }

static void wifi_nets_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Reti Wi-Fi");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H - PIN_H);
    pinned_button(root, B_MAIN, NULL, "Cerca reti", wscan_cb, NULL);
    for (int i = 0; i < ov_wifi_count(); i++)
        val_row(list, ov_wifi_get(i)->ssid, ov_wifi_get(i)->pass[0] ? "Salvata" : "Aperta", "", wifi_net_cb, (void *)(intptr_t)i);
    if (ov_wifi_count() < OV_WIFI_MAX) val_row(list, "Scrivi una rete", NULL, "", kb_open_cb, KB_ARG(KB_SSID, 0, 0));
    val_row(list, "Aggiungi dal telefono", NULL, "", receive_cb, NULL);
    ov_wifi_set_t set;
    if (!ov_wifi_copy(&set)) note(list, storage_text());
    else if (!set.n) note(list, "Nessuna rete salvata.");
}

static void wifi_nets_async(void *u) { (void)u; push(wifi_nets_build, 0, NULL, page_closed); }
static void wifi_menu_cb(lv_event_t *e) { (void)e; lv_async_call(wifi_nets_async, NULL); }

static void snd_keys_cb(lv_event_t *e) { config_get()->sound_keys = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED); config_save(); }
static void snd_touch_cb(lv_event_t *e) { config_get()->sound_touch = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED); config_save(); }
static void snd_sys_cb(lv_event_t *e) { config_get()->sound_system = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED); config_save(); }

static void sound_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Suoni");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    tog_row(list, "Suono dei tasti", config_get()->sound_keys, snd_keys_cb, NULL);
    tog_row(list, "Suono del tocco", config_get()->sound_touch, snd_touch_cb, NULL);
    tog_row(list, "Suoni degli avvisi", config_get()->sound_system, snd_sys_cb, NULL);
    info(root, "I tasti sono quelli fisici. Il suono del tocco riguarda lo schermo. Gli avvisi sono quelli di giro, percorso e curve.");
}
static void sound_async(void *u) { (void)u; push(sound_build, 0, NULL, NULL); }
static void sound_cb(lv_event_t *e) { (void)e; lv_async_call(sound_async, NULL); }

static void act_set_async(void *u) { (void)u; push(act_set_build, 0, NULL, NULL); }
static void profile_async(void *u) { (void)u; push(profile_build, 0, NULL, NULL); }
static void profile_cb(lv_event_t *e) { (void)e; lv_async_call(profile_async, NULL); }
static void climb_set_async(void *u) { (void)u; push(climb_set_build, 0, NULL, NULL); }
static void remind_set_async(void *u) { (void)u; push(remind_set_build, 0, NULL, NULL); }
static void screen_set_async(void *u) { (void)u; push(screen_set_build, 0, screen_set_tick, screen_set_close); }
static void bikes_async(void *u) { (void)u; push(bikes_build, 0, NULL, NULL); }
static void act_set_cb(lv_event_t *e) { (void)e; lv_async_call(act_set_async, NULL); }
static void climb_set_cb(lv_event_t *e) { (void)e; lv_async_call(climb_set_async, NULL); }
static void remind_set_cb(lv_event_t *e) { (void)e; lv_async_call(remind_set_async, NULL); }
static void screen_set_cb(lv_event_t *e) { (void)e; lv_async_call(screen_set_async, NULL); }
static void bikes_cb(lv_event_t *e) { (void)e; lv_async_call(bikes_async, NULL); }

/* keys ------------------------------------------------------------------------------ */
static void keys_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Pulsanti");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    static const char *const k_title[] = { "Sinistro", "Destro", "Accensione" };
    static const struct { const char *name; int kind; } k_place[] = { { "In corsa", PK_KEY_RIDE }, { "Home", PK_KEY_HOME }, { "Altre pagine", PK_KEY_MENU } };
    for (int p = 0; p < 3; p++) {
        note(list, k_place[p].name);
        for (int i = 0; i < OV_KEY_COUNT; i++) {
            int kind = k_place[p].kind + i, v = pk_get(kind);
            val_row(list, k_title[i], v ? k_picker[kind].name[v] : "Nessuna", "", pick_open_cb, (void *)(intptr_t)kind);   /* below: side by side the longer ones do not fit */
        }
    }
    info(root, "Sinistro e destro sono sul bordo inferiore, accensione su quello superiore. Tenendo premuto: accensione spegne, destro termina la corsa.");
}

/* phone notifications: what is shown and how; the Bluetooth switch is in Connections */
static void notif_on_cb(lv_event_t *e)
{
    bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    config_get()->notif_off = !on;
    if (!on) ov_notify_clear();   /* nothing waits in the queue */
    config_save();
}
static void notif_snd_cb(lv_event_t *e) { config_get()->notif_mute = !lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED); config_save(); }
static void notif_text_cb(lv_event_t *e) { config_get()->notif_title_only = !lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED); config_save(); }

static void notif_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Notifiche");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    tog_row(list, "Mostra le notifiche", !config_get()->notif_off, notif_on_cb, NULL);
    tog_row(list, "Suono", !config_get()->notif_mute, notif_snd_cb, NULL);
    tog_row(list, "Mostra il testo", !config_get()->notif_title_only, notif_text_cb, NULL);
    info(root, "Arrivano dal telefono via Bluetooth, che si accende in Connessioni. Senza testo si vede solo il titolo. Il testo non viene salvato.");
}
static void notif_async(void *u) { (void)u; push(notif_build, 0, NULL, NULL); }
static void notif_cb(lv_event_t *e) { (void)e; lv_async_call(notif_async, NULL); }

static void wifi_sw_cb(lv_event_t *e)
{
    config_get()->wifi_on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    config_save();
    ov_bar_apply();   /* the icon in the status bar */
    lv_async_call(async_rebuild, NULL);   /* the row of the automatic updates */
}

static void autoupd_cb(lv_event_t *e)
{
    config_get()->auto_update = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    config_save();
}

static void bt_cb(lv_event_t *e)
{
    config_get()->bt_on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    config_save();
    ov_bt_apply();
    ov_bar_apply();   /* the icon in the status bar */
}

/* the paired phone: its state, and forgetting it. The radio task does the work (ov_bt.h), the ticks show what changed */
#define PHONE_BUSY (-1)
#define PHONE_HIDDEN (-2)       /* Bluetooth off: the stored keys may not have been read yet, so the row is not shown */
static int s_phone_drawn;       /* what the page on top shows */
static bool s_phone_asked;      /* asked from here: the result is still to be told */

static int phone_look(void)
{
    if (!ov_bt_available() || !config_get()->bt_on) return PHONE_HIDDEN;
    return ov_bt_forget_state() == OV_BT_FORGET_BUSY ? PHONE_BUSY : (int)ov_bt_phone();
}

static const char *phone_text(int look)
{
    return look == PHONE_BUSY ? "Attendi..." : look == OV_BT_PHONE_LINKED ? "Collegato" : look == OV_BT_PHONE_PAIRED ? "Abbinato" : look == OV_BT_PHONE_UNKNOWN ? "Non disponibile" : "Nessuno";
}

static void phone_tick(void)   /* also of Connections: the rider may go back before the end */
{
    ov_bt_forget_t r = ov_bt_forget_state();
    if (s_phone_asked && r != OV_BT_FORGET_BUSY) {
        s_phone_asked = false;
        bool ok = r == OV_BT_FORGET_DONE;
        ui_toast_icon(ok ? UI_TOAST_OK : UI_TOAST_WARN, ok ? "Telefono dimenticato" : "Non riuscito, riprova");
    }
    if (phone_look() != s_phone_drawn) rebuild_top();
}

/* a result nobody was there to see is not told later */
static void phone_open(void) { if (ov_bt_forget_state() != OV_BT_FORGET_BUSY) s_phone_asked = false; }

static void phone_forget_ok(int arg)
{
    (void)arg;
    s_phone_asked = true;
    ov_bt_forget();
    phone_tick();
}

static void phone_forget_async(void *u)
{
    (void)u;
    confirm("Dimenticare il telefono?", "Le notifiche non arriveranno pi\xC3\xB9. Rimuovi OpenVelo anche dal Bluetooth del telefono.", "Dimentica", true, phone_forget_ok, 0);
}
static void phone_forget_cb(lv_event_t *e) { (void)e; lv_async_call(phone_forget_async, NULL); }

static void phone_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Telefono");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    int look = s_phone_drawn = phone_look();
    val_row(list, "Stato", NULL, phone_text(look), NULL, NULL);
    if (look == OV_BT_PHONE_PAIRED || look == OV_BT_PHONE_LINKED)
        end_button(list, B_RED, &ov_icon_trash_22, "Dimentica il telefono", phone_forget_cb, NULL);
    else if (look == OV_BT_PHONE_NONE)
        note(list, "Per abbinarlo: su iPhone scegli OpenVelo nelle impostazioni Bluetooth, su Android usa l'app OpenVelo Notify.");
    else if (look == OV_BT_PHONE_UNKNOWN)
        note(list, "Non riesco a leggere il telefono abbinato. Riavvia il dispositivo.");
    info(root, "Si abbina un telefono alla volta: uno nuovo prende il posto di quello di prima.");
}
static void phone_async(void *u) { (void)u; phone_open(); push(phone_build, 0, phone_tick, page_closed); }
static void phone_cb(lv_event_t *e) { (void)e; lv_async_call(phone_async, NULL); }

/* connections: Wi-Fi, saved networks, automatic updates, Bluetooth, the phone, phone notifications; Strava is not there yet */
static void services_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Connessioni");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    tog_row(list, "Wi-Fi", config_get()->wifi_on, wifi_sw_cb, NULL);
    {
        char c[16];
        snprintf(c, sizeof c, "%d", ov_wifi_count());
        val_row(list, "Reti Wi-Fi", NULL, c, wifi_menu_cb, NULL);
    }
    if (config_get()->wifi_on) tog_row(list, "Aggiornamenti automatici", config_get()->auto_update, autoupd_cb, NULL);   /* without Wi-Fi no server is asked; a copy already saved may still go to the receiver */
    if (ov_bt_available()) tog_row(list, "Bluetooth", config_get()->bt_on, bt_cb, NULL);
    s_phone_drawn = phone_look();
    if (s_phone_drawn != PHONE_HIDDEN) val_row(list, "Telefono", NULL, phone_text(s_phone_drawn), phone_cb, NULL);
    val_row(list, "Notifiche", NULL, "", notif_cb, NULL);
    val_row(list, "Percorsi e nomi", NULL, "", receive_cb, NULL);
    info(root, "Percorsi e nomi si caricano dal telefono via Wi-Fi. Fuori dalla corsa il Wi-Fi si collega da solo alle reti salvate; quando parti si spegne. Con gli aggiornamenti automatici, ora, dati GPS e avviso di nuove versioni arrivano da Internet; niente si installa da solo. Strava non è ancora disponibile.");
}

static void keys_async(void *u) { (void)u; push(keys_build, 0, NULL, page_closed); }
static void keys_cb(lv_event_t *e) { (void)e; lv_async_call(keys_async, NULL); }
static void services_async(void *u) { (void)u; phone_open(); push(services_build, 0, phone_tick, NULL); }
static void services_cb(lv_event_t *e) { (void)e; lv_async_call(services_async, NULL); }

static void settings_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Impostazioni");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    lv_obj_set_style_pad_row(list, GAP_S, 0);
    nav_row(list, &ov_icon_user_17, DISC_PROFILE, "Profilo", NULL, profile_cb, NULL, NULL);
    nav_row(list, &ov_icon_heart_17, DISC_HEART, "Zone", NULL, zones_cb, NULL, NULL);
    nav_row(list, &ov_icon_gravel_17, DISC_ACTIVITY, "Attività", NULL, act_set_cb, NULL, NULL);
    nav_row(list, &ov_icon_bike_17, DISC_BIKE, "Bici", NULL, bikes_cb, NULL, NULL);
    nav_row(list, &ov_icon_map_17, DISC_MAP, "Mappa", NULL, map_set_cb, NULL, NULL);
    nav_row(list, &ov_icon_mount_17, DISC_CLIMB, "Salite", NULL, climb_set_cb, NULL, NULL);
    nav_row(list, &ov_icon_note_17, DISC_REMIND, "Promemoria", NULL, remind_set_cb, NULL, NULL);
    nav_row(list, &ov_icon_brightness_17, DISC_SCREEN, "Schermo", NULL, screen_set_cb, NULL, NULL);
    nav_row(list, &ov_icon_speaker_17, DISC_AUDIO, "Suoni", NULL, sound_cb, NULL, NULL);
    nav_row(list, &ov_icon_globe_17, DISC_LANG, "Lingua e regione", NULL, lang_set_cb, NULL, NULL);
    nav_row(list, &ov_icon_phone_wifi_17, DISC_SERVICES, "Connessioni", NULL, services_cb, NULL, NULL);
    nav_row(list, &ov_icon_keys_17, DISC_KEYS, "Pulsanti", NULL, keys_cb, NULL, NULL);
    nav_row(list, &ov_icon_gear_17, DISC_SYSTEM, "Sistema", NULL, system_set_cb, NULL, NULL);
}

void ov_pages_open_settings(void) { push(settings_build, 0, NULL, NULL); }

/* names sent by the phone page (ov_upload): applied here, on the screen task; and settings that could not be saved */
static void phone_names_cb(lv_timer_t *t)
{
    (void)t;
    if (ov_store_take_failed()) ui_toast_icon(UI_TOAST_WARN, "Non riesco a salvare");   /* a setting, from any page or task */
    ov_upload_wifi_t w;
    if (ov_upload_take_wifi(&w)) {
        wifi_add_told(w.ssid, w.pass, "Rete non valida");
        memset(&w, 0, sizeof w);
        if (s_depth && s_st[s_depth - 1].build != receive_build) rebuild_top();
    }
    ov_upload_profile_t p;
    if (!ov_upload_take_profile(&p)) return;
    if (p.name[0]) {
        snprintf(config_get()->name, sizeof config_get()->name, "%s", p.name);
        config_save();
    }
    for (int i = 0; i < OV_UPLOAD_BIKES; i++)
        if (p.bike[i][0]) ov_bikes_set_name(i, p.bike[i]);
    for (int i = 0; i < OV_UPLOAD_ACTS; i++)
        if (p.activity[i][0]) ov_profile_set_name(i, p.activity[i]);
    if (s_depth && s_st[s_depth - 1].build != receive_build) rebuild_top();   /* not the receive page: it would restart the server */
}

void ov_pages_init(void (*start_ride)(void), void (*end_ride)(void))
{
    s_start = start_ride;
    s_end = end_ride;
    lv_timer_create(phone_names_cb, 700, NULL);
    lv_timer_create(news_cb, 3000, NULL);
}

/* ---- control centre: pulled down from the status bar -------------------------------- */
static lv_obj_t *s_cc;

static lv_obj_t *s_cc_slider;
static lv_timer_t *s_cc_timer;

static void cc_close(void)
{
    if (s_cc_timer) { lv_timer_delete(s_cc_timer); s_cc_timer = NULL; }
    s_cc_slider = NULL;
    ov_beep_hush_touch(false);   /* the sheet may go while the mute tile is pressed: no release event then */
    if (s_cc) { lv_obj_delete(s_cc); s_cc = NULL; }
}

/* with the automatic brightness on the slider follows the level in use, unless a finger is on it */
static void cc_tick_cb(lv_timer_t *t)
{
    (void)t;
    const app_cfg_t *c = config_get();
    if (!s_cc_slider || !c->backlight_auto || lv_obj_has_state(s_cc_slider, LV_STATE_PRESSED)) return;
    lv_slider_set_value(s_cc_slider, ov_autobl_shown(c->backlight_auto, c->backlight, c->backlight_bias), LV_ANIM_OFF);
}
static void cc_close_async(void *u) { (void)u; cc_close(); }
static void cc_dim_cb(lv_event_t *e)
{
    if (lv_event_get_target(e) == lv_event_get_current_target(e)) lv_async_call(cc_close_async, NULL);
}

static void cc_light_cb(lv_event_t *e)
{
    lv_obj_t *s = lv_event_get_target(e);
    app_cfg_t *c = config_get();
    ov_autobl_user_set(c->backlight_auto, (int)lv_slider_get_value(s), &c->backlight, &c->backlight_bias, CFG_BL_BIAS_MAX);
    if (s_backlight_cb) s_backlight_cb();
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) config_save();
}

enum { CC_LOCK, CC_THEME, CC_MUTE, CC_OFF };

static void cc_do_async(void *u)
{
    switch ((int)(intptr_t)u) {
    case CC_THEME:   /* automatic, light, dark in turn; the sheet is drawn again in the new colours */
        pk_set(PK_THEME, theme_choice() == 2 ? 0 : theme_choice() + 1);
        cc_close();
        if (s_depth) rebuild_top();
        ov_pages_open_control_center();
        return;
    case CC_LOCK: cc_close(); ov_lock_set(true); return;
    case CC_MUTE:   /* all tones off / back to the settings; the sheet is drawn again with the other icon */
        ov_beep_set_muted(!ov_beep_muted());
        cc_close();
        ov_pages_open_control_center();
        return;
    default: cc_close(); ui_show_power_popup(); return;
    }
}
static void cc_do_cb(lv_event_t *e) { lv_async_call(cc_do_async, lv_event_get_user_data(e)); }

/* sheet = panel, tiles = bg (inset), slider track = line (visible on the sheet); all follow the theme */
static lv_color_t cc_sheet_color(void) { return theme_colors()->panel; }
static lv_color_t cc_tile_color(void) { return theme_colors()->bg; }
static lv_color_t cc_track_color(void) { return theme_colors()->line; }

/* the click of the touch is sent when the finger leaves, before this tap mutes: stop it for the mute tile */
static void cc_hush_cb(lv_event_t *e)
{
    ov_beep_hush_touch(lv_event_get_code(e) == LV_EVENT_PRESSED && !ov_beep_muted());
}

static void cc_tile(lv_obj_t *grid, const lv_image_dsc_t *ic, int what)   /* icon only, as in the canvas */
{
    bool idle = what == CC_MUTE && !ov_beep_any_on();   /* every sound is off in the settings: nothing to mute, grey tile */
    lv_obj_t *t = plain(grid);
    lv_obj_set_size(t, 105, 62);
    if (!idle) lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(t, cc_tile_color(), 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(t, R_BOX, 0);
    lv_obj_set_style_bg_color(t, theme_colors()->line, LV_STATE_PRESSED);
    lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(t, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    img(t, ic, idle ? theme_colors()->muted : theme_colors()->fg);
    if (idle) return;
    lv_obj_add_event_cb(t, cc_do_cb, LV_EVENT_CLICKED, (void *)(intptr_t)what);
    if (what == CC_MUTE) {
        lv_obj_add_event_cb(t, cc_hush_cb, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(t, cc_hush_cb, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(t, cc_hush_cb, LV_EVENT_PRESS_LOST, NULL);
    }
}

void ov_pages_open_control_center(void)
{
    static const lv_image_dsc_t *const mode_icon[] = { &ov_icon_sun_22, &ov_icon_moon_22, &ov_icon_themeauto_22 };   /* day, night, auto */
    if (s_cc) return;
    s_cc = plain(lv_layer_top());   /* the dim part is not clickable: a tap there reaches this */
    lv_obj_set_size(s_cc, LCD_H_RES, LCD_V_RES);
    lv_obj_add_flag(s_cc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(s_cc, 0, 0);
    lv_obj_set_style_bg_opa(s_cc, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(s_cc, cc_dim_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *dim = plain(s_cc);
    lv_obj_set_size(dim, LCD_H_RES, LCD_V_RES - 28);
    lv_obj_set_pos(dim, 0, 28);
    lv_obj_set_style_bg_color(dim, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(dim, LV_OPA_50, 0);

    lv_obj_t *sheet = plain(s_cc);
    lv_obj_set_size(sheet, LCD_H_RES, 196);
    lv_obj_set_pos(sheet, 0, 28);   /* under the status bar, which stays readable */
    lv_obj_add_flag(sheet, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(sheet, cc_sheet_color(), 0);
    lv_obj_set_style_bg_opa(sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(sheet, R_PANEL, 0);   /* rounded at the bottom; the strip below squares the top corners */
    lv_obj_set_style_border_width(sheet, 1, 0);
    lv_obj_set_style_border_side(sheet, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(sheet, theme_colors()->line, 0);

    lv_obj_t *top = plain(sheet);
    lv_obj_set_size(top, LCD_H_RES, 24);
    lv_obj_set_pos(top, 0, 0);
    lv_obj_set_style_bg_color(top, cc_sheet_color(), 0);
    lv_obj_set_style_bg_opa(top, LV_OPA_COVER, 0);
    lv_obj_t *sun = img(sheet, &ov_icon_brightness_22, theme_colors()->muted);
    lv_obj_set_pos(sun, 12, 8);
    lv_obj_t *sl = lv_slider_create(sheet);
    lv_obj_set_size(sl, 170, 10);
    lv_obj_set_pos(sl, 46, 14);
    lv_slider_set_range(sl, OV_AUTOBL_MIN, OV_AUTOBL_MAX);
    {
        const app_cfg_t *c = config_get();
        lv_slider_set_value(sl, ov_autobl_shown(c->backlight_auto, c->backlight, c->backlight_bias), LV_ANIM_OFF);
    }
    s_cc_slider = sl;
    s_cc_timer = lv_timer_create(cc_tick_cb, 1000, NULL);
    lv_obj_set_style_bg_color(sl, cc_track_color(), LV_PART_MAIN);
    lv_obj_set_style_bg_color(sl, theme_colors()->accent, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, theme_colors()->accent, LV_PART_KNOB);
    lv_obj_set_ext_click_area(sl, 12);
    lv_obj_add_event_cb(sl, cc_light_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(sl, cc_light_cb, LV_EVENT_RELEASED, NULL);

    lv_obj_t *grid = plain(sheet);
    lv_obj_set_size(grid, 220, 132);
    lv_obj_set_pos(grid, 10, 42);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(grid, GAP, 0);
    lv_obj_set_style_pad_column(grid, GAP_M, 0);
    cc_tile(grid, &ov_icon_lock_22, CC_LOCK);
    cc_tile(grid, mode_icon[theme_choice()], CC_THEME);
    cc_tile(grid, ov_beep_muted() || !ov_beep_any_on() ? &ov_icon_mute_22 : &ov_icon_speaker_22, CC_MUTE);
    cc_tile(grid, &ov_icon_power_22, CC_OFF);

    lv_obj_t *grip = plain(sheet);
    lv_obj_set_size(grip, 40, 4);
    lv_obj_set_pos(grip, (LCD_H_RES - 40) / 2, 184);
    lv_obj_set_style_radius(grip, 2, 0);
    lv_obj_set_style_bg_color(grip, theme_colors()->line, 0);
    lv_obj_set_style_bg_opa(grip, LV_OPA_COVER, 0);
}

void ov_pages_toggle_control_center(void)
{
    if (s_cc) cc_close();
    else ov_pages_open_control_center();
}
