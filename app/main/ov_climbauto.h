/* openvelo: when the climb page opens by itself, and when it goes back to the page it came from. No LVGL, no clock of
 * its own. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define OV_CLIMBAUTO_HOLD_MS 30000   /* off the route for less than this, the page stays */
#define OV_CLIMBAUTO_NONE (-1)       /* no climb near, or the route is ridden the other way */
#define OV_CLIMBAUTO_OFF  (-2)       /* off the route: the climb is not known */

typedef struct {
    int climb;          /* the climb it was opened for, also when the rider has left the page since; -1 = none */
    int prev;           /* page to go back to, -1 = not opened by us */
    uint32_t route;     /* the route `climb` belongs to */
    bool off;           /* off the route since off_ms */
    uint32_t off_ms;
} ov_climbauto_t;

#define OV_CLIMBAUTO_INIT { .climb = -1, .prev = -1 }

typedef struct {
    int climb;          /* the climb ahead or going on, OV_CLIMBAUTO_NONE or OV_CLIMBAUTO_OFF */
    uint32_t route;     /* route_generation() */
    int page;           /* the page shown */
    int climb_page;
    bool can_open;      /* the page shown is a data page and no dialog is open */
    uint32_t now_ms;
} ov_climbauto_in_t;

void ov_climbauto_reset(ov_climbauto_t *s);          /* no ride, or the page is switched off */
void ov_climbauto_pause(ov_climbauto_t *s);          /* paused: all is kept, only the time off the route starts again */
void ov_climbauto_pages_rebuilt(ov_climbauto_t *s, int prev);   /* `prev`: the new number of the page to go back to, -1 = none */
int ov_climbauto_step(ov_climbauto_t *s, const ov_climbauto_in_t *in);   /* riding: the page to show, -1 = stay */
