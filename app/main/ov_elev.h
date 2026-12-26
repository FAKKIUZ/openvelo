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
