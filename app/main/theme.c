/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/theme.c
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (colours of the design canvas 09/12/2026, accent colour, accent style, status colours, zone colours); see UPSTREAM.md. */
#include "theme.h"
#include "ov_theme.h"

lv_style_t theme_st_bg, theme_st_text, theme_st_muted, theme_st_panel, theme_st_line, theme_st_accent;

static const theme_colors_t k_dark = {
    .bg     = LV_COLOR_MAKE(0x10, 0x14, 0x18),
    .fg     = LV_COLOR_MAKE(0xf2, 0xf5, 0xf8),
    .muted  = LV_COLOR_MAKE(0x9a, 0xa5, 0xb1),
    .line   = LV_COLOR_MAKE(0x2d, 0x34, 0x3e),
    .panel  = LV_COLOR_MAKE(0x1a, 0x1e, 0x24),
    .accent = LV_COLOR_MAKE(0x4d, 0x94, 0xff),
    .sel    = LV_COLOR_MAKE(0xff, 0xd4, 0x00),
    .sel_fg = LV_COLOR_MAKE(0x00, 0x00, 0x00),
};
static const theme_colors_t k_light = {
    .bg     = LV_COLOR_MAKE(0xf2, 0xf4, 0xf7),
    .fg     = LV_COLOR_MAKE(0x14, 0x18, 0x1d),
    .muted  = LV_COLOR_MAKE(0x59, 0x64, 0x6f),
    .line   = LV_COLOR_MAKE(0xd3, 0xd9, 0xe1),
    .panel  = LV_COLOR_MAKE(0xff, 0xff, 0xff),
    .accent = LV_COLOR_MAKE(0x12, 0x66, 0xf1),
    .sel    = LV_COLOR_MAKE(0xff, 0xd4, 0x00),
    .sel_fg = LV_COLOR_MAKE(0x00, 0x00, 0x00),
};

static theme_id_t s_id;
static const theme_colors_t *s_c = &k_dark;

static void apply(void)
{
    lv_style_set_bg_color(&theme_st_bg, s_c->bg);
    lv_style_set_text_color(&theme_st_text, s_c->fg);
    lv_style_set_text_color(&theme_st_muted, s_c->muted);
    lv_style_set_bg_color(&theme_st_panel, s_c->panel);
    lv_style_set_border_color(&theme_st_panel, s_c->line);
    lv_style_set_border_color(&theme_st_line, s_c->line);
    lv_style_set_bg_color(&theme_st_accent, s_c->accent);
}

void theme_init(theme_id_t id)
{
    lv_style_init(&theme_st_bg);
    lv_style_init(&theme_st_text);
    lv_style_init(&theme_st_muted);
    lv_style_init(&theme_st_panel);
    lv_style_init(&theme_st_line);
    lv_style_init(&theme_st_accent);
    s_id = id;
    s_c = id == THEME_LIGHT ? &k_light : &k_dark;
    apply();
}

void theme_set(theme_id_t id)
{
    s_id = id;
    s_c = id == THEME_LIGHT ? &k_light : &k_dark;
    apply();
    lv_obj_report_style_change(&theme_st_bg);
    lv_obj_report_style_change(&theme_st_text);
    lv_obj_report_style_change(&theme_st_muted);
    lv_obj_report_style_change(&theme_st_panel);
    lv_obj_report_style_change(&theme_st_line);
    lv_obj_report_style_change(&theme_st_accent);
}

theme_id_t theme_current(void) { return s_id; }
const theme_colors_t *theme_colors(void) { return s_c; }
const char *theme_name(theme_id_t id) { return id == THEME_LIGHT ? "Light" : "Dark"; }

lv_color_t theme_palette(lv_palette_t p)
{
    return s_id == THEME_LIGHT ? lv_palette_darken(p, 2) : lv_palette_main(p);
}

/* dark: 0xE5484D / 0xE0A30F / 0x2E9E57; light: 0xC9353C / 0xE0A30F / 0x1F7F43 */
lv_color_t theme_status(theme_status_t s)
{
    bool light = s_id == THEME_LIGHT;
    switch (s) {
    case TS_RED:   return lv_color_hex(light ? 0xC9353C : 0xE5484D);
    case TS_AMBER: return lv_color_hex(0xE0A30F);
    default:       return lv_color_hex(light ? 0x1F7F43 : 0x2E9E57);
    }
}

lv_color_t theme_status_fg(theme_status_t s)
{
    return s == TS_AMBER ? lv_color_hex(0x14181D) : lv_color_white();
}

lv_color_t theme_zone(int zone)
{
    bool light = s_id == THEME_LIGHT;
    const uint32_t *grade = (light ? &ov_palette_day : &ov_palette_night)->grade;
    switch (zone) {
    case 2:  return s_c->accent;
    case 3:  return lv_color_hex(grade[0]);
    case 4:  return lv_color_hex(grade[1]);
    case 5:  return lv_color_hex(grade[3]);   /* grade[2], orange, is too close to red for a zone */
    case 6:  return lv_color_hex(grade[4]);
    case 7:  return lv_color_hex(light ? 0xD6409F : 0xFF7AC2);
    default: return lv_color_hex(light ? 0x6B7580 : 0x8A94A0);
    }
}
