/* openvelo: see ov_climbauto.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include "ov_climbauto.h"

void ov_climbauto_reset(ov_climbauto_t *s)
{
    *s = (ov_climbauto_t)OV_CLIMBAUTO_INIT;
}

void ov_climbauto_pause(ov_climbauto_t *s)
{
    s->off = false;
}

void ov_climbauto_pages_rebuilt(ov_climbauto_t *s, int prev)
{
    if (s->prev >= 0) s->prev = prev;
}

static int go_back(ov_climbauto_t *s)
{
    int p = s->prev;
    s->prev = -1;
    return p;
}

int ov_climbauto_step(ov_climbauto_t *s, const ov_climbauto_in_t *in)
{
    if (s->prev >= 0 && in->page != in->climb_page) s->prev = -1;   /* the rider moved on */
    if (s->route != in->route) {                                    /* the numbers of the climbs are of another route */
        s->route = in->route;
        s->climb = -1;
        s->off = false;
        if (s->prev >= 0) return go_back(s);
    }
    if (in->climb == OV_CLIMBAUTO_OFF) {
        if (!s->off) {
            s->off = true;
            s->off_ms = in->now_ms;
        }
        if (in->now_ms - s->off_ms < OV_CLIMBAUTO_HOLD_MS) return -1;
        s->climb = -1;
        return go_back(s);
    }
    s->off = false;
    if (in->climb < 0) {
        s->climb = -1;
        return go_back(s);
    }
    if (in->climb == s->climb) return -1;
    if (s->prev >= 0) {             /* straight into the next climb: the page is already the right one */
        s->climb = in->climb;
        return -1;
    }
    if (in->page != in->climb_page && !in->can_open) return -1;     /* later, when the dialog is closed */
    s->climb = in->climb;
    if (in->page == in->climb_page) return -1;
    s->prev = in->page;
    return in->climb_page;
}
