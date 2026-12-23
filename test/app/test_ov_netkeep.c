/* Host test of app/main/ov_netkeep.c: when the idle link is wanted, which network it tries, how long it waits.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "ov_netkeep.h"

static void ready(void)
{
    const ov_netkeep_unit_t ok = { .lit = true, .card = true };
    ov_netkeep_unit_t bad[] = { ok, ok, ok, ok };
    bad[0].lit = false;       /* the power-on reason is not known yet */
    bad[1].charging = true;
    bad[2].logo = true;
    bad[3].card = false;      /* no card, or the USB disk */
    bool before = false;
    for (int i = 0; i < 4; i++) {
        assert(!ov_netkeep_ready(&bad[i], &before) && !ov_netkeep_ready(&bad[i], &before));
        assert(!ov_netkeep_ready(&ok, &before));        /* one good look, as between "In carica" and the logo */
        assert(!ov_netkeep_ready(&bad[i], &before));
        assert(!ov_netkeep_ready(&ok, &before) && ov_netkeep_ready(&ok, &before) && ov_netkeep_ready(&ok, &before));
        assert(!ov_netkeep_ready(&bad[i], &before));    /* at once */
    }
}

static void wanted(void)
{
    const ov_netkeep_in_t ok = { .ready = true, .switch_on = true, .saved = 1 };
    ov_netkeep_in_t in = ok;
    assert(ov_netkeep_wanted(&in));
    in = ok; in.ready = false;     assert(!ov_netkeep_wanted(&in));
    in = ok; in.switch_on = false; assert(!ov_netkeep_wanted(&in));
    in = ok; in.riding = true;     assert(!ov_netkeep_wanted(&in));
    in = ok; in.saved = 0;         assert(!ov_netkeep_wanted(&in));
}

static void pick(void)
{
    ov_wifi_set_t set;
    ov_wifi_set_init(&set);
    unsigned tried = 0;
    const ov_wifi_seen_t seen[] = { { "Altra", -30, false }, { "Bar", -40, true }, { "Casa", -50, false }, { "Ufficio", -60, false } };
    assert(ov_netkeep_pick(&set, seen, 4, &tried) == -1);           /* nothing saved */
    assert(ov_wifi_set_add(&set, "Ufficio", "password1") && ov_wifi_set_add(&set, "Casa", "password2")
           && ov_wifi_set_add(&set, "Bar", "") && ov_wifi_set_add(&set, "Lontana", "password3"));
    assert(ov_netkeep_pick(&set, seen, 0, &tried) == -1 && !tried); /* nothing nearby */
    assert(ov_netkeep_pick(&set, seen, 4, &tried) == 2);            /* by signal, not by the order of the list */
    assert(ov_netkeep_pick(&set, seen, 4, &tried) == 1);
    assert(ov_netkeep_pick(&set, seen, 4, &tried) == 0);
    assert(ov_netkeep_pick(&set, seen, 4, &tried) == -1);           /* each one once */

    const ov_wifi_seen_t fake[] = { { "Casa", -20, true }, { "Bar", -25, false }, { "Ufficio", -80, false } };
    tried = 0;
    assert(ov_netkeep_pick(&set, fake, 3, &tried) == 0);            /* same name, but open / not open any more */
    assert(ov_netkeep_pick(&set, fake, 3, &tried) == -1);
}

/* not due until exactly `ms` after t */
static void waits(const ov_netkeep_t *k, uint32_t t, uint32_t ms)
{
    assert(!ov_netkeep_due(k, t) && !ov_netkeep_due(k, t + ms - 1) && ov_netkeep_due(k, t + ms));
}

static void pauses(uint32_t t)
{
    static const uint32_t ms[] = { 30000, 60000, 120000, 300000, 600000, 600000, 600000 };
    ov_netkeep_t k = {0};
    ov_netkeep_restart(&k);
    assert(ov_netkeep_due(&k, t));
    for (int i = 0; i < 7; i++) {
        ov_netkeep_failed(&k, t);
        waits(&k, t, ms[i]);
        t += ms[i];
        assert(ov_netkeep_due(&k, t + 5000));    /* the radio is in use: still due later */
    }
    ov_netkeep_restart(&k);                      /* ride ended, network saved */
    assert(ov_netkeep_due(&k, t));
    ov_netkeep_failed(&k, t);
    waits(&k, t, 30000);
}

static void wake(uint32_t t)
{
    ov_netkeep_t k = {0};
    ov_netkeep_restart(&k);
    ov_netkeep_failed(&k, t);
    ov_netkeep_failed(&k, t);
    ov_netkeep_failed(&k, t);                    /* now 2 minutes */
    ov_netkeep_wake(&k, t + 29999);
    assert(!ov_netkeep_due(&k, t + 29999));
    ov_netkeep_wake(&k, t + 30000);
    assert(ov_netkeep_due(&k, t + 30000));
    ov_netkeep_failed(&k, t + 31000);
    waits(&k, t + 31000, 300000);                /* the pauses did not start over */
}

static void drops(uint32_t t)
{
    ov_netkeep_t k = {0};
    ov_netkeep_restart(&k);
    ov_netkeep_failed(&k, t);
    ov_netkeep_failed(&k, t);
    ov_netkeep_linked(&k, t);
    ov_netkeep_lost(&k, t + 59999);              /* comes and goes */
    waits(&k, t + 59999, 120000);
    t += 200000;
    ov_netkeep_linked(&k, t);
    ov_netkeep_lost(&k, t + 60000);              /* a good link: at once, then the short pauses */
    assert(ov_netkeep_due(&k, t + 60000));
    ov_netkeep_failed(&k, t + 61000);
    waits(&k, t + 61000, 30000);
    t += 100000;
    ov_netkeep_linked(&k, t);
    ov_netkeep_taken(&k);                        /* Maps opened: back as soon as it ends, the pauses as they were */
    assert(ov_netkeep_due(&k, t + 1));
    ov_netkeep_failed(&k, t + 1);
    waits(&k, t + 1, 60000);
}

int main(void)
{
    ready();
    wanted();
    pick();
    const uint32_t start[] = { 0, 1000, UINT32_MAX - 45000 };   /* the last one wraps on the way */
    for (int i = 0; i < 3; i++) { pauses(start[i]); wake(start[i]); drops(start[i]); }
    puts("PASS: idle Wi-Fi link, networks and pauses");
    return 0;
}
