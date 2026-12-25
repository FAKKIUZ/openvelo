/* The route profile cell as LVGL objects: texts in every language, colours of the climbs, columns ridden, a flat route,
 * and when it is drawn again. The routes are made up here. SPDX-License-Identifier: GPL-3.0-or-later */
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
static bool s_imperial;
bool ov_ui_imperial(void) { return s_imperial; }
int ov_ui_hour(int hour) { return hour; }
int64_t esp_timer_get_time(void) { return 0; }

static int s_bad;
#define CHECK(c) do { if (!(c)) { s_bad++; printf("line %d: %s\n", __LINE__, #c); } } while (0)
static uint16_t s_px[240 * 32], s_screen[320][240];
static int s_flushed;
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    const uint16_t *p = (const uint16_t *)px;
    for (int y = a->y1; y <= a->y2; y++) for (int x = a->x1; x <= a->x2; x++) s_screen[y][x] = *p++;
    s_flushed++;
    lv_display_flush_ready(d);
}
static bool redrawn(lv_display_t *d) { s_flushed = 0; lv_refr_now(d); return s_flushed > 0; }

/* 100 km: 400 m high, a climb of 10 km at 7 % from km 40, then 1100 m to the end. A second
 * climb of 300 m, shorter than a column, is only declared at km 90: the elevation does not show it */
static int32_t s_step = 70000;
static bool at(void *ctx, uint32_t cm, ov_point_t *out)
{
    (void)ctx;
    memset(out, 0, sizeof *out);
    out->elevation_cm = cm < 4000000 ? 40000 : cm < 5000000 ? 40000 + (int32_t)((int64_t)s_step * (cm - 4000000) / 1000000) : 40000 + s_step;
    return true;
}
static bool climb(void *ctx, uint32_t i, ovr_climb_t *out)
{
    (void)ctx;
    memset(out, 0, sizeof *out);
    out->start_distance_cm = i ? 9010000 : 4000000;
    out->end_distance_cm = i ? 9040000 : 5000000;
    out->average_gradient = i ? 1000 : 700;
    return true;
}
static bool no_ele(void *ctx, uint32_t cm, ov_point_t *out) { at(ctx, cm, out); out->elevation_cm = OV_ELE_UNKNOWN; return true; }

static uint16_t rgb(uint32_t hex) { return lv_color_to_u16(lv_color_hex(hex)); }
static bool hidden(lv_obj_t *o) { return lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN); }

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

    const ov_track_t route = { .total_cm = 10000000, .climb_count = 2, .at = at, .climb = climb, .max_elevation_cm = 110000 };
    const ov_track_t bare = { .total_cm = 10000000, .at = no_ele, .climb = climb, .max_elevation_cm = OV_ELE_UNKNOWN };
    static const int k_h[] = { 175, 116 };   /* 2x3, 2x2 */
    for (int s = 0; s < 2; s++) {
        int h = k_h[s], base = h - 19;   /* the lowest row of the drawing */
        for (language_t lang = 0; lang < LANG_COUNT; lang++) {
            l10n_set(lang);
            const char *title = tr("Route profile");
            lv_obj_t *o = ov_routeprof_create(lv_screen_active(), 0, 0, 240, h, title);
            lv_obj_t *head = lv_obj_get_child(o, 0), *graph = lv_obj_get_child(o, 1), *len = lv_obj_get_child(o, 2), *top = lv_obj_get_child(o, 3), *msg = lv_obj_get_child(o, 4);
            static const char *const k_msg[] = { "Nessun percorso", "Fuori percorso", "Cerco il GPS...", "Quote assenti" };
            for (int m = 0; m < 4; m++) {   /* nothing to draw: the title stays, one message */
                ov_routeprof_update(o, m == 3 ? &bare : NULL, 1, 0, k_msg[m]);
                lv_refr_now(d);
                CHECK(!hidden(msg) && hidden(graph) && hidden(len) && hidden(top) && !hidden(head));
                CHECK(!strcmp(lv_label_get_text(msg), ov_tr(k_msg[m])));
                CHECK(lv_obj_get_y(msg) >= CELL_NAME_H && lv_obj_get_y(msg) + lv_obj_get_height(msg) <= h);
            }
            ov_routeprof_update(o, &route, 1, 0, "");
            lv_refr_now(d);
            CHECK(hidden(msg) && !hidden(graph) && !hidden(len) && !hidden(top));
            CHECK(!strcmp(lv_label_get_text(head), title));   /* not cut */
            CHECK(lv_obj_get_y(head) + lv_obj_get_height(head) <= CELL_NAME_H);
            CHECK(!strcmp(lv_label_get_text(len), "100.0 km") && strstr(lv_label_get_text(top), "1100"));
            CHECK(lv_obj_get_x(len) + lv_obj_get_width(len) < lv_obj_get_x(top) && lv_obj_get_x(top) + lv_obj_get_width(top) <= 240 - CELL_PAD_H);
            lv_obj_delete(o);
        }
        l10n_set(LANG_IT);
        lv_obj_t *o = ov_routeprof_create(lv_screen_active(), 0, 0, 240, h, "Profilo percorso");
        lv_obj_t *len = lv_obj_get_child(o, 2), *top = lv_obj_get_child(o, 3);
        /* 108 columns of 2 px from x = 12: the first climb in columns 43..53, the second in 97 */
        ov_routeprof_update(o, &route, 1, 0, "");
        lv_refr_now(d);
        uint16_t grade7 = rgb(ov_palette()->grade[2]), grade10 = rgb(ov_palette()->grade[3]);
        CHECK(s_screen[base][12 + 2 * 43] == grade7 && s_screen[base][12 + 2 * 53] == grade7);
        CHECK(s_screen[base][12 + 2 * 97] == grade10);            /* a short climb still has its column */
        uint16_t grey = s_screen[base][12 + 2 * 20];
        CHECK(grey == s_screen[base][12 + 2 * 42] && grey == s_screen[base][12 + 2 * 54] && grey == s_screen[base][12 + 2 * 98]);
        CHECK(grey != grade7 && grey != grade10 && grey != s_screen[base][4]);

        CHECK(s_screen[base - 6][12 - 4] == rgb(ov_palette()->text));   /* the dot at the start, whole: left of the columns too */
        CHECK(!redrawn(d));                                       /* the same again, or less than a column: nothing drawn */
        ov_routeprof_update(o, &route, 1, 50000, "");
        CHECK(!redrawn(d));
        ov_routeprof_update(o, &route, 1, 4700000, "");        /* column 50: inside the climb */
        CHECK(redrawn(d));
        CHECK(s_screen[base][12 + 2 * 20] != grey && s_screen[base][12 + 2 * 43] != grade7);   /* ridden: faded */
        CHECK(s_screen[base][12 + 2 * 53] == grade7 && s_screen[base][12 + 2 * 80] == grey);
        CHECK(s_screen[base][12 + 2 * 50] == rgb(ov_palette()->text));                         /* the rider */
        ov_routeprof_update(o, &route, 1, 20000000, "");       /* past the end */
        CHECK(redrawn(d) && s_screen[base][12 + 2 * 97] != grade10);
        CHECK(s_screen[CELL_NAME_H + 8 - 1][228 + 4] == rgb(ov_palette()->text));              /* the dot at the end */

        s_imperial = true;                                        /* the units change under it */
        ov_routeprof_update(o, &route, 1, 0, "");
        CHECK(!strcmp(lv_label_get_text(len), "62.1 mi") && strstr(lv_label_get_text(top), "ft"));
        s_imperial = false;
        ov_routeprof_update(o, &route, 1, 0, "");
        redrawn(d);
        ov_style_set_night(true);                                 /* the theme too */
        ov_routeprof_update(o, &route, 1, 0, "");
        CHECK(redrawn(d) && s_screen[base][12 + 2 * 43] == rgb(ov_palette()->grade[2]));
        ov_style_set_night(false);
        ov_routeprof_update(o, &route, 1, 0, "");
        redrawn(d);

        int top_row = CELL_NAME_H + 14;                           /* another route: 700 m of climb fill the height... */
        CHECK(s_screen[base - (base - top_row) * 3 / 4][12 + 2 * 70] == grey);
        s_step = 500;                                             /* ... 5 m must not */
        ov_routeprof_update(o, &route, 2, 0, "");
        CHECK(redrawn(d) && s_screen[base - (base - top_row) * 3 / 4][12 + 2 * 70] == s_screen[top_row][4]);
        s_step = 70000;
        lv_obj_delete(o);
    }
    puts(s_bad ? "test_routeprof: FAILED" : "test_routeprof: ok");
    return s_bad != 0;
}
