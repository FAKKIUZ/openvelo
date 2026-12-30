/* The cells of a data page as LVGL objects: clock without seconds, missing data, name of the next point, zone bars, next turn, graphs.
 * Values and names are made up here; the geometry is tested in test_ov_cell.c. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include "datapage.h"
#include "fields.h"
#include "l10n.h"
#include "ov_ride.h"
#include "theme.h"
#include "ui_fonts.h"

static bool s_edit;   /* what the last drawing was told */
static const char *s_hr = "145", *s_point = "";
const char *field_name(field_id_t id) { return id == FIELD_TIME_OF_DAY ? "Orario" : id == FIELD_NEXT_POINT ? "Prossimo punto" : "FC"; }
const char *field_unit(field_id_t id) { return id == FIELD_TIME_OF_DAY ? "" : id == FIELD_NEXT_POINT ? "km" : "bpm"; }
void field_value(field_id_t id, char *buf, size_t n)
{
    snprintf(buf, n, "%s", id == FIELD_TIME_OF_DAY ? "14:31:05" : id == FIELD_NEXT_POINT ? "1.25" : s_hr);
}
void field_example(field_id_t id, char *buf, size_t n) { snprintf(buf, n, "%s", id == FIELD_TIME_OF_DAY ? "10:24:36" : "133"); }
bool ov_ride_next_point(const char **name, float *metres) { *name = s_point; *metres = 1250; return true; }
lv_obj_t *ov_ride_climbprof_create(lv_obj_t *parent, int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; return lv_obj_create(parent); }
void ov_ride_climbprof_update(lv_obj_t *o, bool edit) { (void)o; s_edit = edit; }
lv_obj_t *ov_ride_routeprof_create(lv_obj_t *parent, int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; return lv_obj_create(parent); }
void ov_ride_routeprof_update(lv_obj_t *o, bool edit) { (void)o; s_edit = edit; }

/* the zone bars: what the page asks for (the drawing is tested in test_zonebar.c) */
static struct { lv_obj_t *obj; field_id_t field; int w, h, updates; } s_bar[2];
static int s_bars;
lv_obj_t *ov_zonebar_create(lv_obj_t *parent, field_id_t f, int w, int h, bool edit)
{
    s_edit = edit;
    lv_obj_t *o = lv_obj_create(parent);
    if (s_bars < 2) { s_bar[s_bars].obj = o; s_bar[s_bars].field = f; s_bar[s_bars].w = w; s_bar[s_bars].h = h; }
    s_bars++;
    return o;
}
void ov_zonebar_update(lv_obj_t *o) { for (int i = 0; i < 2; i++) if (s_bar[i].obj == o) s_bar[i].updates++; }

static struct { lv_obj_t *obj; field_id_t field; int w, h, updates; } s_graph[3];
static int s_graphs;
lv_obj_t *ov_graph_create(lv_obj_t *parent, field_id_t f, int w, int h, bool edit)
{
    s_edit = edit;
    lv_obj_t *o = lv_obj_create(parent);
    if (s_graphs < 3) { s_graph[s_graphs].obj = o; s_graph[s_graphs].field = f; s_graph[s_graphs].w = w; s_graph[s_graphs].h = h; }
    s_graphs++;
    return o;
}
void ov_graph_update(lv_obj_t *o) { for (int i = 0; i < 3; i++) if (s_graph[i].obj == o) s_graph[i].updates++; }

static int s_turns;
static bool s_alone;
lv_obj_t *ov_turncell_create(lv_obj_t *parent, int w, int h, bool alone) { (void)w; (void)h; s_alone = alone; return lv_obj_create(parent); }
void ov_turncell_update(lv_obj_t *o) { (void)o; s_turns++; }

static int s_bad;
#define CHECK(c) do { if (!(c)) { s_bad++; printf("line %d: %s\n", __LINE__, #c); } } while (0)
static bool shows(lv_obj_t *label, const char *text) { return !strcmp(lv_label_get_text(label), text); }
static bool hidden(lv_obj_t *o) { return lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN); }
static bool same(lv_color_t a, lv_color_t b) { return lv_color_eq(a, b); }
static uint8_t s_px[240 * 32 * 2];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) { (void)a; (void)px; lv_display_flush_ready(d); }

int main(void)
{
    lv_init();
    ui_fonts_init();
    lv_display_t *d = lv_display_create(240, 320);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, s_px, NULL, sizeof s_px, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);
    theme_init(THEME_LIGHT);
    l10n_set(LANG_IT);

    static const page_cfg_t pg = { 1, 4, { { FIELD_TIME_OF_DAY, 0, 0, GRID_1x1 }, { FIELD_STAT(STAT_HR, AGG_CUR), 1, 0, GRID_1x1 },
                                          { FIELD_TIME_OF_DAY, 0, 1, GRID_2x1 }, { FIELD_NEXT_POINT, 0, 2, GRID_2x1 } } };
    static datapage_t dp;
    datapage_build(&dp, lv_screen_active(), &pg, 0, 28, 240, 292);
    lv_refr_now(d);

    /* the clock: seconds only in the wide cell */
    CHECK(shows(dp.cell[0].val, "14:31"));
    CHECK(shows(dp.cell[2].val, "14:31:05"));

    /* a sensor is lost and comes back, in both themes: muted, no unit, the same font */
    lv_obj_t *val = dp.cell[1].val, *unit = dp.cell[1].unit;
    for (int t = 0; t < 2; t++) {
        theme_set(t ? THEME_DARK : THEME_LIGHT);
        const lv_font_t *font = dp.cell[1].font;
        CHECK(shows(val, "145") && !hidden(unit) && same(lv_obj_get_style_text_color(val, 0), theme_colors()->fg));
        s_hr = "--";
        datapage_refresh(&dp);
        CHECK(shows(val, "--") && hidden(unit) && same(lv_obj_get_style_text_color(val, 0), theme_colors()->muted));
        CHECK(dp.cell[1].font == font);
        s_hr = "145";
        datapage_refresh(&dp);
        CHECK(shows(val, "145") && !hidden(unit) && same(lv_obj_get_style_text_color(val, 0), theme_colors()->fg));
    }

    /* the next point: its name follows, a long one stays on one line and is not laid out again at every refresh */
    lv_obj_t *name = dp.cell[3].name;
    CHECK(shows(name, "Prossimo punto"));
    s_point = "Fontana";
    datapage_refresh(&dp);
    CHECK(shows(name, "Fontana"));
    s_point = "Prossimo punto di ristoro con fontana e tettoia per la pioggia";
    datapage_refresh(&dp);
    lv_refr_now(d);
    CHECK(strstr(lv_label_get_text(name), "...") && !strncmp(lv_label_get_text(name), "Prossimo punto di", 17));
    CHECK(lv_obj_get_height(name) == lv_font_get_line_height(ui_font(&lv_font_montserrat_12)));
    lv_label_set_text(dp.cell[3].val, "kept");
    datapage_refresh(&dp);
    CHECK(shows(dp.cell[3].val, "kept"));
    s_point = "Bar";
    datapage_refresh(&dp);
    CHECK(shows(name, "Bar") && shows(dp.cell[3].val, "1.25"));

    /* the zone bars: one drawing for each, as large as its cell, followed at every refresh; no text of the page over it */
    static const page_cfg_t zones = { 1, 3, { { FIELD_HR_ZONE_BAR, 0, 0, GRID_2x1 }, { FIELD_STAT(STAT_HR, AGG_CUR), 0, 1, GRID_2x1 },
                                             { FIELD_PWR_ZONE_BAR, 0, 2, GRID_2x1 } } };
    datapage_build(&dp, lv_screen_active(), &zones, 0, 28, 240, 292);
    CHECK(s_bars == 2 && s_bar[0].field == FIELD_HR_ZONE_BAR && s_bar[1].field == FIELD_PWR_ZONE_BAR);
    for (int i = 0; i < 2; i++) {
        int c = 2 * i, before = s_bar[i].updates;
        CHECK(dp.cell[c].zones == s_bar[i].obj && lv_obj_get_parent(s_bar[i].obj) == dp.cell[c].box);
        CHECK(s_bar[i].w == dp.cell[c].w && s_bar[i].h == dp.cell[c].h && s_bar[i].w == 240);
        CHECK(!dp.cell[c].val && !dp.cell[c].name);
        datapage_refresh(&dp);
        CHECK(s_bar[i].updates == before + 1);
    }
    CHECK(!dp.cell[1].zones && shows(dp.cell[1].val, "145"));

    /* the graphs: the same, two rows each */
    static const page_cfg_t graphs[2] = { { 1, 2, { { FIELD_HR_GRAPH, 0, 0, GRID_2x2 }, { FIELD_PWR_GRAPH, 0, 2, GRID_2x3 } } },
                                          { 1, 1, { { FIELD_SPEED_GRAPH, 0, 0, GRID_2x2 } } } };
    for (int p = 0; p < 2; p++) {
        datapage_build(&dp, lv_screen_active(), &graphs[p], 0, 28, 240, 292);
        CHECK(s_graphs == (p ? 3 : 2));
        for (int c = 0; c < dp.nwidgets; c++) {
            int i = 2 * p + c, was = s_graph[i].updates;
            CHECK(dp.cell[c].graph == s_graph[i].obj && s_graph[i].field == graphs[p].w[c].field && !dp.cell[c].val);
            CHECK(s_graph[i].w == 240 && s_graph[i].h == dp.cell[c].h && lv_obj_get_parent(s_graph[i].obj) == dp.cell[c].box);
            datapage_refresh(&dp);
            CHECK(s_graph[i].updates == was + 1);
        }
    }

    /* the next turn: known to the page, followed at every refresh */
    CHECK(!datapage_has_turn(&dp));
    static const page_cfg_t turn = { 1, 1, { { FIELD_NEXT_TURN, 0, 0, GRID_2x2 } } };
    datapage_build(&dp, lv_screen_active(), &turn, 0, 28, 240, 292);
    CHECK(datapage_has_turn(&dp) && dp.cell[0].turn && !dp.cell[0].val && !dp.cell[0].name);
    CHECK(!s_alone);   /* only the editor draws once */
    int before = s_turns;
    datapage_refresh(&dp);
    CHECK(s_turns == before + 1);
    datapage_set_edit(&dp, true);
    datapage_build(&dp, lv_screen_active(), &turn, 0, 0, 240, 248);
    CHECK(s_alone);
    datapage_delete(&dp);
    CHECK(!datapage_has_turn(&dp));

    /* examples: only in the editor, only where data is missing, in the colour of a value */
    static const page_cfg_t two = { 1, 2, { { FIELD_STAT(STAT_HR, AGG_CUR), 0, 0, GRID_1x1 }, { FIELD_TIME_OF_DAY, 1, 0, GRID_1x1 } } };
    for (int edit = 0; edit < 2; edit++) {
        datapage_set_edit(&dp, edit);
        s_hr = "--";
        datapage_build(&dp, lv_screen_active(), &two, 0, 0, 240, 248);
        CHECK(shows(dp.cell[0].val, edit ? "133" : "--") && hidden(dp.cell[0].unit) == !edit && shows(dp.cell[1].val, "14:31"));
        CHECK(same(lv_obj_get_style_text_color(dp.cell[0].val, 0), edit ? theme_colors()->fg : theme_colors()->muted));
        s_hr = "145";
        datapage_refresh(&dp);
        CHECK(shows(dp.cell[0].val, "145"));
        static const field_id_t k_drawn[] = { FIELD_HR_ZONE_BAR, FIELD_HR_GRAPH, FIELD_CLIMB_PROFILE, FIELD_ROUTE_PROFILE };
        for (int i = 0; i < 4; i++) {
            page_cfg_t one = { 1, 1, { { k_drawn[i], 0, 0, i ? GRID_2x2 : GRID_2x1 } } };
            s_edit = !edit;
            datapage_build(&dp, lv_screen_active(), &one, 0, 0, 240, 248);
            CHECK(s_edit == edit);
        }
        static const page_cfg_t map = { 1, 1, { { FIELD_MAP, 0, 0, GRID_2x3 } } };
        datapage_build(&dp, lv_screen_active(), &map, 0, 0, 240, 248);
        lv_refr_now(d);
        CHECK(lv_obj_check_type(lv_obj_get_child(dp.cell[0].box, 0), &lv_label_class) == !edit);   /* the name in a ride, under the map */
        datapage_delete(&dp);
    }

    if (!s_bad) printf("test_datapage: ok\n");
    return s_bad != 0;
}
