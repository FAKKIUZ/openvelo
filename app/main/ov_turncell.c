/* openvelo: the next turn cell, see ov_turncell.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ov_turncell.h"
#include "fields.h"
#include "mapnames.h"
#include "ov_cell.h"
#include "ov_fonts.h"
#include "ov_nav.h"
#include "ov_style.h"
#include "ov_tr.h"
#include "theme.h"
#include "ui_fonts.h"
#include "units.h"

#define TILE_MAX 72
#define STREET_H 28   /* the line of the street under a tall cell */
#define TALL_H 80     /* from here on the street has a line of its own; lower, it takes the place of the name */

typedef struct {
    lv_obj_t *name, *tile, *icon, *dist, *unit, *street, *msg;
    uint32_t *pix;   /* the arrow, side * side */
    lv_timer_t *timer;   /* in the editor */
    int w, h, side, angle;
    bool tall, alone;
    int placed;      /* the name of a low cell: 1 beside the arrow, 2 in the middle, 0 not yet */
} tcell_t;

static void free_cb(lv_event_t *e)
{
    tcell_t *c = lv_event_get_user_data(e);
    if (c->timer) lv_timer_delete(c->timer);
    free(c->pix);
    free(c);
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_style_t *style)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_add_style(l, style, 0);
    lv_label_set_text(l, "");
    return l;
}

static int text_w(const char *text, const lv_font_t *f)
{
    lv_point_t z;
    lv_text_get_size(&z, text, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return z.x;
}

/* one line, cut with dots */
static void one_line(lv_obj_t *l, const lv_font_t *f, int w)
{
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_size(l, w, lv_font_get_line_height(f));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
}

/* A label cut with dots does not give its text back: the text asked for is kept as a hash in the user data. */
static void set_text(lv_obj_t *l, const char *text)
{
    uint32_t h = 2166136261u;
    for (const char *s = text; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    if ((uint32_t)(uintptr_t)lv_obj_get_user_data(l) == h) return;
    lv_obj_set_user_data(l, (void *)(uintptr_t)h);
    lv_label_set_text(l, text);
}

static void show(lv_obj_t *o, bool on)
{
    if (on == !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void timer_cb(lv_timer_t *t) { ov_turncell_update(lv_timer_get_user_data(t)); }

lv_obj_t *ov_turncell_create(lv_obj_t *parent, int w, int h, bool alone)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);   /* a tap goes to the cell */
    tcell_t *c = calloc(1, sizeof *c);
    if (!c) return o;
    lv_obj_set_user_data(o, c);
    lv_obj_add_event_cb(o, free_cb, LV_EVENT_DELETE, c);
    c->w = w;
    c->h = h;
    c->tall = h >= TALL_H;
    c->alone = alone;
    c->angle = 1000;   /* nothing drawn yet */
    /* low cell: the arrow over the whole height, name and distance beside it; tall: name, arrow and distance, street */
    int top = c->tall ? CELL_NAME_H : CELL_PAD_V, area = h - top - (c->tall ? STREET_H : CELL_PAD_V);
    c->side = LV_MIN(area, TILE_MAX);
    int left = CELL_PAD_H + c->side + GAP, room = w - left - CELL_PAD_H;

    const lv_font_t *small = ui_font(&lv_font_montserrat_12), *mid = ui_font(&lv_font_montserrat_14), *big = ui_font(&lv_font_montserrat_20);
    const lv_font_t *cap = c->tall ? small : mid;
    c->name = label(o, cap, &theme_st_muted);
    one_line(c->name, cap, c->tall ? w - 2 * CELL_PAD_H : room);
    lv_obj_set_pos(c->name, c->tall ? CELL_PAD_H : left, CELL_PAD_V);

    c->tile = lv_obj_create(o);
    lv_obj_remove_style_all(c->tile);
    lv_obj_set_size(c->tile, c->side, c->side);
    lv_obj_set_pos(c->tile, CELL_PAD_H, top + (area - c->side) / 2);
    lv_obj_set_style_radius(c->tile, R_TILE, 0);
    lv_obj_set_style_bg_color(c->tile, lv_color_hex(OV_NAV_BLUE), 0);
    lv_obj_set_style_bg_opa(c->tile, LV_OPA_COVER, 0);
    lv_obj_remove_flag(c->tile, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    c->icon = lv_canvas_create(c->tile);

    /* the font is the largest that holds the longest distance (1310 ft): it does not change with the value */
    static const lv_font_t *const k_num[] = { &ov_font_num_72, &ov_font_num_54, &ov_font_num_36, &ov_font_num_28, &ov_font_num_22 };
    int num_top = c->tall ? top : CELL_PAD_V + lv_font_get_line_height(cap), num_h = c->tall ? area : h - num_top - CELL_PAD_V;
    const lv_font_t *num = k_num[4];
    for (int i = 0; i < 5; i++) {
        if (lv_font_get_line_height(k_num[i]) > num_h || text_w("8888", k_num[i]) + GAP_XS + text_w("ft", mid) > room) continue;
        num = k_num[i];
        break;
    }
    c->dist = label(o, num, &theme_st_text);
    c->unit = label(o, mid, &theme_st_muted);
    int num_y = num_top + (num_h - lv_font_get_line_height(num)) / 2;
    lv_obj_set_pos(c->dist, left, num_y);
    lv_obj_set_y(c->unit, num_y + lv_font_get_line_height(num) - lv_font_get_line_height(mid));

    if (c->tall) {
        c->street = label(o, big, &theme_st_text);
        one_line(c->street, big, w - 2 * CELL_PAD_H);
        lv_obj_set_pos(c->street, CELL_PAD_H, h - STREET_H);
    }
    c->msg = label(o, big, &theme_st_muted);
    lv_obj_set_width(c->msg, w - 2 * CELL_PAD_H);
    lv_obj_set_style_text_align(c->msg, LV_TEXT_ALIGN_CENTER, 0);
    if (alone) c->timer = lv_timer_create(timer_cb, 500, o);
    ov_turncell_update(o);
    return o;
}

static const char *message(ov_nav_state_t s)
{
    switch (s) {
    case OV_NAV_NO_ROUTE: return ov_tr("Nessun percorso");
    case OV_NAV_NO_GPS:   return ov_tr("Cerco il GPS...");
    case OV_NAV_OFF_ROUTE: return ov_tr("Fuori percorso");
    case OV_NAV_BACKWARDS: return ov_tr("Senso contrario");
    case OV_NAV_NONE:     return ov_tr("Nessuna svolta vicina");
    default:              return "--";   /* the search has just begun */
    }
}

void ov_turncell_update(lv_obj_t *obj)
{
    tcell_t *c = lv_obj_get_user_data(obj);
    if (!c) return;
    ov_nav_next_t n;
    ov_nav_next(&n);
    if (c->alone && n.state != OV_NAV_TURN) n = (ov_nav_next_t){ .state = OV_NAV_TURN, .dist_m = 200, .angle = 90, .name = "Via Roma" };
    bool turn = n.state == OV_NAV_TURN;
    show(c->tile, turn);
    show(c->dist, turn);
    show(c->unit, turn);
    if (c->street) show(c->street, turn);
    show(c->msg, !turn);
    const char *title = field_name(FIELD_NEXT_TURN);
    /* without a turn the name is in the middle of the cell, as in the other cells */
    if (!c->tall && c->placed != (turn ? 1 : 2)) {   /* only when it changes: a style set again draws the cell again */
        c->placed = turn ? 1 : 2;
        int left = turn ? CELL_PAD_H + c->side + GAP : CELL_PAD_H;
        lv_obj_set_x(c->name, left);
        lv_obj_set_width(c->name, c->w - left - CELL_PAD_H);
        lv_obj_set_style_text_align(c->name, turn ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_CENTER, 0);
    }
    if (!turn) {
        set_text(c->name, title);
        const char *text = message(n.state);
        const lv_font_t *f = ui_font(&lv_font_montserrat_20);
        if (text_w(text, f) > c->w - 2 * CELL_PAD_H) f = ui_font(&lv_font_montserrat_14);
        if (lv_obj_get_style_text_font(c->msg, 0) != f) lv_obj_set_style_text_font(c->msg, f, 0);
        set_text(c->msg, text);
        lv_obj_set_y(c->msg, CELL_NAME_H + (c->h - CELL_NAME_H - CELL_PAD_V - lv_font_get_line_height(f)) / 2);
        return;
    }
    char plain[OV_TURN_NAME];
    mapnames_fold(plain, n.name, sizeof plain);   /* "" for a name we cannot write */
    set_text(c->name, !c->tall && plain[0] ? plain : title);
    if (c->street) set_text(c->street, plain);
    char num[12];
    snprintf(num, sizeof num, "%d", ((int)units_conv("m", n.dist_m) + 5) / 10 * 10);
    set_text(c->dist, num);
    set_text(c->unit, units_label("m"));
    lv_obj_set_x(c->unit, lv_obj_get_style_x(c->dist, 0) + text_w(num, lv_obj_get_style_text_font(c->dist, 0)) + GAP_XS);
    int angle = 45 * (int)roundf(n.angle / 45);
    if (angle == c->angle) return;
    if (!c->pix) c->pix = malloc(sizeof(uint32_t) * c->side * c->side);   /* over 64 B: PSRAM */
    if (!c->pix) return;
    ov_nav_arrow(c->icon, c->pix, c->side, angle);
    c->angle = angle;
}
