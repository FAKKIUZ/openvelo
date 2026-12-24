/* The names of the page models stay whole in their cell, in every language: a word wider than the cell is broken in two.
 * Measured with the real fonts of LVGL and app/main. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include "l10n.h"
#include "ov_grid.h"
#include "ov_tr.h"
#include "ui_fonts.h"

static language_t s_lang;
language_t l10n_current(void) { return s_lang; }
/* only for drawing glyphs, which this test does not do */
uint32_t lv_draw_buf_width_to_stride(uint32_t w, lv_color_format_t cf) { (void)w; (void)cf; return 0; }

static int width(const char *s)
{
    lv_point_t z;
    lv_text_get_size(&z, s, ui_font(&lv_font_montserrat_12), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return (int)z.x;
}

int main(void)
{
    int bad = 0, widest = 0;
    ui_fonts_init();
    for (int l = 0; l < LANG_COUNT; l++) {
        s_lang = (language_t)l;
        for (int m = 0; m < grid_model_count(); m++) {
            char name[96];
            snprintf(name, sizeof name, "%s", ov_tr(grid_model_name(m)));
            for (char *w = strtok(name, " "); w; w = strtok(NULL, " ")) {
                int px = width(w);
                if (px > widest) widest = px;
                if (px > GRID_MODEL_W || px <= 0) {
                    printf("language %d, model \"%s\": \"%s\" is %d px, the cell %d\n", l, grid_model_name(m), w, px, GRID_MODEL_W);
                    bad = 1;
                }
            }
        }
    }
    if (!bad) printf("test_models_fit: ok, widest word %d px of %d\n", widest, GRID_MODEL_W);
    return bad;
}
