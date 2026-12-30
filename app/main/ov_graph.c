/* openvelo: the graph of a data page, see ov_graph.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "ov_graph.h"
#include "health.h"
#include "ov_cell.h"
#include "ov_fonts.h"
#include "ov_hist.h"
#include "ov_style.h"
#include "theme.h"
#include "ui_fonts.h"

#define COL_W 2
#define LEAST_H 2    /* of the lowest value: a column without a value draws nothing */
#define HEAD_H 30    /* name and live value */

static const struct { stat_id_t stat; int least; const char *widest; int ex_low, ex_span; } k_kind[OV_GRAPH_COUNT] = {   /* ex_: of the example, it ends at field_example() */
    [OV_GRAPH_HR]    = { STAT_HR,    40,  "888",   112, 47 },
    [OV_GRAPH_POWER] = { STAT_POWER, 100, "8888",  80,  184 },
    [OV_GRAPH_SPEED] = { STAT_SPEED, 100, "888.8", 110, 192 },   /* 10 km/h */
};

typedef struct {
    lv_obj_t *name, *unit, *val, *plot;
    ov_graph_t kind;
    field_id_t field;
    int w, plot_h;
    uint32_t version;    /* of the columns on screen */
    theme_id_t theme;
    uint32_t limits;     /* of the zones the colours come from */
    bool edit;           /* an example without data */
    bool example;        /* the columns are one: a missing live value is too */
    uint8_t col_h[OV_GRAPH_COLS];   /* 0: no value */
    uint8_t zone[OV_GRAPH_COLS];    /* 0: below the first zone, or no zones */
} graph_t;

bool ov_graph_range(const uint16_t *cols, int n, int least, int *low, int *high)
{
    int lo = OV_GRAPH_NONE, hi = -1;
    for (int i = 0; i < n; i++) {
        if (cols[i] == OV_GRAPH_NONE) continue;
        lo = LV_MIN(lo, cols[i]);
        hi = LV_MAX(hi, cols[i]);
    }
    if (hi < 0) return false;
    if (hi - lo < least) {
        lo = LV_MAX(0, (lo + hi - least) / 2);
        hi = lo + least;
    }
    *low = lo;
    *high = hi;
    return true;
}

static void columns(graph_t *g, uint16_t *cols)
{
    int lo = 0, hi = 1, room = g->plot_h - 1 - LEAST_H;   /* 1: the line at the foot */
    g->example = !ov_graph_range(cols, OV_GRAPH_COLS, k_kind[g->kind].least, &lo, &hi) && g->edit;
    if (g->example) {
        for (int i = 0; i < OV_GRAPH_COLS; i++)
            cols[i] = (uint16_t)(k_kind[g->kind].ex_low + k_kind[g->kind].ex_span * (0.5f + 0.35f * sinf(i / 14.0f) + 0.15f * sinf(i / 3.0f)));
        ov_graph_range(cols, OV_GRAPH_COLS, k_kind[g->kind].least, &lo, &hi);
    }
    for (int i = 0; i < OV_GRAPH_COLS; i++) {
        bool none = cols[i] == OV_GRAPH_NONE;
        g->col_h[i] = none ? 0 : (uint8_t)(LEAST_H + (cols[i] - lo) * room / (hi - lo));
        g->zone[i] = (uint8_t)(none ? 0 : g->kind == OV_GRAPH_HR ? health_hr_zone(cols[i]) : g->kind == OV_GRAPH_POWER ? health_pwr_zone(cols[i]) : 0);
    }
}

/* A number that changes with the limits of the zones (settings: maximum heart rate, threshold, FTP). */
static uint32_t zone_limits(ov_graph_t kind)
{
    uint32_t h = 0;
    if (kind == OV_GRAPH_HR) for (int z = 1; z <= HR_ZONES; z++) h = h * 1009 + (uint32_t)health_hr_zone_low(z);
    if (kind == OV_GRAPH_POWER) for (int z = 1; z <= PWR_ZONES; z++) h = h * 1009 + (uint32_t)health_pwr_zone_low(z);
    return h;
}

static void plot_draw_cb(lv_event_t *e)
{
    const graph_t *g = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    const theme_colors_t *t = theme_colors();
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target(e), &a);
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = t->line;
    lv_area_t foot = { a.x1, a.y2, a.x2, a.y2 };
    lv_draw_rect(layer, &dsc, &foot);
    for (int i = 0, n; i < OV_GRAPH_COLS; i += n) {   /* equal neighbours in one go */
        for (n = 1; i + n < OV_GRAPH_COLS && g->col_h[i + n] == g->col_h[i] && g->zone[i + n] == g->zone[i]; n++) { }
        if (!g->col_h[i]) continue;
        dsc.bg_color = g->kind == OV_GRAPH_SPEED ? t->accent : g->zone[i] ? theme_zone(g->zone[i]) : t->muted;
        lv_area_t col = { a.x1 + i * COL_W, a.y2 - g->col_h[i], a.x1 + (i + n) * COL_W - 1, a.y2 - 1 };
        lv_draw_rect(layer, &dsc, &col);
    }
}

static void free_cb(lv_event_t *e) { free(lv_event_get_user_data(e)); }

static lv_obj_t *box(lv_obj_t *parent, int w, int h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);   /* a tap goes to the cell */
    return o;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_style_t *style, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_add_style(l, style, 0);
    lv_label_set_text(l, text);
    return l;
}

static int text_w(const char *text, const lv_font_t *f)
{
    lv_point_t z;
    lv_text_get_size(&z, text, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return z.x;
}

/* The name and the unit take what the widest value leaves: they do not move with it. */
static void head_place(graph_t *g)
{
    const lv_font_t *small = ui_font(&lv_font_montserrat_12);
    const char *name = field_name(FIELD_STAT(k_kind[g->kind].stat, AGG_CUR));   /* "graph" goes without saying: it has no room in Russian */
    int room = g->w - 2 * CELL_PAD_H - text_w(k_kind[g->kind].widest, &ov_font_num_28) - 2 * GAP - text_w(lv_label_get_text(g->unit), small);
    int name_w = LV_MIN(text_w(name, small), room);
    lv_obj_set_size(g->name, name_w, lv_font_get_line_height(small));
    lv_obj_set_pos(g->unit, CELL_PAD_H + name_w + GAP, CELL_PAD_V);
}

lv_obj_t *ov_graph_create(lv_obj_t *parent, field_id_t field, int w, int h, bool edit)
{
    lv_obj_t *o = box(parent, w, h);
    graph_t *g = calloc(1, sizeof *g);
    if (!g) return o;
    lv_obj_set_user_data(o, g);
    lv_obj_add_event_cb(o, free_cb, LV_EVENT_DELETE, g);
    g->kind = field == FIELD_HR_GRAPH ? OV_GRAPH_HR : field == FIELD_PWR_GRAPH ? OV_GRAPH_POWER : OV_GRAPH_SPEED;
    g->plot_h = h - HEAD_H - CELL_PAD_V;
    const lv_font_t *small = ui_font(&lv_font_montserrat_12), *num = &ov_font_num_28;
    g->field = field;
    g->edit = edit;
    g->w = w;
    g->name = label(o, small, &theme_st_muted, field_name(FIELD_STAT(k_kind[g->kind].stat, AGG_CUR)));
    g->unit = label(o, small, &theme_st_muted, field_unit(field));
    g->val = label(o, num, &theme_st_text, "");
    lv_obj_add_style(g->val, &theme_st_muted, LV_STATE_USER_1);   /* no data */
    lv_label_set_long_mode(g->name, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(g->name, CELL_PAD_H, CELL_PAD_V);
    head_place(g);
    lv_obj_align(g->val, LV_ALIGN_TOP_RIGHT, -CELL_PAD_H, (HEAD_H - lv_font_get_line_height(num)) / 2);
    g->plot = box(o, OV_GRAPH_COLS * COL_W, g->plot_h);
    lv_obj_set_pos(g->plot, (w - OV_GRAPH_COLS * COL_W) / 2, HEAD_H);
    lv_obj_add_event_cb(g->plot, plot_draw_cb, LV_EVENT_DRAW_MAIN, g);
    uint16_t cols[OV_GRAPH_COLS];
    g->version = ov_hist_graph(g->kind, cols);
    g->theme = theme_current();
    g->limits = zone_limits(g->kind);
    columns(g, cols);
    ov_graph_update(o);
    return o;
}

void ov_graph_update(lv_obj_t *obj)
{
    graph_t *g = lv_obj_get_user_data(obj);
    if (!g) return;
    if (strcmp(lv_label_get_text(g->unit), field_unit(g->field))) {   /* the units were changed in the settings */
        lv_label_set_text(g->unit, field_unit(g->field));
        head_place(g);
    }
    uint16_t cols[OV_GRAPH_COLS];
    uint32_t version = ov_hist_graph(g->kind, cols), limits = zone_limits(g->kind);
    if (version != g->version || theme_current() != g->theme || limits != g->limits) {
        g->limits = limits;
        g->version = version;
        g->theme = theme_current();
        columns(g, cols);
        lv_obj_invalidate(g->plot);
    }
    char val[24];
    field_value(FIELD_STAT(k_kind[g->kind].stat, AGG_CUR), val, sizeof val);
    if (g->example && ov_cell_no_data(val)) field_example(g->field, val, sizeof val);
    if (strcmp(lv_label_get_text(g->val), val)) {
        lv_label_set_text(g->val, val);
        lv_obj_set_state(g->val, LV_STATE_USER_1, ov_cell_no_data(val));
    }
}
