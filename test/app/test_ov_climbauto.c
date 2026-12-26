/* Host test of app/main/ov_climbauto.c: the climb page opens, goes back, and keeps its way back over a pause and a short
 * time off the route. SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include "ov_climbauto.h"

enum { MAP = 5, OTHER = 3, CLIMB = 6 };

static ov_climbauto_t s;
static ov_climbauto_in_t in;

static void begin(void)
{
    ov_climbauto_reset(&s);
    in = (ov_climbauto_in_t){ .climb = OV_CLIMBAUTO_NONE, .route = 7, .page = MAP, .climb_page = CLIMB, .can_open = true, .now_ms = 1000 };
}

/* `seconds` of riding with this climb, two steps a second as in ui.c; the page shown at the end */
static int ride(int climb, int seconds)
{
    in.climb = climb;
    for (int i = 0; i < seconds * 2; i++) {
        int to = ov_climbauto_step(&s, &in);
        if (to >= 0) in.page = to;
        in.now_ms += 500;
    }
    return in.page;
}

static void pause_s(int seconds)
{
    for (int i = 0; i < seconds * 2; i++) {
        ov_climbauto_pause(&s);
        in.now_ms += 500;
    }
}

int main(void)
{
    begin();                                        /* opens for a climb, goes back at its end */
    assert(ride(OV_CLIMBAUTO_NONE, 5) == MAP);
    assert(ride(0, 5) == CLIMB);
    assert(ride(OV_CLIMBAUTO_NONE, 1) == MAP);
    assert(ride(1, 1) == CLIMB);
    assert(ride(2, 1) == CLIMB);                    /* the next climb starts at once */
    assert(ride(OV_CLIMBAUTO_NONE, 1) == MAP);

    begin();                                        /* a pause in the climb: still goes back */
    assert(ride(0, 5) == CLIMB);
    pause_s(60);
    assert(ride(0, 5) == CLIMB);
    assert(ride(OV_CLIMBAUTO_NONE, 1) == MAP);

    begin();                                        /* left by hand: not opened again, not even after a pause */
    assert(ride(0, 5) == CLIMB);
    in.page = OTHER;
    assert(ride(0, 5) == OTHER);
    pause_s(10);
    assert(ride(0, 5) == OTHER);
    assert(ride(OV_CLIMBAUTO_NONE, 1) == OTHER);
    assert(ride(1, 1) == CLIMB);

    begin();                                        /* left by hand during the pause */
    assert(ride(0, 5) == CLIMB);
    pause_s(5);
    in.page = OTHER;
    assert(ride(0, 5) == OTHER);

    begin();                                        /* opened by hand: never closed */
    in.page = CLIMB;
    assert(ride(0, 5) == CLIMB);
    assert(ride(OV_CLIMBAUTO_NONE, 5) == CLIMB);

    begin();                                        /* off the route for 25 s: stays; for longer: goes back, and opens again */
    assert(ride(0, 5) == CLIMB);
    assert(ride(OV_CLIMBAUTO_OFF, 25) == CLIMB);
    assert(ride(0, 5) == CLIMB);
    assert(ride(OV_CLIMBAUTO_OFF, 30) == CLIMB);    /* counted from the start again */
    assert(ride(OV_CLIMBAUTO_OFF, 1) == MAP);
    assert(ride(OV_CLIMBAUTO_OFF, 60) == MAP);      /* never opens off the route */
    assert(ride(0, 1) == CLIMB);

    begin();                                        /* off the route, then the other way: at once */
    assert(ride(0, 5) == CLIMB);
    assert(ride(OV_CLIMBAUTO_OFF, 5) == CLIMB);
    assert(ride(OV_CLIMBAUTO_NONE, 1) == MAP);

    begin();                                        /* the time off the route does not run in a pause */
    assert(ride(0, 5) == CLIMB);
    assert(ride(OV_CLIMBAUTO_OFF, 20) == CLIMB);
    pause_s(60);
    assert(ride(OV_CLIMBAUTO_OFF, 20) == CLIMB);
    assert(ride(OV_CLIMBAUTO_OFF, 11) == MAP);

    begin();                                        /* the clock starts again from 0 */
    in.now_ms = UINT32_MAX - 7000;
    assert(ride(0, 5) == CLIMB);
    assert(ride(OV_CLIMBAUTO_OFF, 25) == CLIMB);
    assert(ride(OV_CLIMBAUTO_OFF, 6) == MAP);

    begin();                                        /* another route, loaded in a pause, with a climb of the same number */
    assert(ride(0, 5) == CLIMB);
    pause_s(5);
    in.route++;
    assert(ride(OV_CLIMBAUTO_NONE, 1) == MAP);
    assert(ride(0, 1) == CLIMB);
    in.page = OTHER;
    assert(ride(0, 1) == OTHER);
    in.route++;
    assert(ride(0, 1) == CLIMB);

    begin();                                        /* pages built again: goes back to the new number */
    assert(ride(0, 5) == CLIMB);
    ov_climbauto_pages_rebuilt(&s, MAP - 1);
    in.page = in.climb_page = CLIMB - 1;
    assert(ride(0, 5) == CLIMB - 1);
    assert(ride(OV_CLIMBAUTO_NONE, 1) == MAP - 1);

    begin();                                        /* the same with the climb page opened by hand: stays */
    in.page = CLIMB;
    assert(ride(0, 5) == CLIMB);
    ov_climbauto_pages_rebuilt(&s, MAP);
    assert(ride(OV_CLIMBAUTO_NONE, 5) == CLIMB);

    begin();                                        /* a dialog is open: later */
    in.can_open = false;
    assert(ride(0, 5) == MAP);
    in.can_open = true;
    assert(ride(0, 1) == CLIMB);

    puts("test_ov_climbauto: ok");
    return 0;
}
