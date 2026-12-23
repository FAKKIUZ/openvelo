/* Host test of app/main/ov_net.c: one user of the radio at a time, only the owner gives it back, and tasks that ask
 * together never get it together. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include "ov_net.h"

#define ROUNDS 20000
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

    pthread_t t[N];
    for (int i = 0; i < N; i++) assert(pthread_create(&t[i], NULL, task, (void *)&all[i]) == 0);
    for (int i = 0; i < N; i++) pthread_join(t[i], NULL);
    assert(atomic_load(&s_overlaps) == 0 && atomic_load(&s_turns) > 0 && ov_net_user() == OV_NET_FREE);
    puts("ov_net: ok");
    return 0;
}
