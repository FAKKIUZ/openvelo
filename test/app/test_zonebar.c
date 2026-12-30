/* The zone bar of a data page: where the mark goes, the colours, a sensor that is missing. Uses the simulator objects.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <string.h>
#include "health.h"
#include "l10n.h"
#include "ov_zonebar.h"
#include "stats.h"
#include "theme.h"
#include "ui_fonts.h"

static int s_bad;
#define CHECK(c) do { if (!(c)) { s_bad++; printf("line %d: %s\n", __LINE__, #c); } } while (0)

/* a rider with a highest heart rate of 200 and an FTP of 200 */
static int s_bpm = -1, s_watts = -1;
static bool s_ftp = true;
int health_hr_zone_low(int z) { return 90 + 10 * z + 10 * (z - 1); }                         /* 100 120 140 160 180 */
int health_pwr_zone_low(int z) { static const int k[] = { 0, 110, 150, 180, 210, 240, 300 }; return k[z - 1]; }
static int zone(int n, int (*low)(int), int v) { int z = 0; for (int i = 1; i <= n; i++) if (v >= low(i)) z = i; return z; }
int health_hr_zone_current(void) { return s_bpm < 0 ? -1 : zone(HR_ZONES, health_hr_zone_low, s_bpm); }
int health_pwr_zone_current(void) { return s_watts < 0 || !s_ftp ? -1 : zone(PWR_ZONES, health_pwr_zone_low, s_watts); }
void stats_get(stat_id_t id, stat_values_t *v) { memset(v, 0, sizeof *v); v->cur = id == STAT_HR ? s_bpm : s_watts; }
const char *field_name(field_id_t id) { return id == FIELD_HR_ZONE_BAR ? "Barra zone FC" : "Barra zone potenza"; }
const char *field_unit(field_id_t id) { return id == FIELD_HR_ZONE_BAR ? "bpm" : "W"; }
void field_value(field_id_t id, char *buf, size_t n)
{
    bool bar = id == FIELD_HR_ZONE_BAR || id == FIELD_PWR_ZONE_BAR, hr = id == FIELD_HR_ZONE_BAR || id == FIELD_STAT(STAT_HR, AGG_CUR);
    int v = bar ? (hr ? health_hr_zone_current() : health_pwr_zone_current()) : hr ? s_bpm : s_watts;
    if (v < 0) snprintf(buf, n, "--");
    else snprintf(buf, n, bar ? "Z%d" : "%d", v);
}

void field_example(field_id_t id, char *buf, size_t n) { snprintf(buf, n, "%s", id == FIELD_HR_ZONE_BAR || id == FIELD_PWR_ZONE_BAR ? "Z3" : "145"); }

static uint16_t s_fb[320][240];
static uint8_t s_px[240 * 320 * 2];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++) memcpy(&s_fb[y][a->x1], px + 2 * w * (y - a->y1), 2 * w);
    lv_display_flush_ready(d);
}

static int has(lv_color_t c, int x0, int x1)   /* pixels of this colour in columns x0..x1 of the bar */
{
    int n = 0;
    for (int y = 23; y < 54; y++) for (int x = x0; x <= x1; x++) n += s_fb[y][x] == lv_color_to_u16(c);
    return n;
}

static lv_obj_t *kid(lv_obj_t *o, int i) { return lv_obj_get_child(o, i); }   /* name, unit, zone, value, bar */
static bool shows(lv_obj_t *l, const char *t) { return !strcmp(lv_label_get_text(l), t); }

int main(void)
{
    /* the middle of a zone is the middle of its part; the ends stay on the bar */
    CHECK(ov_zonebar_at(5, health_hr_zone_low, 60) == 0 && ov_zonebar_at(5, health_hr_zone_low, 100) == 0);
    CHECK(ov_zonebar_at(5, health_hr_zone_low, 130) == 300 && ov_zonebar_at(5, health_hr_zone_low, 140) == 400);
    CHECK(ov_zonebar_at(5, health_hr_zone_low, 190) == 900 && ov_zonebar_at(5, health_hr_zone_low, 200) == 1000);
    CHECK(ov_zonebar_at(5, health_hr_zone_low, 240) == 1000);
    CHECK(ov_zonebar_at(7, health_pwr_zone_low, 0) == 0 && ov_zonebar_at(7, health_pwr_zone_low, 2000) == 1000);
    for (int v = 1; v < 400; v++) CHECK(ov_zonebar_at(7, health_pwr_zone_low, v) >= ov_zonebar_at(7, health_pwr_zone_low, v - 1));

    lv_init();
    ui_fonts_init();
    lv_display_t *d = lv_display_create(240, 320);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, s_px, NULL, sizeof s_px, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);
    l10n_set(LANG_IT);
    static const int k_h[] = { 58, 49 };   /* a ride, the editor */
    for (int run = 0; run < 8; run++) {
        bool hr = run & 1;
        int h = k_h[run >> 1 & 1], n = hr ? HR_ZONES : PWR_ZONES;
        theme_init(run & 4 ? THEME_DARK : THEME_LIGHT);
        lv_obj_set_style_bg_color(lv_screen_active(), theme_colors()->bg, 0);
        s_bpm = s_watts = -1;
        s_ftp = true;
        lv_obj_t *o = ov_zonebar_create(lv_screen_active(), hr ? FIELD_HR_ZONE_BAR : FIELD_PWR_ZONE_BAR, 240, h, false);
        lv_obj_t *bar = kid(o, 4);
        lv_refr_now(d);
        int x0 = lv_obj_get_x(bar), x1 = x0 + lv_obj_get_width(bar) - 1;
        CHECK(shows(kid(o, 2), "--") && shows(kid(o, 3), "--") && shows(kid(o, 1), ""));
        for (int z = 1; z <= n; z++) CHECK(!has(theme_zone(z), x0, x1));   /* no sensor: no colour, no mark */
        CHECK(!has(theme_colors()->fg, x0, x1) && has(theme_colors()->line, x0, x1) > 500);

        for (int z = 1; z <= n; z++) {   /* each zone in turn: only its own part is full, with the mark on it */
            s_bpm = health_hr_zone_low(hr ? z : 1) + 10;
            s_watts = health_pwr_zone_low(z) + 15;
            ov_zonebar_update(o);
            lv_refr_now(d);
            int w = x1 - x0 + 1, a = x0 + w * (z - 1) / n, b = x0 + w * z / n;
            CHECK(has(theme_zone(z), a - 2, b + 2) > 60 && has(theme_zone(z), a - 2, b + 2) == has(theme_zone(z), x0, x1));
            for (int k = 1; k <= n; k++) if (k != z) CHECK(!has(theme_zone(k), x0, x1));
            CHECK(has(theme_colors()->fg, a - 2, b + 2) == 3 * 22 && has(theme_colors()->fg, x0, x1) == 3 * 22);
            char t[8];
            snprintf(t, sizeof t, "Z%d", z);
            CHECK(shows(kid(o, 2), t) && shows(kid(o, 1), hr ? "bpm" : "W"));
        }
        s_bpm = 250;   /* the longest texts: clear of the bar, inside the cell */
        s_watts = 2000;
        ov_zonebar_update(o);
        lv_refr_now(d);
        CHECK(lv_obj_get_x(kid(o, 2)) + lv_obj_get_width(kid(o, 2)) < x0 && lv_obj_get_x(kid(o, 3)) > x1);
        CHECK(has(theme_colors()->fg, x0, x1) == 3 * 22);
        for (int i = 0; i < 5; i++) CHECK(lv_obj_get_y(kid(o, i)) >= 0 && lv_obj_get_y(kid(o, i)) + lv_obj_get_height(kid(o, i)) <= h);

        theme_set(run & 4 ? THEME_LIGHT : THEME_DARK);   /* drawn again with the other colours */
        ov_zonebar_update(o);
        lv_refr_now(d);
        CHECK(has(theme_zone(n), x0, x1) > 60);

        s_ftp = false;   /* no FTP: the power without a zone */
        ov_zonebar_update(o);
        CHECK(shows(kid(o, 2), hr ? "Z5" : "--") && shows(kid(o, 3), hr ? "250" : "2000"));
        lv_obj_delete(o);

        s_bpm = s_watts = -1;   /* the editor: an example without data, the mark in the middle of zone 3, then the real value */
        s_ftp = true;
        o = ov_zonebar_create(lv_screen_active(), hr ? FIELD_HR_ZONE_BAR : FIELD_PWR_ZONE_BAR, 240, h, true);
        lv_refr_now(d);
        int a = x0 + (x1 - x0 + 1) * 2 / n, b = x0 + (x1 - x0 + 1) * 3 / n;
        CHECK(shows(kid(o, 2), "Z3") && shows(kid(o, 3), "145") && shows(kid(o, 1), hr ? "bpm" : "W"));
        CHECK(has(theme_zone(3), x0, x1) > 60 && has(theme_colors()->fg, a, b) == 3 * 22);
        s_bpm = health_hr_zone_low(1);
        s_watts = health_pwr_zone_low(2);
        ov_zonebar_update(o);
        CHECK(shows(kid(o, 2), hr ? "Z1" : "Z2"));
        if (!hr) {                       /* no FTP: the real power stays, without a zone, as in a ride */
            s_ftp = false;
            ov_zonebar_update(o);
            CHECK(shows(kid(o, 2), "--") && shows(kid(o, 3), "110"));
        }
        lv_obj_delete(o);
    }
    if (!s_bad) printf("test_zonebar: ok\n");
    return s_bad != 0;
}
