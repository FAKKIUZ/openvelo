/* Host test of app/main/ov_remind.c: when to remind to drink and to eat. SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include "ov_remind.h"

#define MIN 60000u
#define DRINK OV_REMIND_BIT(OV_REMIND_DRINK)
#define EAT   OV_REMIND_BIT(OV_REMIND_EAT)

static ov_remind_t r;
static uint8_t every[OV_REMIND_COUNT];

static unsigned step(uint32_t ms) { return ov_remind_step(&r, true, ms, every, true); }
static void start(uint8_t drink, uint8_t eat)
{
    r = (ov_remind_t){0};
    every[OV_REMIND_DRINK] = drink;
    every[OV_REMIND_EAT] = eat;
    assert(step(0) == 0);
}

int main(void)
{
    /* off: never */
    start(0, 0);
    for (uint32_t s = 1; s < 5 * 3600; s++) assert(step(s * 1000) == 0);

    /* one a second for three hours: every 15 and 45 minutes, together when they meet */
    start(15, 45);
    for (uint32_t s = 1; s <= 3 * 3600; s++)
        assert(step(s * 1000) == ((s % 900 ? 0 : DRINK) | (s % 2700 ? 0 : EAT)));

    /* calls that are not on the second do not make it drift */
    start(5, 0);
    int n = 0;
    for (uint32_t ms = 1370; ms <= 120 * MIN + 1370; ms += 1370) n += step(ms) == DRINK;
    assert(n == 24);

    /* a pause: the moving time stands still and so does the count */
    start(15, 0);
    assert(step(15 * MIN - 1) == 0);
    for (int i = 0; i < 1000; i++) assert(step(15 * MIN - 1) == 0);
    assert(step(15 * MIN) == DRINK);
    assert(step(15 * MIN) == 0);

    /* it waits while something else is on the screen, comes once, and the next one is not late */
    start(15, 20);
    for (uint32_t m = 15; m <= 22; m++) assert(ov_remind_step(&r, true, m * MIN, every, false) == 0);
    assert(step(23 * MIN) == (DRINK | EAT));
    assert(step(29 * MIN) == 0);
    assert(step(30 * MIN) == DRINK);

    /* several over at once: one reminder */
    start(5, 0);
    assert(step(27 * MIN) == DRINK);
    assert(step(29 * MIN) == 0);
    assert(step(30 * MIN) == DRINK);

    /* a setting changed or switched on during the ride counts from then; the other one goes on */
    start(15, 45);
    assert(step(14 * MIN) == 0);
    every[OV_REMIND_DRINK] = 10;
    assert(step(14 * MIN) == 0);
    assert(step(23 * MIN) == 0);
    assert(step(24 * MIN) == DRINK);
    every[OV_REMIND_DRINK] = 0;
    assert(step(44 * MIN) == 0);
    assert(step(45 * MIN) == EAT);

    /* switched off while it was waiting: it does not come */
    start(15, 0);
    assert(ov_remind_step(&r, true, 15 * MIN, every, false) == 0);
    every[OV_REMIND_DRINK] = 0;
    assert(step(16 * MIN) == 0);

    /* the end of the ride forgets those waiting; the next ride starts from zero */
    start(15, 0);
    assert(ov_remind_step(&r, true, 15 * MIN, every, false) == 0);
    assert(ov_remind_step(&r, false, 15 * MIN, every, true) == 0);
    assert(step(0) == 0);
    assert(step(14 * MIN) == 0);
    assert(step(15 * MIN) == DRINK);

    /* the same if the end was not seen: the time went back */
    assert(ov_remind_step(&r, true, 30 * MIN, every, false) == 0);
    assert(step(1000) == 0);
    assert(step(15 * MIN) == 0);
    assert(step(15 * MIN + 1000) == DRINK);

    /* a step back of a few milliseconds, as when a pause begins, is the same ride */
    start(15, 0);
    assert(step(10 * MIN) == 0);
    assert(step(10 * MIN - 5) == 0);
    assert(step(15 * MIN - 1) == 0);
    assert(step(15 * MIN) == DRINK);
    assert(step(15 * MIN - 5) == 0);
    assert(step(15 * MIN) == 0);
    assert(step(30 * MIN) == DRINK);

    /* a ride recovered after a power-off: from then, not at once */
    r = (ov_remind_t){0};
    assert(step(100 * MIN) == 0);
    assert(step(114 * MIN) == 0);
    assert(step(115 * MIN) == DRINK);

    /* the longest setting */
    start(0, 120);
    assert(step(120 * MIN - 1) == 0);
    assert(step(120 * MIN) == EAT);

    /* what comes first: a turn, the way back; less after a wait */
    assert(ov_remind_clear(-1, false, false) && ov_remind_clear(201, false, false));
    assert(!ov_remind_clear(200, false, false) && !ov_remind_clear(0, false, false));
    assert(!ov_remind_clear(-1, true, false) && !ov_remind_clear(500, true, false));
    assert(ov_remind_clear(-1, true, true) && ov_remind_clear(51, true, true) && ov_remind_clear(51, false, true));
    assert(!ov_remind_clear(50, false, true) && !ov_remind_clear(0, true, true));

    puts("ov_remind: ok");
    return 0;
}
