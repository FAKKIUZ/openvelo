/* The next turn cell of a data page: what it shows in each state, the arrow, room for the longest texts. Uses the simulator objects.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include "fields.h"
#include "l10n.h"
#include "mapnames.h"
#include "ov_nav.h"
#include "ov_tr.h"
#include "ov_turncell.h"
#include "theme.h"
#include "ui_fonts.h"
#include "units.h"

static int s_bad;
#define CHECK(c) do { if (!(c)) { s_bad++; printf("line %d (cell %d, language %d): %s\n", __LINE__, s_h, l10n_current(), #c); } } while (0)

static int s_h, s_arrows, s_side;
static float s_angle;
static bool s_feet;
static ov_nav_next_t s_nav;
void ov_nav_next(ov_nav_next_t *out) { *out = s_nav; }
void ov_nav_arrow(lv_obj_t *canvas, uint32_t *pix, int side, float angle)
{
    s_arrows++;
    s_side = side;
    s_angle = angle;
    for (int i = 0; i < side * side; i++) pix[i] = 0xffffffff;   /* the whole buffer: too small a one shows with ASan */
    lv_canvas_set_buffer(canvas, pix, side, side, LV_COLOR_FORMAT_ARGB8888);
}
const char *field_name(field_id_t id) { (void)id; return tr("Next turn"); }
double units_conv(const char *unit, double v) { (void)unit; return s_feet ? v * 3.28084 : v; }
const char *units_label(const char *unit) { return s_feet ? "ft" : unit; }
void mapnames_fold(char *dst, const char *src, size_t n) { snprintf(dst, n, "%s", *src == '?' ? "" : src); }   /* "?": a name we cannot write */

static int s_flushed;
static uint8_t s_px[240 * 320 * 2];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) { (void)a; (void)px; s_flushed++; lv_display_flush_ready(d); }

enum { NAME, TILE, DIST, UNIT };   /* then the street (tall cell only) and the message, which is the last */
static lv_obj_t *kid(lv_obj_t *o, int i) { return lv_obj_get_child(o, i); }
static bool shows(lv_obj_t *l, const char *t) { return !strcmp(lv_label_get_text(l), t); }
static bool hidden(lv_obj_t *o) { return lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN); }
static bool inside(lv_obj_t *o, int h)
{
    int x = lv_obj_get_x(o), y = lv_obj_get_y(o);
    return x >= 0 && y >= 0 && x + lv_obj_get_width(o) <= 240 && y + lv_obj_get_height(o) <= h;
}
static bool apart(lv_obj_t *a, lv_obj_t *b)
{
    return lv_obj_get_x(a) + lv_obj_get_width(a) <= lv_obj_get_x(b) || lv_obj_get_x(b) + lv_obj_get_width(b) <= lv_obj_get_x(a) ||
           lv_obj_get_y(a) + lv_obj_get_height(a) <= lv_obj_get_y(b) || lv_obj_get_y(b) + lv_obj_get_height(b) <= lv_obj_get_y(a);
}
static void set(ov_nav_state_t s, float m, float angle, const char *name)
{
    s_nav = (ov_nav_next_t){ .state = s, .dist_m = m, .angle = angle };
    snprintf(s_nav.name, sizeof s_nav.name, "%s", name);
}

int main(void)
{
    lv_init();
    ui_fonts_init();
    lv_display_t *d = lv_display_create(240, 320);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, s_px, NULL, sizeof s_px, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);
    theme_init(THEME_LIGHT);
    static const int k_h[] = { 58, 57, 49, 116, 99 };   /* 2x1 and 2x2: a ride, with the route bar, the editor */
    for (int lang = 0; lang < LANG_COUNT; lang++) {
        l10n_set(lang);
        for (int c = 0; c < 5; c++) {
            int h = s_h = k_h[c];
            bool tall = h > 80;
            s_feet = false;
            s_arrows = 0;
            set(OV_NAV_SEARCH, 0, 0, "");
            lv_obj_t *o = ov_turncell_create(lv_screen_active(), 240, h, false);
            lv_obj_t *msg = kid(o, tall ? 5 : 4);
            CHECK(lv_obj_get_child_count(o) == (tall ? 6u : 5u));

            /* without a turn: name and message, no arrow, no old distance */
            static const char *const k_msg[] = { NULL, "Nessun percorso", "Cerco il GPS...", "Fuori percorso", "Senso contrario", "Nessuna svolta vicina" };
            for (int s = OV_NAV_SEARCH; s <= OV_NAV_NONE; s++) {
                set((ov_nav_state_t)s, 0, 0, "");
                ov_turncell_update(o);
                lv_obj_update_layout(o);
                CHECK(!hidden(msg) && shows(msg, s ? ov_tr(k_msg[s]) : "--") && hidden(kid(o, TILE)) && hidden(kid(o, DIST)) && hidden(kid(o, UNIT)));
                CHECK(inside(msg, h) && lv_obj_get_height(msg) < 30 && apart(msg, kid(o, NAME)));   /* one line */
                CHECK(shows(kid(o, NAME), tr("Next turn")));
            }
            CHECK(!s_arrows);

            /* a turn: distance to 10 m, angle to 45 degrees */
            set(OV_NAV_TURN, 118, 80, "Via Roma");
            ov_turncell_update(o);
            CHECK(hidden(msg) && !hidden(kid(o, TILE)) && shows(kid(o, DIST), "120") && shows(kid(o, UNIT), "m"));
            CHECK(s_arrows == 1 && s_angle == 90 && s_side == lv_obj_get_width(kid(o, TILE)) && s_side >= (tall ? 48 : 40));
            CHECK(shows(kid(o, tall ? 4 : NAME), "Via Roma") && (!tall || shows(kid(o, NAME), tr("Next turn"))));

            /* nothing changed: nothing is drawn; a metre less: the same text; another angle: another arrow */
            lv_refr_now(d);
            s_flushed = 0;
            s_nav.dist_m = 117;
            ov_turncell_update(o);
            lv_refr_now(d);
            CHECK(!s_flushed && s_arrows == 1);
            s_nav.angle = -45;
            ov_turncell_update(o);
            CHECK(s_arrows == 2 && s_angle == -45);

            /* the longest texts, in feet: apart, inside the cell */
            s_feet = true;
            set(OV_NAV_TURN, 400, 0, "Strada provinciale della Valle Seriana inferiore");
            ov_turncell_update(o);
            lv_obj_update_layout(o);
            CHECK(shows(kid(o, DIST), "1310") && shows(kid(o, UNIT), "ft"));
            for (int i = 0; i < (tall ? 5 : 4); i++) {
                CHECK(inside(kid(o, i), h));
                for (int j = 0; j < i; j++) CHECK(apart(kid(o, i), kid(o, j)));
            }
            lv_refr_now(d);
            s_flushed = 0;
            ov_turncell_update(o);   /* a name cut with dots is not set again */
            lv_refr_now(d);
            CHECK(!s_flushed);

            /* no name, or one we cannot write: the name of the data is back */
            set(OV_NAV_TURN, 3, 0, "?");
            ov_turncell_update(o);
            CHECK(shows(kid(o, NAME), tr("Next turn")) && (!tall || shows(kid(o, 4), "")) && shows(kid(o, DIST), "10"));
            lv_obj_delete(o);
        }
    }
    /* in the editor: an example until there is a turn; it follows by itself, and stops when it is deleted */
    s_feet = false;
    for (int s = OV_NAV_SEARCH; s <= OV_NAV_NONE; s++) {
        set((ov_nav_state_t)s, 0, 0, "");
        lv_obj_t *x = ov_turncell_create(lv_screen_active(), 240, s_h = 99, true);
        lv_obj_update_layout(x);
        CHECK(hidden(kid(x, 5)) && !hidden(kid(x, TILE)) && shows(kid(x, DIST), "200") && shows(kid(x, 4), "Via Roma") && s_angle == 90);
        lv_obj_delete(x);
    }
    set(OV_NAV_SEARCH, 0, 0, "");
    lv_obj_t *o = ov_turncell_create(lv_screen_active(), 240, s_h = 49, true);
    set(OV_NAV_TURN, 118, 90, "");
    lv_tick_inc(600);
    lv_timer_handler();
    CHECK(!hidden(kid(o, TILE)) && shows(kid(o, DIST), "120"));
    lv_obj_delete(o);
    s_arrows = 0;
    s_nav.angle = -90;
    lv_tick_inc(600);
    lv_timer_handler();
    CHECK(!s_arrows);

    if (!s_bad) printf("test_turncell: ok\n");
    return s_bad != 0;
}
