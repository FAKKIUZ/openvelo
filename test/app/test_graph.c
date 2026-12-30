/* The graphs of a data page: scale, gaps, zone colours, when they draw again, names in every language, both themes.
 * Uses the simulator objects. With a folder as argument it leaves pictures there (PPM). SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "config.h"
#include "health.h"
#include "l10n.h"
#include "ov_cell.h"
#include "ov_graph.h"
#include "ov_hist.h"
#include "stats.h"
#include "theme.h"
#include "ui_fonts.h"
#include "units.h"

static int s_bad;
#define CHECK(c) do { if (!(c)) { s_bad++; printf("line %d: %s\n", __LINE__, #c); } } while (0)
#define NONE OV_GRAPH_NONE
#define LAST (OV_GRAPH_COLS - 1)

static bool s_ftp = true, s_imperial;
static const char *s_live = "--";
static uint16_t s_cols[OV_GRAPH_COLS];
static uint32_t s_version;
static ov_graph_t s_asked;
/* zones of 20 bpm from 100, of 50 W from 100 */
int health_hr_zone(int bpm) { return bpm < 100 ? 0 : LV_MIN((bpm - 80) / 20, HR_ZONES); }
int health_pwr_zone(int w) { return !s_ftp || w < 100 ? 0 : LV_MIN((w - 50) / 50, PWR_ZONES); }
int health_hr_zone_low(int z) { return 80 + 20 * z; }
int health_pwr_zone_low(int z) { return s_ftp ? 50 + 50 * z : 0; }
uint32_t ov_hist_graph(ov_graph_t g, uint16_t out[OV_GRAPH_COLS]) { s_asked = g; memcpy(out, s_cols, sizeof s_cols); return s_version; }
void field_value(field_id_t id, char *buf, size_t n)
{
    CHECK(id == FIELD_STAT(s_asked == OV_GRAPH_HR ? STAT_HR : s_asked == OV_GRAPH_POWER ? STAT_POWER : STAT_SPEED, AGG_CUR));
    snprintf(buf, n, "%s", s_live);
}
static int s_example;
void field_example(field_id_t id, char *buf, size_t n)   /* the same as in fields.c */
{
    s_example = id == FIELD_HR_GRAPH ? 145 : id == FIELD_PWR_GRAPH ? 210 : 246;
    if (id == FIELD_SPEED_GRAPH) snprintf(buf, n, "24.6");
    else snprintf(buf, n, "%d", s_example);
}
const char *field_name(field_id_t id) { return tr(id == FIELD_STAT(STAT_HR, AGG_CUR) ? "HR" : id == FIELD_STAT(STAT_POWER, AGG_CUR) ? "Power" : id == FIELD_STAT(STAT_SPEED, AGG_CUR) ? "Speed" : "?"); }
const char *field_unit(field_id_t id) { return tr(id == FIELD_HR_GRAPH ? "bpm" : id == FIELD_PWR_GRAPH ? "W" : s_imperial ? "mph" : "km/h"); }

static uint16_t s_fb[320][240];
static uint8_t s_px[240 * 320 * 2];
static int s_flushed;   /* pixels sent since the last look */
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++) memcpy(&s_fb[y][a->x1], px + 2 * w * (y - a->y1), 2 * w);
    s_flushed += w * lv_area_get_height(a);
    lv_display_flush_ready(d);
}
static void picture(const char *dir, const char *name, int h)
{
    char path[256];
    if (!dir) return;
    snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6 240 %d 255\n", h);
    for (int y = 0; y < h; y++) for (int x = 0; x < 240; x++) {
        int p = s_fb[y][x];
        fputc((p >> 11) * 255 / 31, f); fputc((p >> 5 & 63) * 255 / 63, f); fputc((p & 31) * 255 / 31, f);
    }
    fclose(f);
}

static lv_obj_t *kid(lv_obj_t *o, int i) { return lv_obj_get_child(o, i); }   /* name, unit, value, plot */
static bool shows(lv_obj_t *l, const char *t) { return !strcmp(lv_label_get_text(l), t); }
static int s_x0, s_y0, s_y1;   /* the plot on screen */
static int tall(int col, lv_color_t c)   /* pixels of this colour in a column, over the line at the foot */
{
    int n = 0;
    for (int y = s_y0; y < s_y1; y++) {
        n += s_fb[y][s_x0 + 2 * col] == lv_color_to_u16(c);
        CHECK(s_fb[y][s_x0 + 2 * col] == s_fb[y][s_x0 + 2 * col + 1]);
    }
    return n;
}
static void clear(void) { for (int i = 0; i < OV_GRAPH_COLS; i++) s_cols[i] = NONE; s_version++; }

int main(int argc, char **argv)
{
    int lo, hi;
    uint16_t v[4] = { NONE, NONE, NONE, NONE };
    CHECK(!ov_graph_range(v, 4, 40, &lo, &hi));
    v[1] = 150; CHECK(ov_graph_range(v, 4, 40, &lo, &hi) && lo == 130 && hi == 170);      /* one value: in the middle */
    v[2] = 153; CHECK(ov_graph_range(v, 4, 40, &lo, &hi) && lo == 131 && hi == 171);
    v[3] = 220; CHECK(ov_graph_range(v, 4, 40, &lo, &hi) && lo == 150 && hi == 220);      /* wide enough: as it is */
    v[2] = v[3] = NONE; v[1] = 0; CHECK(ov_graph_range(v, 4, 100, &lo, &hi) && lo == 0 && hi == 100);   /* never below 0 */
    v[0] = NONE - 1; CHECK(ov_graph_range(v, 4, 100, &lo, &hi) && lo == 0 && hi == NONE - 1);

    lv_init();
    ui_fonts_init();
    lv_display_t *d = lv_display_create(240, 320);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, s_px, NULL, sizeof s_px, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);
    static const int k_h[] = { 116, 175, 99, 148 };   /* 2x2 and 2x3, a ride and the editor */
    static const field_id_t k_f[] = { FIELD_HR_GRAPH, FIELD_PWR_GRAPH, FIELD_SPEED_GRAPH };
    static const char *const k_max[] = { "255", "2500", "100.0" };
    for (int run = 0; run < 24; run++) {
        int k = run % 3, h = k_h[run / 3 % 4];
        bool dark = run >= 12;
        l10n_set(LANG_IT);
        theme_init(dark ? THEME_DARK : THEME_LIGHT);
        lv_obj_set_style_bg_color(lv_screen_active(), theme_colors()->bg, 0);
        s_ftp = true;
        s_live = "--";
        clear();
        lv_obj_t *o = ov_graph_create(lv_screen_active(), k_f[k], 240, h, false), *plot = kid(o, 3);
        CHECK(s_asked == (ov_graph_t)k && shows(kid(o, 2), "--") && lv_obj_has_state(kid(o, 2), LV_STATE_USER_1));
        lv_refr_now(d);
        s_x0 = lv_obj_get_x(plot);
        s_y0 = lv_obj_get_y(plot);
        s_y1 = s_y0 + lv_obj_get_height(plot) - 1;
        int room = s_y1 - s_y0;
        CHECK(lv_obj_get_width(plot) == 216 && s_x0 == 12 && room >= 60 && s_y1 < h - 1);
        for (int i = 0; i < OV_GRAPH_COLS; i++) CHECK(tall(i, theme_colors()->bg) == room);   /* no data: the line at the foot only */
        CHECK(s_fb[s_y1][s_x0] == lv_color_to_u16(theme_colors()->line));

        /* the lowest value can be seen, the highest reaches the top, a gap stays empty */
        static const uint16_t k_v[3][3] = { { 110, 190, 150 }, { 0, 400, 200 }, { 0, 400, 200 } };
        lv_color_t c[3] = { theme_zone(1), theme_zone(5), theme_zone(3) };
        if (k == 1) { c[0] = theme_colors()->muted; c[1] = theme_zone(7); c[2] = theme_zone(3); }
        if (k == 2) c[0] = c[1] = c[2] = theme_colors()->accent;
        s_cols[LAST] = k_v[k][0]; s_cols[LAST - 1] = k_v[k][1]; s_cols[LAST - 3] = k_v[k][2];
        s_live = "88";
        s_flushed = 0;
        ov_graph_update(o);
        lv_refr_now(d);
        CHECK(shows(kid(o, 2), "88") && !lv_obj_has_state(kid(o, 2), LV_STATE_USER_1));
        for (int i = 0; i < OV_GRAPH_COLS; i++) CHECK(tall(i, theme_colors()->bg) == room);   /* the columns wait for the next one */
        CHECK(s_flushed < 240 * 30);                    /* only the number was drawn */
        s_version++;
        ov_graph_update(o);
        lv_refr_now(d);
        CHECK(tall(LAST, c[0]) == 2 && tall(LAST - 1, c[1]) == room && tall(LAST - 2, theme_colors()->bg) == room);
        int mid = tall(LAST - 3, c[2]);
        CHECK(mid >= room / 2 && mid <= room / 2 + 2);
        s_flushed = 0;
        ov_graph_update(o);
        lv_refr_now(d);
        CHECK(!s_flushed);                              /* nothing new: nothing drawn */

        theme_set(dark ? THEME_LIGHT : THEME_DARK);
        ov_graph_update(o);
        lv_refr_now(d);
        CHECK(tall(LAST - 1, k == 2 ? theme_colors()->accent : theme_zone(k ? 7 : 5)) == room);
        if (k == 1) {                                   /* no FTP: grey */
            s_ftp = false;                              /* at once: no new column */
            ov_graph_update(o);
            lv_refr_now(d);
            CHECK(tall(LAST - 1, theme_colors()->muted) == room);
        }
        if (k == 2) {                                   /* miles chosen in the settings: the unit too, and its place */
            s_imperial = true;
            ov_graph_update(o);
            lv_obj_update_layout(o);
            lv_obj_t *made = ov_graph_create(lv_screen_active(), k_f[k], 240, h, false);
            lv_obj_update_layout(made);
            CHECK(shows(kid(o, 1), "mph") && lv_obj_get_x(kid(o, 1)) == lv_obj_get_x(kid(made, 1)) && lv_obj_get_width(kid(o, 0)) == lv_obj_get_width(kid(made, 0)));
            lv_obj_delete(made);
            s_imperial = false;
            ov_graph_update(o);
            CHECK(shows(kid(o, 1), "km/h"));
        }
        lv_obj_delete(o);
        theme_set(dark ? THEME_DARK : THEME_LIGHT);

        /* the editor: an example without data, its last column at the value shown; real columns as soon as there are some */
        clear();
        s_ftp = true;
        s_live = "--";
        o = ov_graph_create(lv_screen_active(), k_f[k], 240, h, true);
        lv_refr_now(d);
        CHECK(!shows(kid(o, 2), "--") && !lv_obj_has_state(kid(o, 2), LV_STATE_USER_1));
        lv_color_t end = k == 2 ? theme_colors()->accent : theme_zone(k ? health_pwr_zone(s_example) : health_hr_zone(s_example));
        for (int i = 0; i < OV_GRAPH_COLS; i++) CHECK(tall(i, theme_colors()->bg) <= room - 2);
        CHECK(tall(LAST, end) > room / 2 && tall(LAST, end) < room);
        s_cols[LAST] = k_v[k][1];
        s_version++;
        ov_graph_update(o);
        lv_refr_now(d);
        CHECK(tall(LAST, c[1]) > 2 && tall(0, theme_colors()->bg) == room);
        CHECK(shows(kid(o, 2), "--"));              /* real columns, sensor off: no invented number beside them */
        lv_obj_delete(o);

        /* every language: the whole name, nothing over the longest value, all inside the cell */
        s_live = k_max[k];
        for (int l = 0; l < LANG_COUNT; l++) for (int imp = 0; imp < 2; imp++) {
            l10n_set((language_t)l);
            s_imperial = imp;
            o = ov_graph_create(lv_screen_active(), k_f[k], 240, h, false);
            lv_obj_update_layout(o);
            lv_obj_t *n = kid(o, 0), *u = kid(o, 1), *val = kid(o, 2);
            lv_point_t z;
            const char *name = field_name(FIELD_STAT(k == 0 ? STAT_HR : k == 1 ? STAT_POWER : STAT_SPEED, AGG_CUR));
            CHECK(shows(n, name));
            lv_text_get_size(&z, name, ui_font(&lv_font_montserrat_12), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            if (lv_obj_get_width(n) < z.x) { s_bad++; printf("%s: \"%s\" is %d px of %d\n", l10n_name((language_t)l), name, (int)z.x, (int)lv_obj_get_width(n)); }
            CHECK(lv_obj_get_x(n) >= CELL_PAD_H && lv_obj_get_x(n) + lv_obj_get_width(n) < lv_obj_get_x(u));
            CHECK(lv_obj_get_x(u) + lv_obj_get_width(u) < lv_obj_get_x(val) && lv_obj_get_x(val) + lv_obj_get_width(val) <= 240 - CELL_PAD_H);
            CHECK(lv_obj_get_y(val) >= 0 && lv_obj_get_y(val) + lv_obj_get_height(val) <= s_y0);
            lv_obj_delete(o);
        }
        s_imperial = false;

        if (h == 116 || h == 175) {                     /* what a ride looks like, with a lost sensor */
            for (int i = 0; i < OV_GRAPH_COLS; i++) {
                double hill = sin(i / 14.0) * 0.5 + sin(i / 3.0) * 0.12 + 0.5;
                s_cols[i] = i < 8 || (i > 60 && i < 67) ? NONE : (uint16_t)(k == 0 ? 105 + 80 * hill : k == 1 ? LV_MAX(0, 330 * hill) : 80 + 300 * (1 - hill));
            }
            s_live = k == 0 ? "152" : k == 1 ? "214" : "27.4";
            s_version++;
            l10n_set(LANG_IT);
            o = ov_graph_create(lv_screen_active(), k_f[k], 240, h, false);
            lv_refr_now(d);
            char name[40];
            snprintf(name, sizeof name, "graph-%d-%d-%s", h, k, dark ? "night" : "day");
            picture(argc > 1 ? argv[1] : NULL, name, h);
            lv_obj_delete(o);
        }
    }
    if (!s_bad) printf("test_graph: ok\n");
    return s_bad != 0;
}
