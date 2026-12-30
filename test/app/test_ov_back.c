/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "ov_back.h"

int main(void)
{
    float lo, hi;
    ov_back_window(0, &lo, &hi);                        /* start of the route: nothing behind */
    assert(lo == 0 && hi == OV_BACK_SKIP_M);
    ov_back_window(200, &lo, &hi);                      /* less than the limit behind */
    assert(lo == 0 && hi == 200 + OV_BACK_SKIP_M);
    ov_back_window(5000, &lo, &hi);
    assert(lo == 5000 - OV_BACK_BEHIND_M && hi == 5000 + OV_BACK_SKIP_M);

    /* the arrow of the way back: {speed, line against the course, metres to the turn, its angle} -> arrow; the turn counts or not */
    static const struct { float kmh, line, turn_m, turn, arrow; bool behind; } k[] = {
        { 25, 0, 100, 90, 90, false },       /* on the line, a turn is near: its angle */
        { 25, 10, 300, 90, 10, false },      /* the turn is far: along the line */
        { 25, 10, -1, 0, 10, false },        /* no turn */
        { 25, -85, 5, -83, -83, false },     /* in the corner */
        { 27, 178, 134, 108, 178, true },    /* the line starts behind: first turn round, not the turn after that */
        { 30, -140, 109, -86, -140, true },
        { 25, 178, -1, 0, 178, true },
    };
    for (unsigned i = 0; i < sizeof k / sizeof *k; i++) {
        bool behind = !k[i].behind;
        assert(ov_back_arrow(k[i].kmh, k[i].line, k[i].turn_m, k[i].turn, 7, &behind) == k[i].arrow && behind == k[i].behind);
    }
    /* the words of the card are for the turn only when the arrow is */
    assert(ov_back_at_turn(0) && ov_back_at_turn(200) && !ov_back_at_turn(201) && !ov_back_at_turn(-1));
    /* standing, the course means nothing: what was told stays */
    bool behind = true;
    assert(ov_back_arrow(0, 0, 100, 90, 178, &behind) == 178 && behind);
    behind = false;
    assert(ov_back_arrow(0, 178, 100, 90, 7, &behind) == 90 && !behind);
    assert(ov_back_arrow(2, 178, 300, 90, 7, &behind) == 7 && !behind);
    /* around 120 degrees it does not go to and fro: behind from 120 up, no more below 100 */
    static const struct { float line; bool behind; } turning[] = { { 110, false }, { 119, false }, { 121, true }, { 118, true }, { -110, true },
                                                                    { 101, true }, { 99, false }, { 110, false }, { -121, true } };
    behind = false;
    for (unsigned i = 0; i < sizeof turning / sizeof *turning; i++) {
        float arrow = ov_back_arrow(20, turning[i].line, 50, 90, 0, &behind);
        assert(behind == turning[i].behind && arrow == (behind ? turning[i].line : 90));
    }

    /* on the route, away from it, going home: metres off, on a stretch done long ago, backwards, a way back shown */
    assert(ov_back_where(20, false, false, true) == OV_BACK_ON_ROUTE);
    assert(ov_back_where(20, false, true, true) == OV_BACK_ON_ROUTE);     /* the other way on a stretch to ride: the strip only */
    assert(ov_back_where(40, false, false, false) == OV_BACK_ON_ROUTE);
    assert(ov_back_where(40, false, false, true) == OV_BACK_AWAY);        /* a way back ends closer than it starts */
    assert(ov_back_where(60, false, false, false) == OV_BACK_AWAY);
    assert(ov_back_where(0, true, false, true) == OV_BACK_AWAY && ov_back_where(0, true, false, false) == OV_BACK_AWAY);   /* crossed */
    assert(ov_back_where(0, true, true, true) == OV_BACK_HOME && ov_back_where(40, true, true, false) == OV_BACK_HOME);
    puts("back: ok");
    return 0;
}
