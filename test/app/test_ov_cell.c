/* Name, value and unit of the data page cells: every field, format and language, on the page of a ride and in the editor,
 * measured with the real fonts of LVGL and app/main. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include "config.h"
#include "fields.h"
#include "ov_cell.h"
#include "ov_fieldfmt.h"
#include "ov_fonts.h"
#include "ov_grid.h"
#include "ui_fonts.h"

static app_cfg_t s_cfg;
app_cfg_t *config_get(void) { return &s_cfg; }
/* only for drawing glyphs, which this test does not do */
uint32_t lv_draw_buf_width_to_stride(uint32_t w, lv_color_format_t cf) { (void)w; (void)cf; return 0; }

static int s_bad;
#define CHECK(c, ...) do { if (!(c)) { s_bad++; printf("line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static lv_point_t size(const char *s, const lv_font_t *f)
{
    lv_point_t z = { 0, 0 };
    if (*s) lv_text_get_size(&z, s, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return z;
}

/* nothing leaves the cell, nothing covers anything else */
static void check_cell(int lang, int w, int h, const char *name, const char *unit, const char *text)
{
    const lv_font_t *small = ui_font(&lv_font_montserrat_12);
    ov_cell_t c;
    ov_cell_layout(&c, (language_t)lang, w, h, name, true, unit, text, NULL);
    lv_point_t n = size(c.name, small), v = size(text, c.font), u = size(unit, small);
#define OK(cond, what) CHECK(cond, "%s, cell %dx%d, \"%s\" as \"%s\", \"%s\" %s: %s", l10n_name((language_t)lang), w, h, name, c.name, text, unit, what)
    OK(n.x <= c.name_w && n.x <= w - 2 * CELL_PAD_H, "name too long");
    OK(c.val_y >= CELL_PAD_V + n.y && c.val_y + v.y <= h, "value out of its area");
    OK(2 * (c.val_x < 0 ? -c.val_x : c.val_x) + v.x <= w, "value wider than the cell");
    OK(c.unit_on == (*unit && !ov_cell_no_data(text)), "unit shown");
    if (!c.unit_on) return;
    int ux = c.unit_x - u.x / 2, vx = c.val_x - v.x / 2, nx = c.name_x - n.x / 2;
    OK(ux >= -w / 2 && ux + u.x <= w / 2 + 1 && c.unit_y + u.y <= h, "unit out of the cell");
    if (c.unit_y == CELL_PAD_V) OK(ux >= nx + n.x, "unit on the name");
    else OK(ux >= vx + v.x, "unit on the value");
}

/* texts the field can really show: times and words have no unit, a statistic has its own decimals */
static bool possible(field_id_t f, const char *unit, const char *text)
{
    if (!*unit || ov_cell_no_data(text)) return true;
    if (strspn(text, ".0123456789") != strlen(text)) return false;
    if (f < FIELD_STAT_BASE || f >= FIELD_STAT_END) return true;
    stat_id_t st = (stat_id_t)((f - FIELD_STAT_BASE) / AGG_COUNT);
    const char *dot = strchr(text, '.');
    if ((dot ? strlen(dot + 1) : 0) != stats_info(st)->decimals) return false;
    return !((st == STAT_HR || st == STAT_CADENCE) && strlen(text) > 3);
}

/* the example of the editor: a text, like those of the field, that fits */
static void check_example(int lang, int w, int h, field_id_t f)
{
    char text[24] = "";
    field_example(f, text, sizeof text);
    if (f == FIELD_SESSION_TIME || f == FIELD_TOTAL_TIME || f == FIELD_DISTANCE || f == FIELD_LAPS || f == FIELD_LAP_DIST ||
        f == FIELD_LAP_TIME || f == FIELD_LAP_SPEED || f == FIELD_CALORIES) return;   /* never without a value in field_value() */
    CHECK(*text && !ov_cell_no_data(text), "%s: field %d, example \"%s\"", l10n_name((language_t)lang), f, text);
    if (f == FIELD_HR_ZONE_BAR || f == FIELD_PWR_ZONE_BAR) return;   /* drawn: the unit is of the other number */
    CHECK(possible(f, field_unit(f), text) || f == FIELD_SHIFT_BATT, "field %d cannot show \"%s\"", f, text);
    check_cell(lang, w, h, field_name(f), field_unit(f), text);
}

static const lv_font_t *font(int w, int h, const char *text, const lv_font_t *keep)
{
    ov_cell_t c;
    ov_cell_layout(&c, LANG_IT, w, h, "Velocità", true, "km/h", text, keep);
    return c.font;
}

int main(void)
{
    static const char *const k_text[] = { "--", "--:--", "0", "9.9", "30.0", "100.0", "145", "1284", "12.34", "188.88", "1:23:45", "10:00:00", "3/13", "3/--", "Z3", "NE", "Cat. 4" };
    int seen[FIELD_COUNT] = { 0 }, listed = 0;   /* every field that exists is in one group of the chooser, once */
    for (int g = 0; g < field_group_count(); g++) {
        const field_id_t *ids;
        int n = field_group_items(g, &ids);
        for (int i = 0; i < n; i++, listed++) CHECK(!seen[ids[i]]++, "field %d twice", ids[i]);
    }
    for (int f = 0; f < FIELD_COUNT; f++)
        CHECK(seen[f] || (f >= FIELD_STAT_END && f < FIELD_DISTANCE), "field %d in no group", f);
    CHECK(listed == 91, "%d fields listed", listed);
    static const int k_page[] = { 292, 288, 248 };   /* a ride, a ride with the route bar, the editor */
    ui_fonts_init();
    for (int l = 0; l < LANG_COUNT; l++) {
        l10n_set((language_t)l);
        for (int imp = 0; imp < 2; imp++) {
            s_cfg.imperial = imp;
            fields_init();
            CHECK(strstr(field_name(FIELD_CLIMB_GRADE), imp ? " 330 " : " 100 "), "%s: %s", l10n_name((language_t)l), field_name(FIELD_CLIMB_GRADE));
            for (int f = 1; f < FIELD_COUNT; f++) {
                if (f == FIELD_MAP || f == FIELD_CLIMB_PROFILE || f == FIELD_ROUTE_PROFILE || f == FIELD_NEXT_TURN || (f >= FIELD_HR_GRAPH && f <= FIELD_SPEED_GRAPH) || !field_name((field_id_t)f)[0]) continue;   /* drawn, not written; free ids */
                for (int fmt = 0; fmt < GRID_FMT_COUNT; fmt++) {
                    if (!(field_formats((field_id_t)f) & GRID_BIT(fmt))) continue;
                    for (int p = 0; p < 3; p++) {
                        grid_widget_t g = { (uint8_t)f, 0, 0, (uint8_t)fmt };
                        int x, y, w, h;
                        grid_rect(&g, 240, k_page[p], &x, &y, &w, &h);
                        const char *unit = field_unit((field_id_t)f);
                        check_example(l, w, h, (field_id_t)f);
                        for (size_t t = 0; t < sizeof k_text / sizeof k_text[0]; t++)
                            if (possible((field_id_t)f, unit, k_text[t]))
                                check_cell(l, w, h, field_name((field_id_t)f), unit, k_text[t]);
                    }
                }
            }
        }
    }

    /* the names of the groups: whole words, two lines at most */
    const lv_font_t *tile = ui_font(&lv_font_montserrat_14);
    for (int l = 0; l < LANG_COUNT; l++) {
        l10n_set((language_t)l);
        for (int g = 0; g < field_group_count(); g++) {
            char name[64];
            lv_point_t z;
            lv_text_get_size(&z, field_group_name(g), tile, 0, 0, GROUP_TEXT_W, LV_TEXT_FLAG_NONE);
            CHECK(z.y <= 2 * lv_font_get_line_height(tile) && z.y <= GROUP_H, "%s: \"%s\" too high", l10n_name((language_t)l), field_group_name(g));
            snprintf(name, sizeof name, "%s", field_group_name(g));
            for (char *w = strtok(name, " "); w; w = strtok(NULL, " "))
                CHECK(size(w, tile).x <= GROUP_TEXT_W, "%s: \"%s\" is %d px of %d", l10n_name((language_t)l), w, (int)size(w, tile).x, GROUP_TEXT_W);
        }
    }

    /* the numbers are as large as decided, the same in the editor from two rows up */
    CHECK(font(120, 58, "30.0", NULL) == &ov_font_num_36, "1x1");
    CHECK(font(120, 116, "30.0", NULL) == &ov_font_num_54, "1x2");
    CHECK(font(240, 116, "30.0", NULL) == &ov_font_num_72, "2x2");
    CHECK(font(240, 175, "30.0", NULL) == &ov_font_num_112, "2x3");
    CHECK(font(120, 99, "30.0", NULL) == &ov_font_num_54, "1x2 in the editor");
    CHECK(font(240, 99, "30.0", NULL) == &ov_font_num_72, "2x2 in the editor");
    CHECK(font(240, 148, "30.0", NULL) == &ov_font_num_112, "2x3 in the editor");
    /* and they do not change with one digit more, or while a sensor is lost */
    CHECK(font(240, 175, "9.9", NULL) == font(240, 175, "10.0", NULL), "9.9 and 10.0");
    CHECK(font(120, 116, "99", NULL) == font(120, 116, "100", NULL), "99 and 100");
    ov_cell_t a, b;   /* neighbour cells, one without a unit: the values on the same line */
    ov_cell_layout(&a, LANG_IT, 120, 116, "Distanza", true, "km", "42.18", NULL);
    ov_cell_layout(&b, LANG_IT, 120, 116, "Orario", true, "", "14:31", NULL);
    CHECK(a.val_y == b.val_y && a.font == b.font && a.unit_y == CELL_PAD_V, "values of neighbours in line");
    /* the name of a point is the user's: never shortened, never cut in the middle of a letter */
    char point[129] = "";
    while (strlen(point) + 2 <= 128) strcat(point, "Ж");
    ov_cell_layout(&a, LANG_IT, 240, 58, point, false, "km", "1.25", NULL);
    CHECK(!strcmp(a.name, point) && a.unit_y != CELL_PAD_V, "long point name kept, unit beside the value");
    ov_cell_layout(&a, LANG_IT, 240, 58, "Velocità controllata dal comune", false, "km", "1.25", NULL);
    CHECK(!strncmp(a.name, "Velocità", 9), "point name not shortened");
    CHECK(font(120, 116, "--", &ov_font_num_36) == &ov_font_num_36, "font kept without data");
    CHECK(ov_cell_no_data("--") && ov_cell_no_data("--:--") && !ov_cell_no_data("3/--") && !ov_cell_no_data("") && !ov_cell_no_data("-2.1"), "no data");

    if (s_bad) printf("test_ov_cell: %d failures\n", s_bad);
    else printf("test_ov_cell: ok\n");
    return s_bad != 0;
}
