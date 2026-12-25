/* The header of the climb profile cell as LVGL objects: category chip and caption side by side, inside the cell, in the
 * colours of the theme, in every language. The route is made up here. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include "ov_cell.h"
#include "ov_tr.h"
#include "ov_ui_priv.h"
#include "theme.h"
#include "ui_fonts.h"

/* wanted by ov_screen.c, as in ov_ride.c */
ov_theme_mode_t ov_ui_theme_mode_now(void) { return OV_THEME_DAY; }
void ov_ui_zoom(int delta) { (void)delta; }
const lv_font_t *ov_ui_font(const lv_font_t *font) { return ui_font(font); }
const char *ov_ui_tr(const char *italian) { return ov_tr(italian); }
bool ov_ui_imperial(void) { return false; }
int ov_ui_hour(int hour) { return hour; }
int64_t esp_timer_get_time(void) { return 0; }

static int s_bad, s_category;
#define CHECK(c) do { if (!(c)) { s_bad++; printf("line %d: %s (language %d, %dx%d)\n", __LINE__, #c, (int)lang, w, h); } } while (0)
static uint8_t s_px[240 * 32 * 2];
static uint16_t s_screen[320][240], s_seen[320][240];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    const uint16_t *p = (const uint16_t *)px;
    for (int y = a->y1; y <= a->y2; y++) for (int x = a->x1; x <= a->x2; x++) s_screen[y][x] = *p++;
    lv_display_flush_ready(d);
}

static int32_t s_div = 16;
static bool at(void *ctx, uint32_t cm, ov_point_t *out)
{
    (void)ctx;
    memset(out, 0, sizeof *out);
    out->elevation_cm = 40000 + (int32_t)(cm / (uint32_t)s_div);
    return true;
}

static bool climb(void *ctx, uint32_t i, ovr_climb_t *out)   /* 11.0-17.2 km and 20.0-26.2 km */
{
    (void)ctx;
    memset(out, 0, sizeof *out);
    out->start_distance_cm = 1100000 + i * 900000;
    out->end_distance_cm = out->start_distance_cm + 620000;
    out->category = (uint8_t)s_category;
    return true;
}

int main(void)
{
    lv_init();
    ui_fonts_init();
    lv_display_t *d = lv_display_create(240, 320);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, s_px, NULL, sizeof s_px, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);
    theme_init(THEME_LIGHT);
    ov_style_init();

    const ov_track_t route = { .total_cm = 3000000, .climb_count = 2, .at = at, .climb = climb };
    static const uint32_t k_at[] = { 0, 1080000, 1400000, 2900000 };   /* km away, metres away, on the climb, all climbs done */
    static const int k_size[][2] = { { 240, 175 }, { 240, 116 }, { 120, 116 } };   /* 2x3, 2x2, and one too narrow for the caption */
    for (language_t lang = 0; lang < LANG_COUNT; lang++) {
        l10n_set(lang);
        for (size_t s = 0; s < sizeof k_size / sizeof *k_size; s++) {
            int w = k_size[s][0], h = k_size[s][1];
            lv_obj_t *o = ov_climbprof_create(lv_screen_active(), 0, 0, w, h);
            lv_obj_t *body = lv_obj_get_child(o, 0), *chip = lv_obj_get_child(body, 0), *head = lv_obj_get_child(body, 1);
            for (int i = 0; i < 48; i++) {   /* the same object all along: position, category and theme change under it */
                bool done = i % 4 == 3, night = i / 4 % 2;
                s_category = i / 8;          /* 0 none .. 5 HC */
                theme_set(night ? THEME_DARK : THEME_LIGHT);
                ov_style_set_night(night);
                ov_climbprof_update(o, &route, 1, k_at[i % 4], "");
                lv_refr_now(d);
                bool with_chip = s_category && !done;
                int left = lv_obj_get_x(head), right = lv_obj_get_x(head) + lv_obj_get_width(head);
                CHECK(lv_obj_has_flag(chip, LV_OBJ_FLAG_HIDDEN) == !with_chip);
                if (with_chip) {
                    CHECK(lv_obj_get_x(chip) + lv_obj_get_width(chip) < left);
                    left = lv_obj_get_x(chip);
                    CHECK(lv_obj_get_y(chip) >= 0 && lv_obj_get_y(chip) + lv_obj_get_height(chip) <= CELL_NAME_H);
                    CHECK(lv_color_eq(lv_obj_get_style_border_color(chip, 0), theme_colors()->fg));
                    CHECK(lv_color_eq(lv_obj_get_style_text_color(chip, 0), theme_colors()->fg));
                    CHECK(lv_obj_get_style_bg_opa(chip, 0) == LV_OPA_TRANSP);
                }
                CHECK(left >= CELL_PAD_H && right <= w - CELL_PAD_H);
                CHECK(LV_ABS(left - (w - right)) <= 1);   /* centred */
                CHECK(lv_obj_get_y(head) == CELL_PAD_V && lv_obj_get_y(head) + lv_obj_get_height(head) <= CELL_NAME_H);
                CHECK(lv_color_eq(lv_obj_get_style_text_color(head, 0), theme_colors()->muted));
                if (w == 240) CHECK(!strstr(lv_label_get_text(head), "..."));
            }
            lv_obj_delete(o);
        }
    }
    language_t lang = LANG_IT;   /* another route with a climb of the same number, on a page already built: drawn as on a new one */
    int w = 240, h = 175;
    for (int done = 0; done < 2; done++) {   /* before the climb; all climbs done: the whole route */
        uint32_t here = done ? 2900000 : 0;
        s_div = 16;
        lv_obj_t *o = ov_climbprof_create(lv_screen_active(), 0, 0, w, h);
        ov_climbprof_update(o, &route, 1, here, "");
        lv_refr_now(d);
        memcpy(s_seen, s_screen, sizeof s_seen);
        s_div = 8;
        ov_climbprof_update(o, &route, 2, here, "");
        lv_refr_now(d);
        CHECK(memcmp(s_seen, s_screen, sizeof s_seen));
        memcpy(s_seen, s_screen, sizeof s_seen);
        lv_obj_delete(o);
        o = ov_climbprof_create(lv_screen_active(), 0, 0, w, h);
        ov_climbprof_update(o, &route, 2, here, "");
        lv_refr_now(d);
        CHECK(!memcmp(s_seen, s_screen, sizeof s_seen));
        lv_obj_delete(o);
    }
    puts(s_bad ? "test_climbprof: FAILED" : "test_climbprof: ok");
    return s_bad != 0;
}
