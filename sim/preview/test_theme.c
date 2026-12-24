/* SPDX-License-Identifier: GPL-3.0-or-later
 * Sunrise/sunset choice against almanac times (tolerance 6 minutes) and palette contrast. */
#include <math.h>
#include <stdio.h>
#include "ov_theme.h"

#define DEC07 1796601600LL       /* 2026-12-07 00:00 UTC */
#define JUN21 1782000000LL       /* 2026-06-21 00:00 UTC */
static int fails;
#define OK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); fails++; } } while (0)

static int night(double lat, double lon, long long t) { return ov_sun_elevation(lat, lon, t) < -0.833; }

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

static void crossing(double lat, double lon, long long t, int before_night)
{
    OK(night(lat, lon, t - 360) == before_night);
    OK(night(lat, lon, t + 360) == !before_night);
}

int main(void)
{
    /* Milan: 21 June rise 03:35, set 19:15 UTC; 7 December rise 06:48, set 15:41 UTC */
    crossing(45.464, 9.19, JUN21 + 3 * 3600 + 35 * 60, 1);
    crossing(45.464, 9.19, JUN21 + 19 * 3600 + 15 * 60, 0);
    crossing(45.464, 9.19, DEC07 + 6 * 3600 + 48 * 60, 1);
    crossing(45.464, 9.19, DEC07 + 15 * 3600 + 41 * 60, 0);
    for (int h = 0; h < 24; h++) {           /* polar day and polar night */
        OK(!night(78.2, 15.6, JUN21 + h * 3600));
        OK(night(78.2, 15.6, DEC07 + h * 3600));
    }
    OK(!ov_theme_is_night(OV_THEME_DAY, true, true, -30));
    OK(ov_theme_is_night(OV_THEME_NIGHT, false, true, 30));
    OK(ov_theme_is_night(OV_THEME_AUTO, true, false, 30));      /* unknown: keep */
    OK(!ov_theme_is_night(OV_THEME_AUTO, false, true, -0.9));   /* dead band */
    OK(ov_theme_is_night(OV_THEME_AUTO, true, true, -0.9));

    const ov_palette_t *p[2] = { &ov_palette_day, &ov_palette_night };
    for (int i = 0; i < 2; i++) {
        const uint32_t fg[] = { p[i]->text, p[i]->muted, p[i]->speed, p[i]->sensor, p[i]->warn };
        for (int k = 0; k < 5; k++) {
            OK(contrast(fg[k], p[i]->bg) >= 4.5);
            OK(contrast(fg[k], p[i]->surface) >= 4.5);
        }
        OK(contrast(p[i]->nav, p[i]->bg) >= 3.0);        /* only icons and the route line, never text */
        OK(contrast(p[i]->nav, p[i]->surface) >= 3.0);
        OK(contrast(p[i]->on_accent, p[i]->speed) >= 4.5);
    }
    /* climb profile: five bands, each colour distinct from its neighbour and visible on the page background */
    OK(ov_grade_band(-0.05) == 0 && ov_grade_band(0.029) == 0 && ov_grade_band(0.03) == 1 && ov_grade_band(0.059) == 1);
    OK(ov_grade_band(0.06) == 2 && ov_grade_band(0.089) == 2 && ov_grade_band(0.09) == 3 && ov_grade_band(0.119) == 3);
    OK(ov_grade_band(0.12) == 4 && ov_grade_band(0.5) == 4);
    for (int i = 0; i < 2; i++) {
        for (int k = 0; k < 5; k++) OK(contrast(p[i]->grade[k], p[i]->bg) >= 2.0);
        for (int k = 1; k < 5; k++) OK(p[i]->grade[k] != p[i]->grade[k - 1]);
    }
    if (!fails) puts("PASS: sun times, theme choice, palette contrast (text 4.5:1, icons 3:1)");
    return fails != 0;
}
