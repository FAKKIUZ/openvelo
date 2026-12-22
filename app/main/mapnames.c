/* Street names on the map, see mapnames.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "mapnames.h"

#define NAMES     64      /* candidate names per frame */
#define ARROW_CLEAR_PX 10  /* radius around the screen centre (position arrow) that names never cover */
#define NAME_LEN  32
#define TEXT_W    200
#define TEXT_H    16
#define GAP       18      /* minimum distance between two labels, px */

typedef struct {
    char text[NAME_LEN];
    float x0, y0, x1, y1, len;   /* longest nearly straight stretch on screen */
} name_t;

#define PLACES    24      /* candidate place names per frame */

typedef struct {
    char text[NAME_LEN];
    float x, y;
    uint8_t rank;
} place_t;

static place_t s_places[PLACES];
static int s_np;
static int16_t s_box[PLACES][4];   /* left, top, right, bottom of the place names drawn */
static int s_nb;
static name_t s_names[NAMES];
static int s_n, s_w, s_h;
static char s_cur[NAME_LEN];                 /* name of the way being collected, "" = none */
static bool s_have_prev, s_have_run;
static float s_px, s_py, s_ax, s_ay, s_bx, s_by;
static uint8_t s_text[TEXT_W * TEXT_H];   /* alpha of the label being drawn */

#include "mapfold.inc"

void mapnames_reset(int w, int h)
{
    s_w = w;
    s_h = h;
    s_n = 0;
    s_np = 0;
    s_cur[0] = 0;
}

void mapnames_place(float x, float y, const char *name, int rank)
{
    if (x < 0 || y < 0 || x >= s_w || y >= s_h) return;
    place_t p = { .x = x, .y = y, .rank = (uint8_t)rank };
    mapnames_fold(p.text, name, sizeof p.text);
    if (!p.text[0]) return;
    if (rank < MAPNAMES_SMALL)
        for (char *c = p.text; *c; c++)
            if (*c >= 'a' && *c <= 'z') *c -= 'a' - 'A';
    int worst = 0;
    for (int i = 0; i < s_np; i++) {
        /* the same place from two maps that overlap */
        if (!strcmp(s_places[i].text, p.text) && fabsf(s_places[i].x - x) < 8 && fabsf(s_places[i].y - y) < 8) return;
        if (s_places[i].rank > s_places[worst].rank) worst = i;
    }
    if (s_np < PLACES) s_places[s_np++] = p;
    else if (s_places[worst].rank > p.rank) s_places[worst] = p;
}

/* Streets are split into many ways at junctions: join the new stretch to the
 * stored one when they touch (or overlap by an end) and stay in line. */
static bool join(name_t *n, float ax, float ay, float bx, float by)
{
    const float p[4][2] = { { n->x0, n->y0 }, { n->x1, n->y1 }, { ax, ay }, { bx, by } };
    for (int i = 0; i < 2; i++) {
        for (int j = 2; j < 4; j++) {
            if (hypotf(p[i][0] - p[j][0], p[i][1] - p[j][1]) > 3) continue;
            const float *a = p[1 - i], *c = p[5 - j];        /* the two far ends */
            float len = hypotf(c[0] - a[0], c[1] - a[1]);
            if (len <= n->len) continue;
            if (fabsf((c[0] - a[0]) * (p[i][1] - a[1]) - (c[1] - a[1]) * (p[i][0] - a[0])) / len > 4) continue;
            float x0 = a[0], y0 = a[1], x1 = c[0], y1 = c[1];
            n->x0 = x0; n->y0 = y0; n->x1 = x1; n->y1 = y1;
            n->len = len;
            return true;
        }
    }
    return false;
}

static void end_run(void)
{
    if (s_cur[0] && s_have_run) {
        /* a slot is taken only by a name that is actually on screen */
        int i = 0;
        while (i < s_n && strcmp(s_names[i].text, s_cur) != 0) i++;
        if (i == NAMES) { s_have_run = false; return; }
        name_t *n = &s_names[i];
        if (i == s_n) {
            s_n++;
            *n = (name_t){ 0 };
            strcpy(n->text, s_cur);
        }
        float len = hypotf(s_bx - s_ax, s_by - s_ay);
        if ((n->len == 0 || !join(n, s_ax, s_ay, s_bx, s_by)) && len > n->len) {
            n->x0 = s_ax; n->y0 = s_ay; n->x1 = s_bx; n->y1 = s_by;
            n->len = len;
        }
    }
    s_have_run = false;
}

void mapnames_begin(const char *name)
{
    end_run();
    s_cur[0] = 0;
    s_have_prev = false;
    if (name) mapnames_fold(s_cur, name, sizeof s_cur);
}

/* Liang-Barsky clip of a segment to the screen. */
static bool clip(float *x0, float *y0, float *x1, float *y1)
{
    float dx = *x1 - *x0, dy = *y1 - *y0, t0 = 0, t1 = 1;
    const float p[4] = { -dx, dx, -dy, dy };
    const float q[4] = { *x0, s_w - 1 - *x0, *y0, s_h - 1 - *y0 };
    for (int i = 0; i < 4; i++) {
        if (p[i] == 0) { if (q[i] < 0) return false; continue; }
        float t = q[i] / p[i];
        if (p[i] < 0) { if (t > t0) t0 = t; } else if (t < t1) t1 = t;
    }
    if (t0 > t1) return false;
    float ax = *x0, ay = *y0;
    *x0 = ax + t0 * dx; *y0 = ay + t0 * dy;
    *x1 = ax + t1 * dx; *y1 = ay + t1 * dy;
    return true;
}

void mapnames_point(float x, float y)
{
    if (!s_cur[0]) return;
    float x0 = s_px, y0 = s_py, x1 = x, y1 = y;
    bool have = s_have_prev;
    s_px = x;
    s_py = y;
    s_have_prev = true;
    if (!have || !clip(&x0, &y0, &x1, &y1)) return;
    if (s_have_run) {
        /* extend the run while the previous end stays within 3 px of the new chord */
        float cx = x1 - s_ax, cy = y1 - s_ay, c = hypotf(cx, cy);
        if (hypotf(x0 - s_bx, y0 - s_by) < 1.5f && c > 0 &&
            fabsf((s_bx - s_ax) * cy - (s_by - s_ay) * cx) / c <= 3) {
            s_bx = x1;
            s_by = y1;
            return;
        }
        end_run();
    }
    s_ax = x0; s_ay = y0; s_bx = x1; s_by = y1;
    s_have_run = true;
}

/* Renders `text` into s_text, returns its width. Too wide: 0 (not drawn), or with `cut` the letters up to the edge. */
static int render_text(const char *text, bool cut)
{
    const lv_font_t *font = &lv_font_montserrat_12;
    static uint8_t glyph[32 * 24];
    memset(s_text, 0, sizeof s_text);
    int pen = 0;
    for (const char *c = text; *c; c++) {
        lv_font_glyph_dsc_t g;
        if (!lv_font_get_glyph_dsc(font, &g, (uint8_t)*c, (uint8_t)c[1])) continue;
        if (pen + g.adv_w > TEXT_W) return cut ? pen : 0;
        uint32_t stride = lv_draw_buf_width_to_stride(g.box_w, LV_COLOR_FORMAT_A8);
        lv_draw_buf_t db;
        if (g.box_w && g.box_h && stride * g.box_h <= sizeof glyph &&
            lv_draw_buf_init(&db, g.box_w, g.box_h, LV_COLOR_FORMAT_A8, stride, glyph, sizeof glyph) == LV_RESULT_OK &&
            lv_font_get_glyph_bitmap(&g, &db)) {
            int top = font->line_height - font->base_line - g.box_h - g.ofs_y;
            for (int y = 0; y < g.box_h; y++) {
                for (int x = 0; x < g.box_w; x++) {
                    int tx = pen + g.ofs_x + x, ty = top + y;
                    if (tx >= 0 && tx < TEXT_W && ty >= 0 && ty < TEXT_H &&
                        glyph[y * stride + x] > s_text[ty * TEXT_W + tx])
                        s_text[ty * TEXT_W + tx] = glyph[y * stride + x];
                }
            }
        }
        pen += g.adv_w;
    }
    return pen;
}

static uint16_t blend(uint16_t under, uint16_t over, unsigned a)
{
    unsigned r = ((under >> 11) * (255 - a) + (over >> 11) * a) / 255;
    unsigned g = (((under >> 5) & 63) * (255 - a) + ((over >> 5) & 63) * a) / 255;
    unsigned b = ((under & 31) * (255 - a) + (over & 31) * a) / 255;
    return (uint16_t)(r << 11 | g << 5 | b);
}

/* One name as it is: a box (fill, 1 px edge) with the text in `ink`, top-left corner at (x, y). No fit check, nothing
 * skipped and nothing moved: it is printed on the map, also past the edge of the screen. It overwrites whatever is
 * there, route included (prio is not read, only written as `mark`); only the position arrow stays free. */
void mapnames_label(uint16_t *buf, uint8_t *prio, int x, int y, const char *text, uint16_t fill, uint16_t edge,
                    uint16_t ink, uint8_t mark)
{
    int w = render_text(text, true);
    if (!w) return;
    int bw = w + 6, bh = TEXT_H + 2;
    for (int yy = 0; yy < bh; yy++) {
        for (int xx = 0; xx < bw; xx++) {
            int px = x + xx, py = y + yy;
            if ((unsigned)px >= (unsigned)s_w || (unsigned)py >= (unsigned)s_h) continue;
            if (hypotf(px - s_w / 2.0f, py - s_h / 2.0f) < ARROW_CLEAR_PX) continue;
            bool rim = xx == 0 || yy == 0 || xx == bw - 1 || yy == bh - 1;
            buf[py * s_w + px] = rim ? edge : fill;
            prio[py * s_w + px] = mark;
        }
    }
    for (int ty = 0; ty < TEXT_H; ty++) {
        for (int tx = 0; tx < w; tx++) {
            unsigned a = s_text[ty * TEXT_W + tx];
            int px = x + 3 + tx, py = y + 1 + ty;
            if (a && (unsigned)px < (unsigned)s_w && (unsigned)py < (unsigned)s_h &&
                hypotf(px - s_w / 2.0f, py - s_h / 2.0f) >= ARROW_CLEAR_PX)
                buf[py * s_w + px] = blend(fill, ink, a);
        }
    }
}

static int by_length(const void *a, const void *b)
{
    float d = ((const name_t *)b)->len - ((const name_t *)a)->len;
    return d > 0 ? 1 : d < 0 ? -1 : 0;
}

/* Is any drawn place name closer than `gap` to the box (l, t, r, b)? */
static bool near_place(float l, float t, float r, float b, int gap)
{
    for (int i = 0; i < s_nb; i++)
        if (l < s_box[i][2] + gap && r > s_box[i][0] - gap && t < s_box[i][3] + gap && b > s_box[i][1] - gap) return true;
    return false;
}

/* Place names, best rank first; on the point, else just above or below it. A name that would cross a side edge is
 * moved inside it. The boxes they take go into s_box. */
static void draw_places(uint16_t *buf, const uint8_t *prio, uint8_t keep, uint16_t text, uint16_t halo)
{
    static const int8_t k_dy[] = { 0, -20, 20 };
    s_nb = 0;
    for (int rank = 0; rank < 5; rank++) {
        for (int i = 0; i < s_np; i++) {
            const place_t *p = &s_places[i];
            if (p->rank != rank) continue;
            int w = render_text(p->text, true);
            if (!w) continue;
            for (int t = 0; t < 3; t++) {
                int left = (int)lroundf(p->x - w / 2.0f), top = (int)lroundf(p->y) + k_dy[t] - TEXT_H / 2;
                if (left + w > s_w - 2) left = s_w - 2 - w;
                if (left < 2) left = 2;
                if (top < 2 || left + w > s_w - 2 || top + TEXT_H > s_h - 2) continue;
                if (left < 44 && top < 80) continue;                                      /* compass */
                float nx = fminf(fmaxf(s_w / 2.0f, left), left + w) - s_w / 2.0f;          /* position marker */
                float ny = fminf(fmaxf(s_h / 2.0f, top), top + TEXT_H) - s_h / 2.0f;
                if (hypotf(nx, ny) < ARROW_CLEAR_PX + 4) continue;
                if (near_place(left, top, left + w, top + TEXT_H, 4)) continue;
                bool free_spot = true;
                for (int y = top + 3; y < top + TEXT_H - 2 && free_spot; y += 3)
                    for (int x = left; x < left + w && free_spot; x += 3)
                        if (prio[y * s_w + x] >= keep) free_spot = false;
                if (!free_spot) continue;
                int16_t *box = s_box[s_nb++];
                box[0] = (int16_t)left; box[1] = (int16_t)top; box[2] = (int16_t)(left + w); box[3] = (int16_t)(top + TEXT_H);
                for (int pass = 0; pass < 2; pass++) {
                    for (int ty = -1; ty <= TEXT_H; ty++) {
                        for (int tx = -1; tx <= w; tx++) {
                            int x = left + tx, y = top + ty;
                            if (x < 0 || y < 0 || x >= s_w || y >= s_h || prio[y * s_w + x] >= keep) continue;
                            unsigned a = 0;
                            for (int yy = ty - !pass; yy <= ty + !pass; yy++)
                                for (int xx = tx - !pass; xx <= tx + !pass; xx++)
                                    if (xx >= 0 && xx < w && yy >= 0 && yy < TEXT_H && s_text[yy * TEXT_W + xx] > a)
                                        a = s_text[yy * TEXT_W + xx];
                            if (a) buf[y * s_w + x] = blend(buf[y * s_w + x], pass ? text : halo, a);
                        }
                    }
                }
                break;
            }
        }
    }
}

void mapnames_draw(uint16_t *buf, const uint8_t *prio, uint8_t keep, uint16_t text, uint16_t halo)
{
    end_run();
    s_cur[0] = 0;
    qsort(s_names, (size_t)s_n, sizeof s_names[0], by_length);
    static float used[NAMES * 5][2];     /* five points along each placed label; too big for the task stack */
    int n_used = 0;
    draw_places(buf, prio, keep, text, halo);
    for (int i = 0; i < s_n; i++) {
        const name_t *n = &s_names[i];
        int w = render_text(n->text, false);
        if (!w || n->len < w * 0.75f) continue;   /* may overhang its stretch a little */
        float ux = (n->x1 - n->x0) / n->len, uy = (n->y1 - n->y0) / n->len;
        if (ux < 0 || (ux == 0 && uy > 0)) { ux = -ux; uy = -uy; }   /* never upside down */
        float cx = (n->x0 + n->x1) / 2, cy = (n->y0 + n->y1) / 2;
        float pt[5][2];
        bool free_spot = true;
        for (int k = 0; k < 5 && free_spot; k++) {
            float off = (k - 2) * w / 4.0f;
            pt[k][0] = cx + ux * off;
            pt[k][1] = cy + uy * off;
            int x = (int)pt[k][0], y = (int)pt[k][1];
            if (x < 2 || y < 2 || x >= s_w - 2 || y >= s_h - 2) free_spot = false;
            else if (prio[y * s_w + x] >= keep) free_spot = false;
            if (hypotf(pt[k][0] - s_w / 2.0f, pt[k][1] - s_h / 2.0f) < 18) free_spot = false;
            if (pt[k][0] < 44 && pt[k][1] < 80) free_spot = false;                     /* compass, high or low */
            for (int u = 0; u < n_used && free_spot; u++) {
                if (hypotf(pt[k][0] - used[u][0], pt[k][1] - used[u][1]) < GAP) free_spot = false;
            }
        }
        for (float off = -w / 2.0f; off <= w / 2.0f && free_spot; off += 4) {   /* a place name can sit between two points */
            float x = cx + ux * off, y = cy + uy * off;
            if (near_place(x, y, x, y, TEXT_H / 2)) free_spot = false;
        }
        if (!free_spot) continue;
        memcpy(&used[n_used], pt, sizeof pt);
        n_used += 5;
        /* inverse mapping of the rotated box; first pass = halo (alpha spread by 1 px), second = text */
        int rx = (int)(fabsf(ux) * w / 2 + fabsf(uy) * TEXT_H / 2) + 2;
        int ry = (int)(fabsf(uy) * w / 2 + fabsf(ux) * TEXT_H / 2) + 2;
        for (int pass = 0; pass < 2; pass++) {
            for (int y = (int)cy - ry; y <= (int)cy + ry; y++) {
                if (y < 0 || y >= s_h) continue;
                for (int x = (int)cx - rx; x <= (int)cx + rx; x++) {
                    if (x < 0 || x >= s_w || prio[y * s_w + x] >= keep) continue;
                    float dx = x - cx, dy = y - cy;
                    int tx = (int)lroundf(dx * ux + dy * uy + w / 2.0f);
                    int ty = (int)lroundf(-dx * uy + dy * ux + TEXT_H / 2.0f);
                    unsigned a = 0;
                    for (int ny = ty - !pass; ny <= ty + !pass; ny++) {
                        for (int nx = tx - !pass; nx <= tx + !pass; nx++) {
                            if (nx >= 0 && nx < w && ny >= 0 && ny < TEXT_H && s_text[ny * TEXT_W + nx] > a)
                                a = s_text[ny * TEXT_W + nx];
                        }
                    }
                    if (a) buf[y * s_w + x] = blend(buf[y * s_w + x], pass ? text : halo, a);
                }
            }
        }
    }
}
