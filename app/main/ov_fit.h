/* Centre and zoom that fit a track in a picture. SPDX-License-Identifier: GPL-3.0-or-later
 * Pure C. Coordinates are Web Mercator pixels at zoom 20 (the x20/y20 of route_info_t). */
#pragma once
#include <stdint.h>

#define OV_FIT_MARGIN 12   /* free pixels around the track in a snapshot */
#define OV_FIT_ZMIN   8
#define OV_FIT_ZMAX   17

/* Highest zoom in [zmin, zmax] where the box x0..x1, y0..y1 fits a w x h picture with `margin` pixels free on every side
 * (the lowest if none does). The centre of the box comes back in *cx, *cy (zoom 20 pixels). */
static inline uint8_t ov_fit_view(int32_t x0, int32_t x1, int32_t y0, int32_t y1, int w, int h, int margin,
                                  uint8_t zmin, uint8_t zmax, double *cx, double *cy)
{
    if (x1 < x0) { int32_t t = x0; x0 = x1; x1 = t; }
    if (y1 < y0) { int32_t t = y0; y0 = y1; y1 = t; }
    if (zmax > 20) zmax = 20;
    if (zmin > zmax) zmin = zmax;
    int64_t aw = w - 2 * margin, ah = h - 2 * margin;
    if (aw < 1) aw = 1;
    if (ah < 1) ah = 1;
    int64_t sx = (int64_t)x1 - x0, sy = (int64_t)y1 - y0;
    uint8_t z = zmax;
    while (z > zmin) {
        int sh = 20 - z;
        int64_t px = (sx + (((int64_t)1 << sh) - 1)) >> sh, py = (sy + (((int64_t)1 << sh) - 1)) >> sh;   /* rounded up */
        if (px <= aw && py <= ah) break;
        z--;
    }
    *cx = ((double)x0 + (double)x1) / 2.0;
    *cy = ((double)y0 + (double)y1) / 2.0;
    return z;
}
