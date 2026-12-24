/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/theme.h
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (accent colour); see UPSTREAM.md. */
#pragma once
#include <stdbool.h>
#include "lvgl.h"

/* Light / dark colour theme. Objects that should follow the theme add one
 * of the shared styles below; changing the theme updates them in place
 * (lv_obj_report_style_change), so nothing needs to be rebuilt. Status
 * colours (green / orange / ...) go through theme_palette() so they stay
 * readable on both backgrounds. */

typedef enum { THEME_DARK = 0, THEME_LIGHT = 1 } theme_id_t;

typedef struct {
    lv_color_t bg;        /* page background */
    lv_color_t fg;        /* primary text */
    lv_color_t muted;     /* captions, units, secondary text */
    lv_color_t line;      /* cell borders, list separators */
    lv_color_t panel;     /* menu rows, boxes */
    lv_color_t accent;    /* primary buttons, links (blue) */
    lv_color_t sel;       /* selection / accent (yellow) */
    lv_color_t sel_fg;    /* text on the selection colour */
} theme_colors_t;

extern lv_style_t theme_st_bg;        /* bg_color = bg (needs bg_opa on the object) */
extern lv_style_t theme_st_text;      /* text_color = fg */
extern lv_style_t theme_st_muted;     /* text_color = muted */
extern lv_style_t theme_st_panel;     /* bg_color = panel, border_color = line */
extern lv_style_t theme_st_line;      /* border_color = line */
extern lv_style_t theme_st_accent;    /* bg_color = accent (needs bg_opa on the object) */

void theme_init(theme_id_t id);
void theme_set(theme_id_t id);
theme_id_t theme_current(void);
const theme_colors_t *theme_colors(void);
const char *theme_name(theme_id_t id);
/* A palette colour with enough contrast for the current background. */
lv_color_t theme_palette(lv_palette_t p);

/* State colours (openvelo): one value per role instead of hex literals in the pages.
 * Red / green are darker on the light theme (white text on them stays readable);
 * amber is always a fill with dark text on it (theme_status_fg), never text. */
typedef enum { TS_RED, TS_AMBER, TS_GREEN } theme_status_t;
lv_color_t theme_status(theme_status_t s);       /* fill colour */
lv_color_t theme_status_fg(theme_status_t s);    /* text / icon on that fill */

/* Training zone 1..7 (heart rate uses 1..5). Zones 3-6 are the green, yellow, red and purple of the gradients
 * (grade[] in ov_theme.c). A fill only, always next to the number or name of the zone. */
#define THEME_ZONES 7
lv_color_t theme_zone(int zone);
