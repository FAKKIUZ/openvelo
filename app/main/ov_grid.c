/* openvelo: the grid of a data page, see ov_grid.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <string.h>
#include "ov_grid.h"

static const uint8_t k_cols[GRID_FMT_COUNT] = { 1, 2, 1, 2, 2, 2, 2 };
static const uint8_t k_rows[GRID_FMT_COUNT] = { 1, 1, 2, 2, 3, 4, 5 };
static const char *const k_name[GRID_FMT_COUNT] = { "1x1", "2x1", "1x2", "2x2", "2x3", "2x4", "2x5" };

int grid_fmt_cols(int fmt) { return fmt >= 0 && fmt < GRID_FMT_COUNT ? k_cols[fmt] : 0; }
int grid_fmt_rows(int fmt) { return fmt >= 0 && fmt < GRID_FMT_COUNT ? k_rows[fmt] : 0; }
const char *grid_fmt_name(int fmt) { return fmt >= 0 && fmt < GRID_FMT_COUNT ? k_name[fmt] : "?"; }

/* the cells of a format at (col,row), one bit each (row * 2 + col); 0 when it leaves the grid */
static uint16_t cells_of(int col, int row, int fmt)
{
    if (fmt < 0 || fmt >= GRID_FMT_COUNT || col < 0 || row < 0) return 0;
    if (col + k_cols[fmt] > GRID_COLS || row + k_rows[fmt] > GRID_ROWS) return 0;
    uint16_t m = 0;
    for (int r = 0; r < k_rows[fmt]; r++)
        for (int c = 0; c < k_cols[fmt]; c++) m |= (uint16_t)(1u << ((row + r) * GRID_COLS + col + c));
    return m;
}

static uint16_t taken(const grid_page_t *p, int skip)
{
    uint16_t m = 0;
    for (int i = 0; i < p->n; i++)
        if (i != skip) m |= cells_of(p->w[i].col, p->w[i].row, p->w[i].fmt);
    return m;
}

bool grid_valid(const grid_page_t *p)
{
    if (p->enabled > 1 || p->n > GRID_MAX_WIDGETS) return false;
    uint16_t m = 0;
    for (int i = 0; i < p->n; i++) {
        uint16_t c = cells_of(p->w[i].col, p->w[i].row, p->w[i].fmt);
        if (!c || (m & c)) return false;
        m |= c;
    }
    return true;
}

int grid_widget_at(const grid_page_t *p, int col, int row)
{
    if (col < 0 || col >= GRID_COLS || row < 0 || row >= GRID_ROWS) return -1;
    uint16_t bit = (uint16_t)(1u << (row * GRID_COLS + col));
    for (int i = 0; i < p->n; i++)
        if (cells_of(p->w[i].col, p->w[i].row, p->w[i].fmt) & bit) return i;
    return -1;
}

grid_mask_t grid_fit_mask(const grid_page_t *p, int skip, int col, int row)
{
    uint16_t t = taken(p, skip);
    grid_mask_t m = 0;
    for (int f = 0; f < GRID_FMT_COUNT; f++) {
        uint16_t c = cells_of(col, row, f);
        if (c && !(t & c)) m |= GRID_BIT(f);
    }
    return m;
}

static int area(int fmt) { return k_cols[fmt] * k_rows[fmt]; }

int grid_add(grid_page_t *p, uint8_t field, int col, int row, grid_mask_t allowed, int pref)
{
    if (p->n >= GRID_MAX_WIDGETS) return -1;
    grid_mask_t ok = grid_fit_mask(p, -1, col, row) & allowed;
    if (!ok) return -1;
    int fmt = -1;
    if (pref >= 0 && pref < GRID_FMT_COUNT && (ok & GRID_BIT(pref))) fmt = pref;
    else
        for (int f = 0; f < GRID_FMT_COUNT; f++)
            if ((ok & GRID_BIT(f)) && (fmt < 0 || area(f) > area(fmt))) fmt = f;
    p->w[p->n] = (grid_widget_t){ field, (uint8_t)col, (uint8_t)row, (uint8_t)fmt };
    return p->n++;
}

void grid_remove(grid_page_t *p, int idx)
{
    if (idx < 0 || idx >= p->n) return;
    for (int i = idx; i + 1 < p->n; i++) p->w[i] = p->w[i + 1];
    p->n--;
    memset(&p->w[p->n], 0, sizeof p->w[0]);   /* no stale bytes: pages are compared and stored whole */
}

bool grid_set_format(grid_page_t *p, int idx, int fmt)
{
    if (idx < 0 || idx >= p->n || fmt < 0 || fmt >= GRID_FMT_COUNT) return false;
    if (!(grid_fit_mask(p, idx, p->w[idx].col, p->w[idx].row) & GRID_BIT(fmt))) return false;
    p->w[idx].fmt = (uint8_t)fmt;
    return true;
}

bool grid_move(grid_page_t *p, int idx, int col, int row)
{
    if (idx < 0 || idx >= p->n) return false;
    if (!(grid_fit_mask(p, idx, col, row) & GRID_BIT(p->w[idx].fmt))) return false;
    p->w[idx].col = (uint8_t)col;
    p->w[idx].row = (uint8_t)row;
    return true;
}

bool grid_place(grid_page_t *p, int idx, int col, int row)
{
    if (idx < 0 || idx >= p->n) return false;
    grid_widget_t *g = &p->w[idx];
    int at = grid_widget_at(p, col, row);
    if (at < 0 || at == idx) return grid_move(p, idx, grid_fmt_cols(g->fmt) == GRID_COLS ? 0 : col, row);
    grid_widget_t *o = &p->w[at];
    if (o->fmt != g->fmt) return false;
    uint8_t c = g->col, r = g->row;
    g->col = o->col; g->row = o->row;
    o->col = c; o->row = r;
    return true;
}

uint16_t grid_places(const grid_page_t *p, int idx)
{
    uint16_t m = 0;
    if (idx < 0 || idx >= p->n) return 0;
    for (int k = 0; k < GRID_COLS * GRID_ROWS; k++) {
        grid_page_t t = *p;
        if (!grid_place(&t, idx, k % GRID_COLS, k / GRID_COLS)) continue;
        if (t.w[idx].col != p->w[idx].col || t.w[idx].row != p->w[idx].row) m |= (uint16_t)(1u << k);
    }
    return m;
}

int grid_nearest_fmt(const grid_page_t *p, int idx, grid_mask_t allowed)
{
    if (idx < 0 || idx >= p->n) return -1;
    const grid_widget_t *g = &p->w[idx];
    grid_mask_t ok = grid_fit_mask(p, idx, g->col, g->row) & allowed;
    if (ok & GRID_BIT(g->fmt)) return g->fmt;
    int best = -1, bd = 1 << 20;
    for (int f = 0; f < GRID_FMT_COUNT; f++) {
        if (!(ok & GRID_BIT(f))) continue;
        int d = (area(f) > area(g->fmt) ? area(f) - area(g->fmt) : area(g->fmt) - area(f)) * 2 + (k_cols[f] != k_cols[g->fmt]);
        if (d < bd) { bd = d; best = f; }
    }
    return best;
}

int grid_next_fmt(const grid_page_t *p, int idx, grid_mask_t allowed)
{
    if (idx < 0 || idx >= p->n) return -1;
    const grid_widget_t *g = &p->w[idx];
    grid_mask_t ok = grid_fit_mask(p, idx, g->col, g->row) & allowed;
    for (int k = 1; k < GRID_FMT_COUNT; k++) {
        int f = (g->fmt + k) % GRID_FMT_COUNT;
        if (ok & GRID_BIT(f)) return f;
    }
    return -1;
}

void grid_rect(const grid_widget_t *g, int w, int h, int *rx, int *ry, int *rw, int *rh)
{
    int c0 = g->col, c1 = g->col + grid_fmt_cols(g->fmt), r0 = g->row, r1 = g->row + grid_fmt_rows(g->fmt);
    *rx = c0 * w / GRID_COLS;
    *ry = r0 * h / GRID_ROWS;
    *rw = c1 * w / GRID_COLS - *rx;
    *rh = r1 * h / GRID_ROWS - *ry;
}

/* ---- models ---- */

typedef struct { uint8_t col, row, fmt, kind; } place_t;
typedef struct { const char *name; uint8_t n; place_t p[GRID_MAX_WIDGETS]; } model_t;

#define V(c, r, f) { c, r, GRID_##f, GRID_K_VALUE }
#define MAP(c, r, f) { c, r, GRID_##f, GRID_K_MAP }
#define PROF(c, r, f) { c, r, GRID_##f, GRID_K_PROFILE }

static const model_t k_models[] = {
    { "Vuota", 0, { { 0 } } },
    { "Tre blocchi", 3, { V(0, 0, 2x3), V(0, 3, 2x1), V(0, 4, 2x1) } },
    { "Righe larghe", 5, { V(0, 0, 2x1), V(0, 1, 2x1), V(0, 2, 2x1), V(0, 3, 2x1), V(0, 4, 2x1) } },
    { "Grande + coppie", 7, { V(0, 0, 2x2), V(0, 2, 1x1), V(1, 2, 1x1), V(0, 3, 1x1), V(1, 3, 1x1), V(0, 4, 1x1), V(1, 4, 1x1) } },
    { "Due colonne", 6, { V(0, 0, 1x2), V(0, 2, 1x2), V(0, 4, 1x1), V(1, 0, 1x2), V(1, 2, 1x2), V(1, 4, 1x1) } },
    { "Mappa + 2", 3, { MAP(0, 0, 2x4), V(0, 4, 1x1), V(1, 4, 1x1) } },
    { "Mappa + 4", 5, { MAP(0, 0, 2x3), V(0, 3, 1x1), V(1, 3, 1x1), V(0, 4, 1x1), V(1, 4, 1x1) } },
    { "Tutto piccolo", 10, { V(0, 0, 1x1), V(1, 0, 1x1), V(0, 1, 1x1), V(1, 1, 1x1), V(0, 2, 1x1), V(1, 2, 1x1),
                             V(0, 3, 1x1), V(1, 3, 1x1), V(0, 4, 1x1), V(1, 4, 1x1) } },
    { "Salita", 5, { V(0, 0, 1x1), V(1, 0, 1x1), V(0, 1, 1x1), V(1, 1, 1x1), PROF(0, 2, 2x3) } },
};
#define NMODELS ((int)(sizeof k_models / sizeof k_models[0]))

int grid_model_count(void) { return NMODELS; }
const char *grid_model_name(int m) { return m >= 0 && m < NMODELS ? k_models[m].name : ""; }
int grid_model_widgets(int m) { return m >= 0 && m < NMODELS ? k_models[m].n : 0; }
int grid_model_index(const char *name)
{
    for (int i = 0; i < NMODELS; i++) if (!strcmp(k_models[i].name, name)) return i;
    return -1;
}

bool grid_model_apply(int model, grid_page_t *p, const uint8_t *vals, int nvals, uint8_t map_field, uint8_t prof_field)
{
    if (model < 0 || model >= NMODELS) return false;
    const model_t *m = &k_models[model];
    uint8_t en = p->enabled;
    memset(p, 0, sizeof *p);
    p->enabled = en;
    int k = 0;
    for (int i = 0; i < m->n; i++) {
        uint8_t f = 0;
        if (m->p[i].kind == GRID_K_MAP) f = map_field;
        else if (m->p[i].kind == GRID_K_PROFILE) f = prof_field;
        else if (k < nvals) f = vals[k++];
        p->w[i] = (grid_widget_t){ f, m->p[i].col, m->p[i].row, m->p[i].fmt };
    }
    p->n = m->n;
    return true;
}
