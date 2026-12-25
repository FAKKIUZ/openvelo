/* The few LVGL names mapnames.c uses, with a made-up font: every glyph is a solid 5x8 block, 6 px wide.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef struct { int line_height, base_line; } lv_font_t;
typedef struct { int adv_w, box_w, box_h, ofs_x, ofs_y; } lv_font_glyph_dsc_t;
typedef struct { uint8_t *data; uint32_t size; } lv_draw_buf_t;
typedef struct lv_obj_t lv_obj_t;   /* these two only for the prototypes of ov_ride.h */
typedef void (*lv_event_cb_t)(void *e);
#define LV_COLOR_FORMAT_A8 0
#define LV_RESULT_OK 1

static const lv_font_t lv_font_montserrat_12 = { 16, 3 };

static inline bool lv_font_get_glyph_dsc(const lv_font_t *f, lv_font_glyph_dsc_t *g, uint32_t c, uint32_t next)
{
    (void)f; (void)c; (void)next;
    *g = (lv_font_glyph_dsc_t){ 6, 5, 8, 0, 0 };
    return true;
}
static inline uint32_t lv_draw_buf_width_to_stride(int w, int cf) { (void)cf; return (uint32_t)w; }
static inline int lv_draw_buf_init(lv_draw_buf_t *b, int w, int h, int cf, uint32_t stride, void *data, uint32_t size)
{
    (void)w; (void)h; (void)cf; (void)stride;
    b->data = data;
    b->size = size;
    return LV_RESULT_OK;
}
static inline bool lv_font_get_glyph_bitmap(lv_font_glyph_dsc_t *g, lv_draw_buf_t *b)
{
    memset(b->data, 255, (size_t)(g->box_w * g->box_h));
    return true;
}
