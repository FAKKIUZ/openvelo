/* Host test of app/main/ov_net.c: one user of the radio at a time, only the owner gives it back, and tasks that ask
 * together never get it together. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include "ov_net.h"

#define ROUNDS 20000
#define MOST   (ROUNDS * 100)
static atomic_int s_inside, s_overlaps, s_turns;

static void *task(void *arg)
{
    ov_net_user_t who = *(const ov_net_user_t *)arg;
    for (int i = 0; i < ROUNDS; i++) {
        if (!ov_net_claim(who)) continue;
        if (atomic_fetch_add(&s_inside, 1) != 0 || ov_net_user() != who) atomic_fetch_add(&s_overlaps, 1);
        atomic_fetch_add(&s_turns, 1);
        atomic_fetch_sub(&s_inside, 1);
        ov_net_release(who);
    }
    return NULL;
}

/* the idle link: taken over at any moment, and never on the radio together with the one that took it */
static atomic_int s_hw, s_mixed, s_kept, s_taken;
static atomic_bool s_quit, s_on;    /* s_on: the radio left on */
static void on_radio(void)
{
    if (atomic_fetch_add(&s_hw, 1) != 0) atomic_fetch_add(&s_mixed, 1);
    atomic_fetch_sub(&s_hw, 1);
}
static void *keeper(void *arg)
{
    (void)arg;
    while (!atomic_load(&s_quit)) {
        if (!ov_net_claim(OV_NET_KEEP)) continue;
        atomic_fetch_add(&s_kept, 1);
        if (atomic_exchange(&s_on, true)) atomic_fetch_add(&s_mixed, 1);   /* the last one left it on and nobody saw to it */
        for (int i = 0; i < 100 && ov_net_user() == OV_NET_KEEP; i++) on_radio();
        on_radio();
        for (;;) {                  /* as ov_net_keep_end() */
            ov_net_user_t next = ov_net_user();
            if (next == OV_NET_KEEP || next == OV_NET_FREE) { atomic_store(&s_on, false); ov_net_release(OV_NET_KEEP); break; }
            if (ov_net_hand_over(next)) break;
        }
    }
    return NULL;
}
static void *taker(void *arg)
{
    ov_net_user_t who = *(const ov_net_user_t *)arg;
    /* at least ROUNDS; then until the idle link was taken over once, which chance may put off */
    for (int i = 0; i < ROUNDS || (i < MOST && !atomic_load(&s_taken)); i++) {
        if (!ov_net_claim(who)) continue;
        if (ov_net_keeping()) atomic_fetch_add(&s_taken, 1);
        if (i % 3) while (ov_net_keeping()) sched_yield();
        bool declined = false;      /* one time in three gives up at once: as ov_net_end() */
        while (ov_net_keeping() && !declined) declined = ov_net_decline(who);
        if (declined) continue;
        on_radio();
        atomic_store(&s_on, false);
        if (ov_net_user() != who || ov_net_keeping()) atomic_fetch_add(&s_mixed, 1);
        ov_net_release(who);
    }
    return NULL;
}

static void giving_way(void)
{
    assert(!ov_net_in_use());
    assert(ov_net_claim(OV_NET_KEEP) && ov_net_user() == OV_NET_KEEP && ov_net_keeping() && !ov_net_in_use());
    assert(!ov_net_claim(OV_NET_KEEP));
    assert(ov_net_claim(OV_NET_SCAN) && ov_net_user() == OV_NET_SCAN && ov_net_keeping() && ov_net_in_use());
    assert(!ov_net_claim(OV_NET_MAPS) && !ov_net_claim(OV_NET_KEEP));
    ov_net_release(OV_NET_SCAN);                                /* gave up before the idle link let go */
    assert(ov_net_user() == OV_NET_FREE && ov_net_keeping() && !ov_net_in_use());
    assert(!ov_net_claim(OV_NET_KEEP));                         /* the one before is still there */
    assert(ov_net_claim(OV_NET_MAPS));
    assert(!ov_net_hand_over(OV_NET_SCAN) && !ov_net_decline(OV_NET_SCAN));   /* not the one that asked */
    ov_net_release(OV_NET_KEEP);
    assert(ov_net_user() == OV_NET_MAPS && !ov_net_keeping());
    assert(!ov_net_hand_over(OV_NET_MAPS) && !ov_net_decline(OV_NET_MAPS));   /* nothing left to hand over */
    ov_net_release(OV_NET_MAPS);
    assert(ov_net_claim(OV_NET_KEEP));
    ov_net_release(OV_NET_KEEP);
    assert(ov_net_user() == OV_NET_FREE && !ov_net_keeping());

    static const ov_net_user_t two[] = { OV_NET_MAPS, OV_NET_PHONE };
    pthread_t k, t[2];
    assert(pthread_create(&k, NULL, keeper, NULL) == 0);
    while (!atomic_load(&s_kept)) sched_yield();
    for (int i = 0; i < 2; i++) assert(pthread_create(&t[i], NULL, taker, (void *)&two[i]) == 0);
    for (int i = 0; i < 2; i++) pthread_join(t[i], NULL);
    atomic_store(&s_quit, true);
    pthread_join(k, NULL);
    assert(!atomic_load(&s_mixed) && !atomic_load(&s_on) && atomic_load(&s_taken) > 0 && ov_net_user() == OV_NET_FREE && !ov_net_keeping());
}

/* the radio left on for the idle link: its task takes it back, or the next function gets it without waiting */
static void parking(void)
{
    assert(!ov_net_adopt() && !ov_net_park(OV_NET_MAPS));       /* free */
    assert(ov_net_claim(OV_NET_MAPS) && !ov_net_adopt() && !ov_net_park(OV_NET_SCAN) && ov_net_park(OV_NET_MAPS));
    assert(ov_net_user() == OV_NET_KEEP && !ov_net_keeping() && !ov_net_in_use() && !ov_net_claim(OV_NET_KEEP));
    assert(ov_net_adopt() && ov_net_keeping() && !ov_net_adopt());
    assert(ov_net_claim(OV_NET_SCAN) && !ov_net_park(OV_NET_SCAN));   /* the task has not let go */
    assert(ov_net_hand_over(OV_NET_SCAN) && ov_net_park(OV_NET_SCAN));
    assert(ov_net_claim(OV_NET_TIME) && !ov_net_keeping() && !ov_net_adopt());
    ov_net_release(OV_NET_TIME);
    assert(ov_net_user() == OV_NET_FREE);
}

/* a pause that counts, and frees the radio or gives up at a given one */
typedef struct { int n, free_at, stop_at; } pause_t;
static bool pause_fn(void *arg)
{
    pause_t *p = arg;
    p->n++;
    if (p->n == p->free_at) ov_net_release(OV_NET_SCAN);
    return p->n != p->stop_at;
}

static void waiting(void)
{
    pause_t p = { 0 };
    assert(ov_net_claim_wait(OV_NET_MAPS, 50, pause_fn, &p) && p.n == 0);       /* free: no wait at all */
    ov_net_release(OV_NET_MAPS);

    assert(ov_net_claim(OV_NET_SCAN));
    p = (pause_t){ 0 };
    assert(!ov_net_claim_wait(OV_NET_MAPS, 50, pause_fn, &p) && p.n == 50);     /* never freed */
    p = (pause_t){ .stop_at = 3 };
    assert(!ov_net_claim_wait(OV_NET_MAPS, 50, pause_fn, &p) && p.n == 3);      /* the rider left */
    assert(ov_net_user() == OV_NET_SCAN);
    p = (pause_t){ .free_at = 50 };
    assert(ov_net_claim_wait(OV_NET_MAPS, 50, pause_fn, &p) && p.n == 50);      /* freed at the last moment */
    assert(ov_net_user() == OV_NET_MAPS);
    ov_net_release(OV_NET_MAPS);
}

/* the idle link lent: borrowed by one, and back only when that one has finished */
static void lending(void)
{
    assert(!ov_net_lent() && !ov_net_borrow() && !ov_net_borrow_ok() && ov_net_reclaim());   /* nothing lent */
    ov_net_lend();
    assert(ov_net_lent() && ov_net_borrow() && !ov_net_lent() && !ov_net_borrow() && ov_net_borrow_ok());
    ov_net_give_back();
    assert(ov_net_lent() && !ov_net_borrow_ok() && ov_net_borrow());
    assert(!ov_net_reclaim() && !ov_net_borrow_ok() && !ov_net_reclaim());
    ov_net_give_back();
    assert(!ov_net_lent() && !ov_net_borrow() && ov_net_reclaim());
    ov_net_lend();
    assert(ov_net_reclaim() && !ov_net_borrow());
}

int main(void)
{
    static const ov_net_user_t all[] = { OV_NET_TIME, OV_NET_SCAN, OV_NET_MAPS, OV_NET_PHONE };
    enum { N = sizeof all / sizeof all[0] };

    assert(ov_net_user() == OV_NET_FREE);
    assert(!ov_net_claim(OV_NET_FREE));
    for (int a = 0; a < N; a++) {
        assert(ov_net_claim(all[a]) && ov_net_user() == all[a]);
        for (int b = 0; b < N; b++) {
            assert(!ov_net_claim(all[b]));                 /* the owner itself included */
            if (b != a) ov_net_release(all[b]);            /* not the owner: nothing happens */
            assert(ov_net_user() == all[a]);
        }
        ov_net_release(all[a]);
        assert(ov_net_user() == OV_NET_FREE);
        ov_net_release(all[a]);                            /* twice does no harm */
        assert(ov_net_user() == OV_NET_FREE);
    }

    waiting();
    giving_way();
    parking();
    lending();

    pthread_t t[N];
    for (int i = 0; i < N; i++) assert(pthread_create(&t[i], NULL, task, (void *)&all[i]) == 0);
    for (int i = 0; i < N; i++) pthread_join(t[i], NULL);
    assert(atomic_load(&s_overlaps) == 0 && atomic_load(&s_turns) > 0 && ov_net_user() == OV_NET_FREE);
    puts("ov_net: ok");
    return 0;
}
