/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/datapage.c
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (LVGL 9.2 include; flat grid and bold digits of the design canvas; widgets on the 2 x 5 grid; layout of a cell in ov_cell.c); see UPSTREAM.md. */
#include <string.h>
#include "ov_ride.h"
#include "lvgl_compat.h"
#include "datapage.h"
#include "fields.h"
#include "theme.h"
#include "ui_fonts.h"
#include "l10n.h"
#include "ov_cell.h"
#include "ov_graph.h"
#include "ov_grid.h"
#include "ov_mappic.h"
#include "ov_turncell.h"
#include "ov_zonebar.h"

#define C_HL (theme_colors()->sel)

static void cell_click_cb(lv_event_t *e)
{
    datapage_t *dp = lv_event_get_user_data(e);
    lv_obj_t *box = lv_event_get_target(e);
    for (int i = 0; i < dp->ncells; i++) {
        if (dp->cell[i].box == box && dp->click_cb) {
            /* a widget: its index; a free cell of the grid: -(1 + row * GRID_COLS + col) */
            dp->click_cb(dp, i < dp->nwidgets ? i : -1 - (dp->cell[i].row * GRID_COLS + dp->cell[i].col), dp->click_ctx);
            return;
        }
    }
}

/* Flat grid as on the design canvas: a line to the right and below each cell, none on the page edges. */
static lv_border_side_t cell_sides(const datapage_t *dp, int i)
{
    lv_border_side_t s = LV_BORDER_SIDE_NONE;
    if (dp->cell[i].x + dp->cell[i].w < dp->w) s |= LV_BORDER_SIDE_RIGHT;
    if (dp->cell[i].y + dp->cell[i].h < dp->h) s |= LV_BORDER_SIDE_BOTTOM;
    return s;
}

/* openvelo: the caption of a cell; for the next point, the name of the point */
static const char *field_caption(field_id_t f)
{
    const char *name;
    float m;
    if (f == FIELD_NEXT_POINT && ov_ride_next_point(&name, &m) && name[0]) return name;
    return field_name(f);
}

static uint16_t text_hash(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) h = (h ^ (uint8_t)*s++) * 16777619u;
    return (uint16_t)(h ^ h >> 16);
}

/* openvelo: puts the name, the value and the unit of a cell where ov_cell.c says */
static void cell_apply(datapage_t *dp, int i, const char *text)
{
    lv_obj_t *name = dp->cell[i].name, *val = dp->cell[i].val, *unit = dp->cell[i].unit;
    ov_cell_t c;
    field_id_t f = dp->cfg->w[i].field;
    const char *cap = field_caption(f);
    ov_cell_layout(&c, l10n_current(), dp->cell[i].w, dp->cell[i].h, cap, cap == field_name(f), field_unit(f), text, dp->cell[i].font);
    if (strcmp(lv_label_get_text(name), c.name)) lv_label_set_text(name, c.name);
    lv_obj_set_width(name, c.name_w);
    lv_obj_align(name, LV_ALIGN_TOP_MID, c.name_x, CELL_PAD_V);
    if (c.font != dp->cell[i].font) {
        dp->cell[i].font = c.font;
        lv_obj_set_style_text_font(val, c.font, 0);
    }
    lv_obj_set_state(val, LV_STATE_USER_1, ov_cell_no_data(text));   /* muted */
    lv_obj_align(val, LV_ALIGN_TOP_MID, c.val_x, c.val_y);
    lv_obj_set_hidden(unit, !c.unit_on);
    lv_obj_align(unit, LV_ALIGN_TOP_MID, c.unit_x, c.unit_y);
    lv_label_set_text(val, text);
}

void datapage_delete(datapage_t *dp)
{
    if (dp->cont) lv_obj_delete(dp->cont);
    memset(dp, 0, sizeof *dp);
    dp->hl = -1;
    dp->map_cell = -1;
}

void datapage_build(datapage_t *dp, lv_obj_t *parent, const page_cfg_t *cfg, int x, int y, int w, int h)
{
    datapage_click_cb_t cb = dp->click_cb;
    void *ctx = dp->click_ctx;
    bool edit = dp->edit;
    datapage_delete(dp);
    dp->click_cb = cb;
    dp->click_ctx = ctx;
    dp->edit = edit;
    dp->cfg = cfg;
    dp->w = w;
    dp->h = h;
    dp->x = x;
    dp->y = y;

    dp->nwidgets = cfg->n;
    dp->ncells = cfg->n;

    dp->cont = lv_obj_create(parent);
    lv_obj_remove_style_all(dp->cont);
    lv_obj_set_pos(dp->cont, x, y);
    lv_obj_set_size(dp->cont, w, h);

    /* the boxes: the widgets first, then (only to edit) one per free cell of the grid */
    for (int i = 0; i < cfg->n; i++) {
        grid_rect(&cfg->w[i], w, h, &dp->cell[i].x, &dp->cell[i].y, &dp->cell[i].w, &dp->cell[i].h);
    }
    if (dp->edit) {
        for (int r = 0; r < GRID_ROWS; r++) {
            for (int c = 0; c < GRID_COLS && dp->ncells < DATAPAGE_MAX_CELLS; c++) {
                if (grid_widget_at(cfg, c, r) >= 0) continue;
                grid_widget_t g = { FIELD_NONE, (uint8_t)c, (uint8_t)r, GRID_1x1 };
                int i = dp->ncells++;
                grid_rect(&g, w, h, &dp->cell[i].x, &dp->cell[i].y, &dp->cell[i].w, &dp->cell[i].h);
                dp->cell[i].col = (uint8_t)c;
                dp->cell[i].row = (uint8_t)r;
            }
        }
    }

    for (int i = 0; i < dp->ncells; i++) {
        int cx = dp->cell[i].x, cy = dp->cell[i].y, cw = dp->cell[i].w, ch = dp->cell[i].h;

        lv_obj_t *box = lv_obj_create(dp->cont);
        lv_obj_remove_style_all(box);
        lv_obj_set_pos(box, cx, cy);
        lv_obj_set_size(box, cw, ch);
        lv_obj_set_style_border_width(box, 1, 0);
        lv_obj_set_style_border_side(box, cell_sides(dp, i), 0);
        lv_obj_add_style(box, &theme_st_line, 0);
        lv_obj_add_style(box, &theme_st_bg, 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_add_event_cb(box, cell_click_cb, LV_EVENT_CLICKED, dp);
        dp->cell[i].box = box;

        field_id_t f = i < dp->nwidgets ? cfg->w[i].field : FIELD_NONE;
        if (f == FIELD_NONE) {   /* openvelo: a free cell or a placeholder: a "+" to edit, nothing in a ride */
            if (dp->edit) {
                lv_obj_t *ring = lv_obj_create(box);
                lv_obj_remove_style_all(ring);
                lv_obj_set_size(ring, 34, 34);
                lv_obj_center(ring);
                lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
                lv_obj_set_style_border_width(ring, 2, 0);
                lv_obj_set_style_border_color(ring, theme_colors()->muted, 0);
                lv_obj_set_style_border_opa(ring, LV_OPA_COVER, 0);
                lv_obj_remove_flag(ring, LV_OBJ_FLAG_CLICKABLE);   /* the click goes to the box */
                lv_obj_t *t = lv_label_create(ring);
                lv_obj_set_style_text_font(t, ui_font(&lv_font_montserrat_20), 0);
                lv_obj_add_style(t, &theme_st_muted, 0);
                lv_label_set_text(t, "+");
                lv_obj_center(t);
            }
            continue;
        }
        if (f == FIELD_MAP && dp->map_cell < 0) {   /* the map (mapview.c) is laid over this cell; in the editor a drawing of it */
            dp->map_cell = i;
            if (dp->edit) {
                ov_mappic_fill(box, cw, ch);
                continue;
            }
            lv_obj_add_style(box, &theme_st_panel, 0);
            lv_obj_t *t = lv_label_create(box);
            lv_obj_set_style_text_font(t, ui_font(&lv_font_montserrat_20), 0);
            lv_obj_add_style(t, &theme_st_muted, 0);
            lv_label_set_text(t, field_name(f));
            lv_obj_center(t);
            continue;
        }
        if (f == FIELD_CLIMB_PROFILE) {   /* openvelo: the climb drawn in the cell */
            dp->cell[i].prof = ov_ride_climbprof_create(box, 0, 0, cw, ch);
            continue;
        }
        if (f == FIELD_ROUTE_PROFILE) {   /* openvelo: the whole route */
            dp->cell[i].route = ov_ride_routeprof_create(box, 0, 0, cw, ch);
            continue;
        }
        if (f == FIELD_HR_ZONE_BAR || f == FIELD_PWR_ZONE_BAR) {   /* openvelo: the training zones */
            dp->cell[i].zones = ov_zonebar_create(box, f, cw, ch, dp->edit);
            continue;
        }
        if (f == FIELD_NEXT_TURN) {   /* openvelo: arrow, distance, street */
            dp->cell[i].turn = ov_turncell_create(box, cw, ch, dp->edit);
            continue;
        }
        if (f == FIELD_HR_GRAPH || f == FIELD_PWR_GRAPH || f == FIELD_SPEED_GRAPH) {   /* openvelo: the last 18 minutes */
            dp->cell[i].graph = ov_graph_create(box, f, cw, ch, dp->edit);
            continue;
        }
        lv_obj_t *n = lv_label_create(box);
        lv_obj_set_style_text_font(n, ui_font(&lv_font_montserrat_12), 0);
        lv_obj_add_style(n, &theme_st_muted, 0);
        lv_label_set_text(n, "");
        lv_label_set_long_mode(n, LV_LABEL_LONG_DOT);
        lv_obj_set_height(n, lv_font_get_line_height(ui_font(&lv_font_montserrat_12)));   /* openvelo: one line, then dots */
        lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
        dp->cell[i].name = n;

        lv_obj_t *v = lv_label_create(box);
        lv_obj_add_style(v, &theme_st_text, 0);
        lv_obj_add_style(v, &theme_st_muted, LV_STATE_USER_1);   /* openvelo: no data */
        lv_label_set_text(v, "");
        dp->cell[i].val = v;

        lv_obj_t *u = lv_label_create(box);
        lv_obj_set_style_text_font(u, ui_font(&lv_font_montserrat_12), 0);
        lv_obj_add_style(u, &theme_st_muted, 0);
        lv_label_set_text(u, field_unit(f));
        dp->cell[i].unit = u;

        dp->cell[i].last[0] = 1;
        dp->cell[i].font = NULL;
    }
    datapage_refresh(dp);
}

void datapage_refresh(datapage_t *dp)
{
    char buf[24];
    for (int i = 0; i < dp->nwidgets; i++) {
        if (dp->cell[i].prof) ov_ride_climbprof_update(dp->cell[i].prof, dp->edit);
        if (dp->cell[i].route) ov_ride_routeprof_update(dp->cell[i].route, dp->edit);
        if (dp->cell[i].zones) ov_zonebar_update(dp->cell[i].zones);
        if (dp->cell[i].turn) ov_turncell_update(dp->cell[i].turn);
        if (dp->cell[i].graph) ov_graph_update(dp->cell[i].graph);
        if (!dp->cell[i].val) continue;
        field_id_t f = dp->cfg->w[i].field;
        field_value(f, buf, sizeof buf);
        if (dp->edit && ov_cell_no_data(buf)) field_example(f, buf, sizeof buf);
        if (f == FIELD_TIME_OF_DAY && grid_fmt_cols(dp->cfg->w[i].fmt) == 1) {   /* openvelo: no seconds in a narrow cell */
            char *sec = strrchr(buf, ':');
            if (sec) *sec = 0;
        }
        if (f == FIELD_NEXT_POINT) {   /* the label may hold the name cut with dots: compare with what was asked */
            uint16_t cap = text_hash(field_caption(f));
            if (cap != dp->cell[i].cap) dp->cell[i].last[0] = 1;
            dp->cell[i].cap = cap;
        }
        if (strcmp(lv_label_get_text(dp->cell[i].unit), field_unit(f))) {   /* openvelo: the units were changed in the settings */
            lv_label_set_text(dp->cell[i].unit, field_unit(f));
            dp->cell[i].last[0] = 1;
        }
        if (strcmp(buf, dp->cell[i].last) == 0) continue;
        strcpy(dp->cell[i].last, buf);
        cell_apply(dp, i, buf);
    }
}

bool datapage_has_turn(const datapage_t *dp)
{
    for (int i = 0; dp->cont && i < dp->nwidgets; i++) if (dp->cell[i].turn) return true;
    return false;
}

bool datapage_map_rect(const datapage_t *dp, int *x, int *y, int *w, int *h)
{
    if (!dp->cont || dp->map_cell < 0) return false;
    *x = dp->x + dp->cell[dp->map_cell].x;
    *y = dp->y + dp->cell[dp->map_cell].y;
    *w = dp->cell[dp->map_cell].w;
    *h = dp->cell[dp->map_cell].h;
    return true;
}

void datapage_highlight(datapage_t *dp, int cell)
{
    for (int i = 0; i < dp->ncells; i++) {
        bool on = i == cell;
        lv_obj_set_style_outline_width(dp->cell[i].box, on ? 3 : 0, 0);   /* openvelo: an outline takes no room: the number does not move */
        lv_obj_set_style_outline_pad(dp->cell[i].box, -3, 0);
        lv_obj_set_style_outline_color(dp->cell[i].box, C_HL, 0);
    }
    dp->hl = cell;
}

void datapage_set_click_cb(datapage_t *dp, datapage_click_cb_t cb, void *ctx)
{
    dp->click_cb = cb;
    dp->click_ctx = ctx;
}

void datapage_set_edit(datapage_t *dp, bool on)
{
    dp->edit = on;
}
