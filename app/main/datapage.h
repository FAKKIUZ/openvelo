/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/datapage.h
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (widgets on the 2 x 5 grid); see UPSTREAM.md. */
#pragma once
#include <stdbool.h>
#include "lvgl.h"
#include "config.h"
#include "ov_grid.h"

/* Renders one configured data page: its widgets on the grid, each with the
 * field name on top and the value (auto-sized font) with its unit below.
 * Used for the live pages and for the previews inside the settings menu.
 * All calls with the LVGL lock held. */

typedef struct datapage datapage_t;
#define DATAPAGE_MAX_CELLS (GRID_COLS * GRID_ROWS)   /* widgets and free cells together never pass the grid */
/* `cell` = the widget's index; a free cell of the grid (only in edit mode): -(1 + row * GRID_COLS + col) */
typedef void (*datapage_click_cb_t)(datapage_t *dp, int cell, void *ctx);

struct datapage {
    lv_obj_t *cont;
    const page_cfg_t *cfg;
    int ncells, nwidgets, w, h, hl;   /* ncells = the boxes: the widgets, then the free cells when editing */
    bool edit;                /* openvelo: draw a "+" in the free cells and the placeholders, let them be clicked, and show examples where data is missing */
    int x, y;                 /* position of cont inside its parent */
    int map_cell;             /* cell hosting the map (FIELD_MAP), -1 = none */
    struct {
        lv_obj_t *box, *name, *val, *unit, *prof, *route, *zones, *turn, *graph;   /* openvelo: the drawing of FIELD_CLIMB_PROFILE, of FIELD_ROUTE_PROFILE, of a zone bar, of FIELD_NEXT_TURN, of a graph */
        int x, y, w, h;
        uint8_t col, row;   /* of a free cell */
        uint16_t cap;       /* openvelo: hash of the name of the next point */
        const lv_font_t *font;
        char last[24];
    } cell[DATAPAGE_MAX_CELLS];
    datapage_click_cb_t click_cb;
    void *click_ctx;
};

/* (Re)builds the page inside parent at (x, y) with size w x h from cfg
 * (which must stay valid: it points into the app config). Existing objects
 * of dp are deleted first. */
void datapage_build(datapage_t *dp, lv_obj_t *parent, const page_cfg_t *cfg, int x, int y, int w, int h);
void datapage_delete(datapage_t *dp);
/* openvelo: rectangle of the map cell in the parent of the page; false when the page has no map. */
bool datapage_map_rect(const datapage_t *dp, int *x, int *y, int *w, int *h);
bool datapage_has_turn(const datapage_t *dp);   /* openvelo: one of its cells shows the next turn */
void datapage_refresh(datapage_t *dp);
/* Yellow frame around one cell (-1 = none), used by the field editor. */
void datapage_highlight(datapage_t *dp, int cell);
void datapage_set_click_cb(datapage_t *dp, datapage_click_cb_t cb, void *ctx);
/* openvelo: edit mode, set before datapage_build() (it stays across rebuilds). */
void datapage_set_edit(datapage_t *dp, bool on);
