/* openvelo: the zone bar, see ov_zonebar.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ov_zonebar.h"
#include "health.h"
#include "l10n.h"
#include "ov_cell.h"
#include "ov_fonts.h"
#include "ov_style.h"
#include "theme.h"
#include "ui_fonts.h"

#define BAR_H 14
#define PART_GAP 2   /* between two zones */
#define MARK_W 3     /* with an edge of 1 px in the colour of the page */
#define MARK_OUT 4   /* above and below the bar */

typedef struct {
    lv_obj_t *name, *unit, *zone, *val, *bar;
    field_id_t field;
    int w, h;
    int now, x;          /* zone (-1: no data), left edge of the mark */
    theme_id_t theme;    /* the colours on screen */
    bool edit;           /* an example without data */
} zbar_t;

int ov_zonebar_at(int zones, int (*low)(int z), int v)
{
    int z = 0;
    for (int i = 1; i <= zones; i++) if (v >= low(i)) z = i;
    if (!z) return 0;
    int from = low(z), wide = z < zones ? low(z + 1) - from : from - low(z - 1);
    int in = wide > 0 ? (v - from) * 1000 / wide : 0;
    return ((z - 1) * 1000 + LV_MIN(in, 1000)) / zones;
}

static bool is_hr(const zbar_t *b) { return b->field == FIELD_HR_ZONE_BAR; }
static int zones(const zbar_t *b) { return is_hr(b) ? HR_ZONES : PWR_ZONES; }

static void bar_draw_cb(lv_event_t *e)
{
    const zbar_t *b = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    const theme_colors_t *t = theme_colors();
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target(e), &a);
    int w = lv_area_get_width(&a), n = zones(b), top = a.y1 + MARK_OUT;
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    for (int z = 1; z <= n; z++) {
        dsc.bg_color = b->now < 0 ? t->line : theme_zone(z);
        dsc.bg_opa = b->now < 0 || b->now == z ? LV_OPA_COVER : LV_OPA_30;
        lv_area_t part = { a.x1 + (w + PART_GAP) * (z - 1) / n, top, a.x1 + (w + PART_GAP) * z / n - PART_GAP - 1, top + BAR_H - 1 };
        lv_draw_rect(layer, &dsc, &part);
    }
    if (b->now < 0) return;
    dsc.bg_opa = LV_OPA_COVER;
    lv_area_t mark = { a.x1 + b->x, a.y1, a.x1 + b->x + MARK_W + 1, a.y2 };
    dsc.bg_color = t->bg;
    lv_draw_rect(layer, &dsc, &mark);
    mark.x1++;
    mark.x2--;
    dsc.bg_color = t->fg;
    lv_draw_rect(layer, &dsc, &mark);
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

lv_obj_t *ov_zonebar_create(lv_obj_t *parent, field_id_t field, int w, int h, bool edit)
{
    lv_obj_t *o = box(parent, w, h);
    zbar_t *b = calloc(1, sizeof *b);
    if (!b) return o;
    lv_obj_set_user_data(o, b);
    lv_obj_add_event_cb(o, free_cb, LV_EVENT_DELETE, b);
    b->field = field;
    b->edit = edit;
    b->w = w;
    b->h = h;
    b->now = -2;   /* nothing drawn yet */
    const lv_font_t *small = ui_font(&lv_font_montserrat_12), *big = ui_font(&lv_font_montserrat_28), *num = &ov_font_num_28;
    int area = h - CELL_NAME_H - CELL_PAD_V;
    if (lv_font_get_line_height(big) > area) { big = ui_font(&lv_font_montserrat_20); num = &ov_font_num_22; }   /* the editor */
    b->name = label(o, small, &theme_st_muted);
    b->unit = label(o, small, &theme_st_muted);
    b->zone = label(o, big, &theme_st_text);
    b->val = label(o, num, &theme_st_text);
    lv_obj_add_style(b->zone, &theme_st_muted, LV_STATE_USER_1);   /* no data */
    lv_obj_add_style(b->val, &theme_st_muted, LV_STATE_USER_1);
    lv_obj_align(b->zone, LV_ALIGN_TOP_LEFT, CELL_PAD_H, CELL_NAME_H + (area - lv_font_get_line_height(big)) / 2);
    lv_obj_align(b->val, LV_ALIGN_TOP_RIGHT, -CELL_PAD_H, CELL_NAME_H + (area - lv_font_get_line_height(num)) / 2);
    /* the bar takes what the widest texts leave: it does not change length with the values */
    int left = CELL_PAD_H + text_w("Z8", big) + GAP, right = CELL_PAD_H + text_w(is_hr(b) ? "888" : "8888", num) + GAP;
    b->bar = box(o, w - left - right, BAR_H + 2 * MARK_OUT);
    lv_obj_set_pos(b->bar, left, CELL_NAME_H + (area - BAR_H) / 2 - MARK_OUT);
    lv_obj_add_event_cb(b->bar, bar_draw_cb, LV_EVENT_DRAW_MAIN, b);
    ov_zonebar_update(o);
    return o;
}

static bool set_text(lv_obj_t *l, const char *text)
{
    if (!strcmp(lv_label_get_text(l), text)) return false;
    lv_label_set_text(l, text);
    lv_obj_set_state(l, LV_STATE_USER_1, ov_cell_no_data(text));
    return true;
}

void ov_zonebar_update(lv_obj_t *obj)
{
    zbar_t *b = lv_obj_get_user_data(obj);
    if (!b) return;
    char zone[24], val[24];
    field_id_t live = FIELD_STAT(is_hr(b) ? STAT_HR : STAT_POWER, AGG_CUR);
    field_value(b->field, zone, sizeof zone);
    field_value(live, val, sizeof val);
    bool example = b->edit && ov_cell_no_data(val);   /* a live value without zones (no FTP) stays, as in a ride */
    if (example) {
        field_example(b->field, zone, sizeof zone);
        field_example(live, val, sizeof val);
    }
    set_text(b->zone, zone);
    if (set_text(b->val, val)) {   /* the name and the unit, where every cell has them */
        ov_cell_t c;
        ov_cell_layout(&c, l10n_current(), b->w, b->h, field_name(b->field), true, field_unit(b->field), val, NULL);
        lv_label_set_text(b->name, c.name);
        lv_obj_align(b->name, LV_ALIGN_TOP_MID, c.name_x, CELL_PAD_V);
        lv_label_set_text(b->unit, c.unit_on ? field_unit(b->field) : "");
        lv_obj_align(b->unit, LV_ALIGN_TOP_MID, c.unit_x, c.unit_y);
    }
    stat_values_t v;
    stats_get(is_hr(b) ? STAT_HR : STAT_POWER, &v);
    int now = is_hr(b) ? health_hr_zone_current() : health_pwr_zone_current();
    int at = now < 0 ? 0 : ov_zonebar_at(zones(b), is_hr(b) ? health_hr_zone_low : health_pwr_zone_low, (int)v.cur);
    if (example) {   /* the middle of its zone */
        now = FIELD_EXAMPLE_ZONE;
        at = (2 * now - 1) * 500 / zones(b);
    }
    int x = at * (lv_obj_get_style_width(b->bar, 0) - MARK_W - 2) / 1000;
    if (now == b->now && x == b->x && theme_current() == b->theme) return;
    b->now = now;
    b->x = x;
    b->theme = theme_current();
    lv_obj_invalidate(b->bar);
}
