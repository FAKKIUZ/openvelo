/* The colours of the training zones: shared with the gradients, different from each other, visible on both themes.
 * Needs LVGL (colour functions only). SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "ov_theme.h"
#include "theme.h"

/* wanted by theme.c, not used here */
void lv_style_init(lv_style_t *s) { (void)s; }
void lv_style_set_prop(lv_style_t *s, lv_style_prop_t p, lv_style_value_t v) { (void)s; (void)p; (void)v; }
void lv_obj_report_style_change(lv_style_t *s) { (void)s; }

static int s_bad;
#define CHECK(c) do { if (!(c)) { s_bad++; printf("line %d: %s (theme %d, zone %d)\n", __LINE__, #c, t, z); } } while (0)

static uint32_t rgb(lv_color_t c) { return (uint32_t)c.red << 16 | (uint32_t)c.green << 8 | c.blue; }

static double lum(uint32_t c)
{
    double v[3] = { (c >> 16 & 255) / 255.0, (c >> 8 & 255) / 255.0, (c & 255) / 255.0 };
    for (int i = 0; i < 3; i++) v[i] = v[i] <= 0.03928 ? v[i] / 12.92 : pow((v[i] + 0.055) / 1.055, 2.4);
    return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2];
}

static double contrast(uint32_t a, uint32_t b)
{
    double x = lum(a), y = lum(b);
    return x > y ? (x + 0.05) / (y + 0.05) : (y + 0.05) / (x + 0.05);
}

static int apart(uint32_t a, uint32_t b)
{
    return abs((int)(a >> 16 & 255) - (int)(b >> 16 & 255)) + abs((int)(a >> 8 & 255) - (int)(b >> 8 & 255)) + abs((int)(a & 255) - (int)(b & 255));
}

int main(void)
{
    static const int k_grade[THEME_ZONES + 1] = { -1, -1, -1, 0, 1, 3, 4, -1 };   /* the gradient band with the same colour */
    theme_init(THEME_LIGHT);
    for (int t = 0; t < 2; t++) {
        const ov_palette_t *p = t ? &ov_palette_night : &ov_palette_day;
        theme_set(t ? THEME_DARK : THEME_LIGHT);
        for (int z = 1; z <= THEME_ZONES; z++) {
            uint32_t c = rgb(theme_zone(z));
            if (k_grade[z] >= 0) CHECK(c == p->grade[k_grade[z]]);
            double least = z == 4 && !t ? 2.0 : 3.0;   /* yellow by day is weak: the zone always has its number or name beside it */
            CHECK(contrast(c, p->surface) >= least);
            CHECK(contrast(c, p->bg) >= least);
            for (int o = 1; o < z; o++) CHECK(apart(c, rgb(theme_zone(o))) >= 90);
        }
    }
    if (!s_bad) puts("theme_zone: ok");
    return s_bad != 0;
}
