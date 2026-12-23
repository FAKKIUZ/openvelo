/* openvelo: see ov_net.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdatomic.h>
#include "ov_net.h"

static atomic_int s_user = OV_NET_FREE;

bool ov_net_claim(ov_net_user_t who)
{
    int none = OV_NET_FREE;
    return who != OV_NET_FREE && atomic_compare_exchange_strong(&s_user, &none, who);
}

bool ov_net_claim_wait(ov_net_user_t who, int tries, bool (*pause)(void *arg), void *arg)
{
    while (!ov_net_claim(who))
        if (tries-- <= 0 || !pause(arg)) return false;
    return true;
}

void ov_net_release(ov_net_user_t who)
{
    int mine = who;
    atomic_compare_exchange_strong(&s_user, &mine, OV_NET_FREE);
}

ov_net_user_t ov_net_user(void) { return (ov_net_user_t)atomic_load(&s_user); }
