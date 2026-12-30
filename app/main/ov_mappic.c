/* openvelo: the drawing of the map, see ov_mappic.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include "ov_mappic.h"
#include "ov_icons.h"
#include "theme.h"

typedef struct { int8_t x, y; } at_t;   /* percent of the cell; past the edges a line leaves it */

static const at_t k_all[] = { { 0, 0 }, { 100, 100 } };
static const at_t k_wood[] = { { 0, 0 }, { 30, 26 } }, k_park[] = { { 66, 62 }, { 88, 84 } };
static const at_t k_river[] = { { 96, -5 }, { 88, 18 }, { 92, 40 }, { 80, 58 }, { 86, 80 }, { 78, 105 } };
static const at_t k_minor[][2] = { { { -5, 40 }, { 50, 32 } }, { { 22, 36 }, { 30, 105 } }, { { 50, 88 }, { 105, 92 } }, { { 62, 72 }, { 60, 105 } }, { { 34, -5 }, { 38, 34 } } };
static const at_t k_main[] = { { -5, 74 }, { 26, 70 }, { 50, 72 }, { 74, 50 }, { 105, 44 } };
static const at_t k_done[] = { { 44, 105 }, { 50, 88 }, { 50, 72 }, { 50, 58 } };
static const at_t k_ahead[] = { { 50, 58 }, { 50, 32 }, { 64, 20 }, { 70, -5 } };

static void line(lv_layer_t *layer, const lv_area_t *a, const at_t *p, int n, uint32_t color, int width)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(color);
    d.width = width;
    d.round_start = d.round_end = 1;
    int w = lv_area_get_width(a), h = lv_area_get_height(a);
    for (int i = 0; i + 1 < n; i++) {
        d.p1.x = a->x1 + p[i].x * w / 100;
        d.p1.y = a->y1 + p[i].y * h / 100;
        d.p2.x = a->x1 + p[i + 1].x * w / 100;
        d.p2.y = a->y1 + p[i + 1].y * h / 100;
        lv_draw_line(layer, &d);
    }
}

static void area(lv_layer_t *layer, const lv_area_t *a, const at_t p[2], uint32_t color)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(color);
    int w = lv_area_get_width(a), h = lv_area_get_height(a);
    lv_area_t r = { a->x1 + p[0].x * w / 100, a->y1 + p[0].y * h / 100, a->x1 + p[1].x * w / 100, a->y1 + p[1].y * h / 100 };
    lv_draw_rect(layer, &d, &r);
}

#define N(p) ((int)(sizeof(p) / sizeof((p)[0])))
static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target(e), &a);
    bool dark = theme_current() == THEME_DARK;
    area(layer, &a, k_all, dark ? 0x16181b : 0xefeee7);
    area(layer, &a, k_wood, dark ? 0x1a3620 : 0xb2dba0);
    area(layer, &a, k_park, dark ? 0x1e3022 : 0xcbe7b6);
    line(layer, &a, k_river, N(k_river), dark ? 0x1f4468 : 0xb4d7ec, 9);
    for (int edge = 1; edge >= 0; edge--)   /* all the edges first: the roads join */
        for (int i = 0; i < N(k_minor); i++)
            line(layer, &a, k_minor[i], 2, edge ? (dark ? 0x30343a : 0xb9b6ad) : (dark ? 0x747a84 : 0xffffff), edge ? 6 : 4);
    line(layer, &a, k_main, N(k_main), dark ? 0x5c4808 : 0xc8961e, 9);
    line(layer, &a, k_main, N(k_main), dark ? 0xe3b22a : 0xf7c948, 7);
    line(layer, &a, k_done, N(k_done), 0xffffff, 8);
    line(layer, &a, k_ahead, N(k_ahead), 0xffffff, 8);
    line(layer, &a, k_done, N(k_done), dark ? 0x9aa0aa : 0x6c7480, 6);
    line(layer, &a, k_ahead, N(k_ahead), dark ? 0x3d8bff : 0x1769ff, 6);
}

void ov_mappic_fill(lv_obj_t *box, int w, int h)
{
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(box, draw_cb, LV_EVENT_DRAW_MAIN_BEGIN, NULL);
    static const struct { const lv_image_dsc_t *mask; uint32_t color; } k_rider[] = {
        { &ov_icon_arrow_halo_30, 0xffffff }, { &ov_icon_arrow_fill_30, 0xbfd8ff }, { &ov_icon_arrow_stroke_30, 0x0b5ce8 },
    };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *m = lv_image_create(box);
        lv_image_set_src(m, k_rider[i].mask);
        lv_obj_set_style_image_recolor(m, lv_color_hex(k_rider[i].color), 0);
        lv_obj_set_style_image_recolor_opa(m, LV_OPA_COVER, 0);
        lv_obj_set_pos(m, w / 2 - (int)k_rider[i].mask->header.w / 2, h * 58 / 100 - (int)k_rider[i].mask->header.h / 2);
    }
}
