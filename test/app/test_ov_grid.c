/* Host test of app/main/ov_grid.c: the 2x5 grid of a data page. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ov_grid.h"

static grid_page_t page_of(int model)
{
    grid_page_t p = { .enabled = 1 };
    assert(grid_model_apply(model, &p, NULL, 0, 90, 91));
    return p;
}

static int model_named(const char *n)
{
    for (int i = 0; i < grid_model_count(); i++) if (!strcmp(grid_model_name(i), n)) return i;
    assert(!"model not found");
    return -1;
}

int main(void)
{
    /* formats: sizes and names; every one fits the grid */
    static const int cols[] = { 1, 2, 1, 2, 2, 2, 2 }, rows[] = { 1, 1, 2, 2, 3, 4, 5 };
    for (int f = 0; f < GRID_FMT_COUNT; f++) {
        assert(grid_fmt_cols(f) == cols[f] && grid_fmt_rows(f) == rows[f]);
        assert(grid_fmt_cols(f) <= GRID_COLS && grid_fmt_rows(f) <= GRID_ROWS);
    }
    assert(!strcmp(grid_fmt_name(GRID_2x3), "2x3") && GRID_FMT_COUNT <= 8);   /* a mask is one byte */

    /* every model is valid and says how many widgets it has; the kinds land on their fields */
    for (int m = 0; m < grid_model_count(); m++) {
        grid_page_t p = page_of(m);
        assert(grid_valid(&p) && p.n == grid_model_widgets(m) && p.enabled == 1);
    }
    grid_page_t salita = page_of(model_named("Salita"));
    assert(salita.w[4].field == 91 && salita.w[4].fmt == GRID_2x3 && salita.w[0].field == 0);
    grid_page_t mappa = page_of(model_named("Mappa + 4"));
    assert(mappa.w[0].field == 90 && mappa.w[0].fmt == GRID_2x3);
    /* the chooser shows them three in a row; the first one is the empty page */
    assert(grid_model_count() == 9 && !strcmp(grid_model_name(0), "Vuota") && grid_model_widgets(0) == 0);
    uint8_t vals[3] = { 5, 6, 7 };
    grid_page_t tre = { .enabled = 0 };
    assert(grid_model_apply(model_named("Tre blocchi"), &tre, vals, 3, 0, 0) && tre.w[2].field == 7 && tre.enabled == 0);
    assert(tre.n == 3 && tre.w[0].fmt == GRID_2x3 && tre.w[1].fmt == GRID_2x1 && tre.w[2].fmt == GRID_2x1);   /* a big one over two rows */
    assert(!grid_model_apply(-1, &tre, NULL, 0, 0, 0) && !grid_model_apply(grid_model_count(), &tre, NULL, 0, 0, 0));

    /* validity: out of the grid, overlap, too many widgets */
    grid_page_t b = { 0 };
    b.n = 1; b.w[0] = (grid_widget_t){ 1, 1, 0, GRID_2x1 };
    assert(!grid_valid(&b));   /* 2 wide at column 1 */
    b.w[0] = (grid_widget_t){ 1, 0, 4, GRID_1x2 };
    assert(!grid_valid(&b));   /* 2 high at row 4 */
    b.n = 2; b.w[0] = (grid_widget_t){ 1, 0, 0, GRID_2x2 }; b.w[1] = (grid_widget_t){ 2, 1, 1, GRID_1x1 };
    assert(!grid_valid(&b));   /* overlap */
    b.w[1].row = 2;
    assert(grid_valid(&b));
    b.w[1].fmt = GRID_FMT_COUNT;
    assert(!grid_valid(&b));
    b.w[1].fmt = GRID_1x1; b.enabled = 2;
    assert(!grid_valid(&b));
    b.enabled = 0; b.n = GRID_MAX_WIDGETS + 1;
    assert(!grid_valid(&b));

    /* what is where; what fits */
    grid_page_t g = page_of(model_named("Grande + coppie"));   /* 2x2 over six 1x1 */
    assert(grid_widget_at(&g, 1, 1) == 0 && grid_widget_at(&g, 1, 2) == 2 && grid_widget_at(&g, 2, 0) == -1);
    assert(grid_widget_at(&g, 0, 5) == -1 && grid_widget_at(&g, -1, 0) == -1);
    grid_page_t two = { .enabled = 1 };
    assert(grid_add(&two, 1, 0, 0, GRID_ALL, GRID_1x1) == 0);
    assert(grid_fit_mask(&two, -1, 1, 0) == (GRID_BIT(GRID_1x1) | GRID_BIT(GRID_1x2)));   /* only the right column */
    assert(grid_fit_mask(&two, 0, 0, 0) == GRID_ALL);                                    /* ignoring itself: all */
    assert(grid_fit_mask(&two, -1, 0, 0) == 0);                                          /* taken */

    /* add: the preferred format when it fits, else the largest allowed that fits; refused when nothing does */
    grid_page_t a = { .enabled = 1 };
    assert(grid_add(&a, 7, 0, 0, GRID_ALL, GRID_2x2) == 0 && a.w[0].fmt == GRID_2x2);
    assert(grid_add(&a, 8, 0, 2, GRID_BIT(GRID_2x3) | GRID_BIT(GRID_2x2) | GRID_BIT(GRID_2x1), GRID_2x5) == 1);
    assert(a.w[1].fmt == GRID_2x3);                         /* 2x5 does not fit: the largest left */
    assert(grid_add(&a, 9, 0, 0, GRID_ALL, GRID_1x1) == -1);   /* taken */
    assert(grid_add(&a, 9, 0, 3, GRID_BIT(GRID_2x5), GRID_2x5) == -1);   /* nothing allowed fits */
    assert(grid_valid(&a));
    grid_page_t full = { 0 };   /* ten 1x1 fill it, an eleventh has no place */
    for (int k = 0; k < GRID_MAX_WIDGETS; k++) assert(grid_add(&full, 1, k % 2, k / 2, GRID_ALL, GRID_1x1) == k);
    assert(grid_valid(&full) && grid_add(&full, 1, 0, 0, GRID_ALL, GRID_1x1) == -1);

    /* format, move, remove */
    grid_page_t c = { .enabled = 1, .n = 4, .w = { { 1, 0, 0, GRID_2x3 }, { 1, 0, 3, GRID_1x1 }, { 1, 1, 3, GRID_1x1 }, { 1, 0, 4, GRID_2x1 } } };
    assert(!grid_set_format(&c, 1, GRID_1x2));   /* the 2x1 below is in the way */
    assert(!grid_set_format(&c, 1, 99));
    grid_remove(&c, 3);
    assert(grid_set_format(&c, 1, GRID_1x2) && c.w[1].fmt == GRID_1x2 && grid_valid(&c));
    assert(!grid_move(&c, 1, 0, 0));   /* taken by the big one */
    assert(grid_move(&c, 1, 0, 3) && grid_valid(&c));
    assert(grid_move(&c, 2, 1, 4) && grid_widget_at(&c, 1, 4) == 2 && grid_valid(&c));
    grid_remove(&c, 0);
    assert(c.n == 2 && c.w[0].fmt == GRID_1x2);
    grid_remove(&c, 5);
    assert(c.n == 2);

    /* place: swap with the same format, else free cells; a wide one takes the whole row */
    grid_page_t s = { .enabled = 1, .n = 5, .w = { { 1, 0, 0, GRID_2x1 }, { 2, 0, 1, GRID_1x1 }, { 3, 1, 1, GRID_1x1 }, { 4, 0, 2, GRID_2x1 }, { 0, 0, 3, GRID_1x2 } } };
    assert(grid_places(&s, 0) == 0x030);              /* the other 2x1; not the 1x1s, not itself */
    assert(grid_places(&s, 1) == 0x288);              /* the other 1x1, the free cells of the right column */
    assert(grid_places(&s, 4) == 0x080);              /* a placeholder moves too: only across */
    grid_page_t s0 = s;
    assert(!grid_place(&s, 0, 0, 1) && !grid_place(&s, 0, 1, 3) && !grid_place(&s, 0, 0, 5) && !grid_place(&s, 9, 0, 0) && !grid_place(&s, -1, 0, 0));
    assert(grid_place(&s, 0, 1, 0) && !memcmp(&s, &s0, sizeof s));   /* its own place: nothing changes */
    assert(grid_place(&s, 0, 1, 2) && grid_valid(&s) && s.w[0].row == 2 && s.w[3].row == 0 && s.w[0].field == 1 && s.w[3].field == 4);
    assert(grid_place(&s, 1, 1, 4) && grid_valid(&s) && s.w[1].col == 1 && s.w[1].row == 4);
    assert(grid_places(&s, 9) == 0 && grid_places(&s, -1) == 0);
    grid_page_t sw = { .enabled = 1, .n = 2, .w = { { 1, 0, 0, GRID_2x2 }, { 2, 0, 3, GRID_2x2 } } };
    assert(grid_places(&sw, 0) == 0x3CC);   /* one row down over its own cells, or the other one */
    assert(grid_place(&sw, 0, 1, 1) && grid_valid(&sw) && sw.w[0].col == 0 && sw.w[0].row == 1);
    grid_page_t none = { .enabled = 1, .n = 2, .w = { { 1, 0, 0, GRID_2x3 }, { 2, 0, 3, GRID_2x2 } } };
    assert(grid_places(&none, 0) == 0 && grid_places(&none, 1) == 0);
    for (int k = 0; k < GRID_MAX_WIDGETS; k++) assert(grid_places(&full, k) == (0x3FF & ~(1 << k)));   /* a full page of equals */

    /* the format closest to the own one when the data changes */
    grid_page_t n = { .enabled = 1, .n = 2, .w = { { 1, 0, 0, GRID_2x3 }, { 1, 0, 3, GRID_2x2 } } };
    assert(grid_nearest_fmt(&n, 0, GRID_ALL) == GRID_2x3);                               /* own one allowed */
    assert(grid_nearest_fmt(&n, 0, GRID_BIT(GRID_2x2) | GRID_BIT(GRID_1x1)) == GRID_2x2);
    assert(grid_nearest_fmt(&n, 0, GRID_BIT(GRID_2x5)) == -1);                          /* does not fit */
    assert(grid_nearest_fmt(&n, 7, GRID_ALL) == -1);

    /* the next format: in order, round again, never one that does not fit */
    grid_page_t nx = { .enabled = 1, .n = 2, .w = { { 1, 0, 0, GRID_1x1 }, { 1, 0, 2, GRID_2x3 } } };
    assert(grid_next_fmt(&nx, 0, GRID_ALL) == GRID_2x1);
    assert(grid_next_fmt(&nx, 0, GRID_ALL & ~GRID_BIT(GRID_2x1)) == GRID_1x2);
    nx.w[0].fmt = GRID_2x2;
    assert(grid_next_fmt(&nx, 0, GRID_ALL) == GRID_1x1);                                  /* 2x3 and more hit the one below */
    assert(grid_next_fmt(&nx, 0, GRID_BIT(GRID_2x2) | GRID_BIT(GRID_2x3)) == -1);         /* no other */
    assert(grid_next_fmt(&nx, 2, GRID_ALL) == -1 && grid_next_fmt(&nx, -1, GRID_ALL) == -1);

    /* pixels: five rows of an area tile it exactly, whatever its size */
    for (int h = 250; h <= 292; h++) {
        grid_page_t t = page_of(model_named("Tutto piccolo"));
        int w = 240, covered = 0;
        for (int i = 0; i < t.n; i++) {
            int x, y, cw, ch;
            grid_rect(&t.w[i], w, h, &x, &y, &cw, &ch);
            assert(x >= 0 && y >= 0 && x + cw <= w && y + ch <= h && cw > 0 && ch > 0);
            covered += cw * ch;
            if (i + 2 < t.n) {   /* the cell below starts where this one ends */
                int x2, y2, cw2, ch2;
                grid_rect(&t.w[i + 2], w, h, &x2, &y2, &cw2, &ch2);
                assert(y2 == y + ch && x2 == x);
            }
        }
        assert(covered == w * h);
    }
    int x, y, cw, ch;
    grid_widget_t big = { 0, 0, 0, GRID_2x5 };
    grid_rect(&big, 240, 292, &x, &y, &cw, &ch);
    assert(x == 0 && y == 0 && cw == 240 && ch == 292);

    assert(grid_model_index("Salita") == model_named("Salita") && grid_model_index("Niente") == -1);
    printf("ov_grid ok\n");
    return 0;
}
