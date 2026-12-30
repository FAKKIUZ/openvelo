/* Turn directions along the loaded route. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

typedef enum { OV_NAV_OFF, OV_NAV_ARROW, OV_NAV_STREET } ov_nav_mode_t;

void ov_nav_start(void);                    /* under the LVGL lock */
ov_nav_mode_t ov_nav_mode(void);
void ov_nav_set_mode(ov_nav_mode_t mode);

#include "lvgl.h"
#include "ov_turns.h"

/* The next turn for a cell of a data page (ov_turncell.c), also with the directions switched off: the search then runs only
 * while such a cell asks: the page of the ride has it, also under a menu, or the editor shows it. */
typedef enum { OV_NAV_SEARCH, OV_NAV_NO_ROUTE, OV_NAV_NO_GPS, OV_NAV_OFF_ROUTE, OV_NAV_BACKWARDS, OV_NAV_NONE, OV_NAV_TURN } ov_nav_state_t;
typedef struct {
    ov_nav_state_t state;
    float dist_m, angle;       /* of OV_NAV_TURN; + = right, 0 = straight on */
    float at_m;                /* where it is: metres from the start of the route */
    float then_gap_m, then_angle;   /* a second turn soon after this one: metres between the two, 0 = none */
    char name[OV_TURN_NAME];   /* street after the turn, as in the map file; "" = none */
} ov_nav_next_t;
void ov_nav_next(ov_nav_next_t *out);
float ov_nav_turn_m(void);                  /* metres to the turn the card is for, -1 = none ahead or directions off */

#define OV_NAV_BLUE 0x1266f1   /* behind the arrow */
/* Draws the white arrow on a canvas; `pix` holds side * side pixels and stays in use by the canvas. */
void ov_nav_arrow(lv_obj_t *canvas, uint32_t *pix, int side, float angle);
/* A turn card for the settings: mode OV_NAV_ARROW small, OV_NAV_STREET wide with `street`. */
void ov_nav_preview(lv_obj_t *parent, ov_nav_mode_t mode, const char *street, int width);
