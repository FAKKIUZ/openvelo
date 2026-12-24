/* openvelo: see ov_net.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdatomic.h>
#include "ov_net.h"

/* the user, plus KEEPER while the task that keeps the idle link has not let go of the radio yet: one value, so that nobody
 * ever sees one without the other */
#define KEEPER 0x100
static atomic_int s_state = OV_NET_FREE;

static ov_net_user_t user_of(int v) { return (ov_net_user_t)(v & ~KEEPER); }

bool ov_net_claim(ov_net_user_t who)
{
    if (who == OV_NET_FREE) return false;
    int now = OV_NET_FREE;
    if (who == OV_NET_KEEP) return atomic_compare_exchange_strong(&s_state, &now, OV_NET_KEEP | KEEPER);
    now = atomic_load(&s_state);
    do {
        if (user_of(now) != OV_NET_FREE && user_of(now) != OV_NET_KEEP) return false;
    } while (!atomic_compare_exchange_weak(&s_state, &now, (int)who | (now & KEEPER)));
    return true;
}

bool ov_net_claim_wait(ov_net_user_t who, int tries, bool (*pause)(void *arg), void *arg)
{
    while (!ov_net_claim(who))
        if (tries-- <= 0 || !pause(arg)) return false;
    return true;
}

void ov_net_release(ov_net_user_t who)
{
    int now = atomic_load(&s_state), next;
    do {
        if (who == OV_NET_KEEP) next = user_of(now) == OV_NET_KEEP ? OV_NET_FREE : (int)user_of(now);
        else if (user_of(now) == who) next = now & KEEPER;
        else return;
    } while (!atomic_compare_exchange_weak(&s_state, &now, next));
}

bool ov_net_park(ov_net_user_t who)
{
    int now = (int)who;
    return atomic_compare_exchange_strong(&s_state, &now, OV_NET_KEEP);
}

bool ov_net_adopt(void)
{
    int now = OV_NET_KEEP;
    return atomic_compare_exchange_strong(&s_state, &now, OV_NET_KEEP | KEEPER);
}

bool ov_net_hand_over(ov_net_user_t to)
{
    int now = (int)to | KEEPER;
    return atomic_compare_exchange_strong(&s_state, &now, (int)to);
}

bool ov_net_decline(ov_net_user_t who)
{
    int now = (int)who | KEEPER;
    return atomic_compare_exchange_strong(&s_state, &now, KEEPER);
}

ov_net_user_t ov_net_user(void) { return user_of(atomic_load(&s_state)); }
bool ov_net_in_use(void)
{
    ov_net_user_t u = ov_net_user();
    return u != OV_NET_FREE && u != OV_NET_KEEP;
}

bool ov_net_keeping(void) { return atomic_load(&s_state) & KEEPER; }

/* the idle link lent; WANTED: in use, and its task wants it back */
enum { NOT_LENT, LENT, USED, WANTED };
static atomic_int s_lent = NOT_LENT;

static bool lent_from(int from, int to) { return atomic_compare_exchange_strong(&s_lent, &from, to); }

void ov_net_lend(void) { atomic_store(&s_lent, LENT); }
bool ov_net_reclaim(void)
{
    if (lent_from(USED, WANTED)) return false;
    return lent_from(LENT, NOT_LENT) || atomic_load(&s_lent) == NOT_LENT;
}
bool ov_net_lent(void) { return atomic_load(&s_lent) == LENT; }
bool ov_net_borrow(void) { return lent_from(LENT, USED); }
bool ov_net_borrow_ok(void) { return atomic_load(&s_lent) == USED; }
void ov_net_give_back(void)
{
    if (!lent_from(USED, LENT)) atomic_store(&s_lent, NOT_LENT);
}
