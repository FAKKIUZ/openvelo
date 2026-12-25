/* openvelo: the grid of a data page. A page is a list of widgets on a 2 columns x 5 rows grid; each widget has a
 * position and one of a few fixed formats (columns x rows). Pure geometry: it knows nothing about what a widget
 * shows. Which formats a field may take is decided by the field table (fields.c), which passes it in as a mask.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define GRID_COLS        2
#define GRID_ROWS        5
#define GRID_MAX_WIDGETS 10   /* ten 1x1 fill the grid */

/* Formats, columns x rows. Stored in saved pages: append only, never reorder. */
typedef enum {
    GRID_1x1, GRID_2x1, GRID_1x2, GRID_2x2, GRID_2x3, GRID_2x4, GRID_2x5,
    GRID_FMT_COUNT
} grid_fmt_t;

typedef uint8_t grid_mask_t;   /* one bit per format */
#define GRID_BIT(f)    ((grid_mask_t)(1u << (f)))
#define GRID_ALL       ((grid_mask_t)((1u << GRID_FMT_COUNT) - 1))

typedef struct {
    uint8_t field;   /* field_id_t; 0 (FIELD_NONE) = a placeholder, drawn as "+" */
    uint8_t col, row;   /* top left cell, from 0 */
    uint8_t fmt;     /* grid_fmt_t */
} grid_widget_t;

typedef struct {
    uint8_t enabled;
    uint8_t n;
    grid_widget_t w[GRID_MAX_WIDGETS];
} grid_page_t;

int grid_fmt_cols(int fmt);
int grid_fmt_rows(int fmt);
const char *grid_fmt_name(int fmt);   /* "2x3" */

/* false when a format is unknown, a widget leaves the grid or two widgets overlap, or n is too big */
bool grid_valid(const grid_page_t *p);

/* Index of the widget covering a cell, -1 when it is free. */
int grid_widget_at(const grid_page_t *p, int col, int row);
/* Formats a widget would fit with at (col,row) over free cells, ignoring widget `skip` (-1: none). */
grid_mask_t grid_fit_mask(const grid_page_t *p, int skip, int col, int row);

/* Adds a widget on the free cell (col,row), in `pref` when it fits and is allowed, else in the largest allowed
 * format that fits. Returns its index, -1 when the cell is taken, nothing fits or the page is full. */
int grid_add(grid_page_t *p, uint8_t field, int col, int row, grid_mask_t allowed, int pref);
void grid_remove(grid_page_t *p, int idx);
/* false (nothing changed) when the new format does not fit there */
bool grid_set_format(grid_page_t *p, int idx, int fmt);
bool grid_move(grid_page_t *p, int idx, int col, int row);
/* Puts a widget where the cell (col,row) is: it takes the place of another widget of the same format, which goes where
 * this one was, or it moves to free cells (its own count as free). A widget two columns wide goes to the row, whichever
 * of its cells is given. False (nothing changed) when it does not fit there. */
bool grid_place(grid_page_t *p, int idx, int col, int row);
/* The cells grid_place() takes for a widget, one bit each (row * GRID_COLS + col), without those that leave it where it
 * is; 0: it can go nowhere. A widget to swap with has all its cells. */
uint16_t grid_places(const grid_page_t *p, int idx);
/* Format closest to the widget's own among `allowed` that still fits where it stands: the widget's own when
 * allowed, else the nearest area, else the same columns. -1 when none fits. Use it when the data changes. */
int grid_nearest_fmt(const grid_page_t *p, int idx, grid_mask_t allowed);

/* The format after the widget's own, in enum order and round again, among `allowed` that fits where it stands; -1 when
 * there is no other. */
int grid_next_fmt(const grid_page_t *p, int idx, grid_mask_t allowed);

/* Pixel rectangle of a widget in an area of w x h pixels: no gaps and no overlaps between neighbours. */
void grid_rect(const grid_widget_t *g, int w, int h, int *rx, int *ry, int *rw, int *rh);

/* Models: where to start a page. The kind says what goes in a place. */
typedef enum { GRID_K_VALUE, GRID_K_MAP, GRID_K_PROFILE } grid_kind_t;
#define GRID_MODEL_W 70   /* cell of a model in the chooser: the longest word of a name stays whole (test_models_fit) */
#define GROUP_W 106       /* tile of a data group: its name takes two lines at most, no word is broken (test_ov_cell) */
#define GROUP_H 50
#define GROUP_TEXT_W (GROUP_W - 8)
int grid_model_count(void);
const char *grid_model_name(int model);
int grid_model_widgets(int model);
int grid_model_index(const char *name);   /* -1 when there is none */
/* Fills the page (its `enabled` stays) from a model: map and profile places get those fields (0: a placeholder),
 * value places take `vals` in order, then placeholders. False when the model is unknown. */
bool grid_model_apply(int model, grid_page_t *p, const uint8_t *vals, int nvals, uint8_t map_field, uint8_t prof_field);
