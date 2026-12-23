/* Host test of app/main/ov_autosync.c: what is updated by itself, when, and when it is tried again.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "ov_autosync.h"

#define T OV_AUTO_BIT(OV_AUTO_TIME)
#define G OV_AUTO_BIT(OV_AUTO_GPS)
#define V OV_AUTO_BIT(OV_AUTO_VERSION)
#define A OV_AUTO_BIT(OV_AUTO_APPLY)
#define MIN 60000u
#define HOUR (60 * MIN)
#define UTC 1798000000u

static const ov_autosync_in_t k_on = { .ready = true, .switch_on = true, .linked = true, .utc = UTC };

static void allowed(void)
{
    const ov_autosync_t a = {0};
    ov_autosync_in_t in = k_on;
    assert(ov_autosync_allowed(&in) && ov_autosync_due(&a, &in, 0) == (T | G | V));
    in = k_on; in.ready = false;     assert(!ov_autosync_allowed(&in) && !ov_autosync_due(&a, &in, 0));
    in = k_on; in.switch_on = false; assert(!ov_autosync_allowed(&in) && !ov_autosync_due(&a, &in, 0));
    in = k_on; in.riding = true;     assert(!ov_autosync_allowed(&in) && !ov_autosync_due(&a, &in, 0));
    in = k_on; in.in_use = true;     assert(!ov_autosync_allowed(&in) && !ov_autosync_due(&a, &in, 0));
    /* without the link: only the saved copy, if the time is known and the receiver has no position */
    in = k_on; in.linked = false;    assert(ov_autosync_allowed(&in) && ov_autosync_due(&a, &in, 0) == A);
    in.fix = true;                   assert(!ov_autosync_due(&a, &in, 0));
    in.fix = false; in.utc = 0;      assert(!ov_autosync_due(&a, &in, 0));
}

/* due exactly `ms` after t, not before */
static void waits(const ov_autosync_t *a, const ov_autosync_in_t *in, unsigned bit, uint32_t t, uint32_t ms)
{
    assert(!(ov_autosync_due(a, in, t) & bit) && !(ov_autosync_due(a, in, t + ms - 1) & bit));
    assert(ov_autosync_due(a, in, t + ms) & bit);
}

static void network(uint32_t t)
{
    static const uint32_t ms[] = { 30 * MIN, 2 * HOUR, 2 * HOUR, 2 * HOUR };
    for (int j = OV_AUTO_TIME; j <= OV_AUTO_VERSION; j++) {
        ov_autosync_t a = {0};
        uint32_t now = t;
        for (int i = 0; i < 4; i++) {
            ov_autosync_failed(&a, j, now);
            waits(&a, &k_on, OV_AUTO_BIT(j), now, ms[i]);
            now += ms[i];
        }
        unsigned others = (T | G | V) & ~OV_AUTO_BIT(j);
        assert((ov_autosync_due(&a, &k_on, t) & others) == others);   /* each on its own */
        ov_autosync_done(&a, j, now);
        waits(&a, &k_on, OV_AUTO_BIT(j), now, 24 * HOUR);
        ov_autosync_failed(&a, j, now);                               /* the pauses start over */
        waits(&a, &k_on, OV_AUTO_BIT(j), now, 30 * MIN);
    }
}

static void before_power_on(uint32_t t)
{
    ov_autosync_t a = {0};
    ov_autosync_was_done(&a, OV_AUTO_GPS, t, 20 * 3600);
    waits(&a, &k_on, G, t, 4 * HOUR);
    ov_autosync_was_done(&a, OV_AUTO_GPS, t, 24 * 3600 - 1);
    waits(&a, &k_on, G, t, 1000);
    ov_autosync_was_done(&a, OV_AUTO_GPS, t, 24 * 3600);
    assert(ov_autosync_due(&a, &k_on, t) & G);
    ov_autosync_was_done(&a, OV_AUTO_GPS, t, UINT32_MAX);             /* years ago */
    assert(ov_autosync_due(&a, &k_on, t) & G);
}

static void copy(uint32_t t)
{
    static const uint32_t ms[] = { MIN, 30 * MIN, 2 * HOUR, 2 * HOUR };
    ov_autosync_t a = {0};
    ov_autosync_in_t in = k_on;
    in.linked = false;
    uint32_t now = t;
    for (int i = 0; i < 4; i++) {
        ov_autosync_failed(&a, OV_AUTO_APPLY, now);
        waits(&a, &in, A, now, ms[i]);
        now += ms[i];
    }
    ov_autosync_failed(&a, OV_AUTO_APPLY, now);
    ov_autosync_done(&a, OV_AUTO_GPS, now);                           /* a new copy does not wait for the old failures */
    assert(ov_autosync_due(&a, &in, now) == A);
    ov_autosync_failed(&a, OV_AUTO_APPLY, now);
    waits(&a, &in, A, now, MIN);

    ov_autosync_applied(&a, UTC + 6 * 3600);                          /* not again until the block is over, whatever the counter says */
    assert(!ov_autosync_due(&a, &in, now) && !ov_autosync_due(&a, &in, now + 5 * HOUR));
    in.utc = UTC + 6 * 3600 - 121; assert(!ov_autosync_due(&a, &in, now));
    in.utc++;                      assert(ov_autosync_due(&a, &in, now) == A);
    in.fix = true;                 assert(!ov_autosync_due(&a, &in, now));

    in = k_on; in.linked = false;                                     /* the clock was days ahead, then it was put right */
    ov_autosync_applied(&a, UTC + 3 * 24 * 3600);
    assert(ov_autosync_due(&a, &in, now) == A);
    ov_autosync_applied(&a, UTC + 6 * 3600 + 1); assert(ov_autosync_due(&a, &in, now) == A);
    ov_autosync_applied(&a, UTC + 6 * 3600);     assert(!ov_autosync_due(&a, &in, now));

    /* linked: the download comes first, the copy when the download has failed */
    ov_autosync_t b = {0};
    assert(!(ov_autosync_due(&b, &k_on, t) & A));
    ov_autosync_failed(&b, OV_AUTO_GPS, t);
    assert(ov_autosync_due(&b, &k_on, t) == (T | V | A));
}

int main(void)
{
    static const uint32_t t[] = { 0, 5000, UINT32_MAX - 10 * MIN };   /* the counter wraps meanwhile */
    allowed();
    for (int i = 0; i < 3; i++) {
        network(t[i]);
        before_power_on(t[i]);
        copy(t[i]);
    }
    puts("ov_autosync: ok");
    return 0;
}
