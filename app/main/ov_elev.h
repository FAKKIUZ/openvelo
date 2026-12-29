/* Elevation chart of a track: the points to equal steps of distance. SPDX-License-Identifier: GPL-3.0-or-later
 * Pure C. The arrays are those of route_info_t. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Elevation (cm) at the cols + 1 edges of cols columns between the first and the last point. ele[i] INT32_MIN = none:
 * the line goes straight between the known ones, and stays level before the first and after the last. A top between two
 * edges goes to the nearest one, so a sharp summit keeps its height. False without two known elevations or without
 * distance. */
static inline bool ov_elev_columns(const float *dist_m, const int32_t *ele, size_t n, int32_t *out, int cols)
{
    size_t known = 0, a = n;                      /* a: known point at or before the edge, n = none yet */
    for (size_t i = 0; i < n; i++) known += ele[i] != INT32_MIN;
    if (known < 2 || cols < 1 || !(dist_m[n - 1] > dist_m[0])) return false;
    size_t b = 0;                                 /* next known point after a, n = none left */
    while (ele[b] == INT32_MIN) b++;
    for (int c = 0; c <= cols; c++) {
        float at = dist_m[0] + (dist_m[n - 1] - dist_m[0]) * (float)c / (float)cols;
        while (b < n && dist_m[b] <= at) {
            a = b++;
            while (b < n && ele[b] == INT32_MIN) b++;
        }
        if (a == n) out[c] = ele[b];
        else if (b == n) out[c] = ele[a];
        else out[c] = ele[a] + (int32_t)((float)(ele[b] - ele[a]) * (at - dist_m[a]) / (dist_m[b] - dist_m[a]));
    }
    size_t before = n;                            /* the known point before i, n = none */
    for (size_t i = 0; i < n; i++) {
        if (ele[i] == INT32_MIN) continue;
        size_t next = i + 1;
        while (next < n && ele[next] == INT32_MIN) next++;
        if ((before == n || ele[i] >= ele[before]) && (next == n || ele[i] >= ele[next])) {
            int c = (int)((dist_m[i] - dist_m[0]) / (dist_m[n - 1] - dist_m[0]) * (float)cols + 0.5f);
            if (c > cols) c = cols;
            if (ele[i] > out[c]) out[c] = ele[i];
        }
        before = i;
    }
    return true;
}

#define OV_ELEV_PLAIN 0xFF     /* level or downhill */
#define OV_ELEV_RUN   4        /* a colour is at least this many columns wide */

static inline uint8_t ov_elev_band(const int32_t *ele, int a, int b, float col_m, int (*of)(double))
{
    double g = ((double)ele[b] - ele[a]) / 100 / ((b - a) * (double)col_m);
    return g < 0.02 ? OV_ELEV_PLAIN : (uint8_t)of(g);
}

/* Colour of each of the cols columns between the edges of ov_elev_columns(), left to right, col_m metres each: of(gradient)
 * where it climbs 2 % or more, else OV_ELEV_PLAIN. The gradient is taken over 200 m at least (over the whole chart if it is
 * shorter). A stretch too narrow to be read is joined to the one next to it that is most like it, and the two get the
 * colour of their average gradient. */
static inline void ov_elev_bands(const int32_t *ele, int cols, float col_m, uint8_t *band, int (*of)(double))
{
    int w = 2;
    while (w < cols && (float)(2 * w - 1) * col_m < 200) w++;
    for (int i = 0; i < cols; i++)
        band[i] = ov_elev_band(ele, i + 1 - w < 0 ? 0 : i + 1 - w, i + w > cols ? cols : i + w, col_m, of);
    for (;;) {
        int at = 0, len = OV_ELEV_RUN;                  /* the narrowest stretch */
        for (int i = 0, n; i < cols; i += n) {
            for (n = 1; i + n < cols && band[i + n] == band[i]; n++) { }
            if (n < len) { at = i; len = n; }
        }
        if (len == OV_ELEV_RUN || len == cols) return;
        int a = at, b = at + len, me = (int8_t)band[at];                                 /* OV_ELEV_PLAIN is -1 here */
        int left = a > 0 ? me - (int8_t)band[a - 1] : 1000, right = b < cols ? me - (int8_t)band[b] : 1000;
        if (left * left <= right * right) { uint8_t c = band[a - 1]; while (a > 0 && band[a - 1] == c) a--; }
        else { uint8_t c = band[b]; while (b < cols && band[b] == c) b++; }
        uint8_t to = ov_elev_band(ele, a, b, col_m, of);
        for (int i = a; i < b; i++) band[i] = to;
    }
}
