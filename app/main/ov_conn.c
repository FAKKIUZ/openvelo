/* openvelo: see ov_conn.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdatomic.h>
#include "ov_conn.h"

/* dBm: a level is reached at UP and left below DOWN */
#define FULL_UP   (-60)
#define FULL_DOWN (-65)
#define MID_UP    (-72)
#define MID_DOWN  (-77)

static atomic_bool s_bt, s_wifi;
static atomic_int s_level = OV_CONN_FULL, s_next;   /* s_next: level the last reading asked for, 0 = none */

static int by_up(int dbm) { return dbm >= FULL_UP ? OV_CONN_FULL : dbm >= MID_UP ? OV_CONN_MID : OV_CONN_LOW; }

static int with_margin(int now, int dbm)
{
    int up = by_up(dbm);
    if (up >= now) return up;
    if (now == OV_CONN_FULL && dbm >= FULL_DOWN) return OV_CONN_FULL;
    return dbm >= MID_DOWN ? OV_CONN_MID : OV_CONN_LOW;
}

void ov_conn_bt_link(bool up) { atomic_store(&s_bt, up); }

void ov_conn_wifi_up(int dbm)
{
    atomic_store(&s_next, 0);
    atomic_store(&s_level, by_up(dbm));
    atomic_store(&s_wifi, true);
}

void ov_conn_wifi_down(void) { atomic_store(&s_wifi, false); }

void ov_conn_wifi_signal(int dbm)
{
    if (!atomic_load(&s_wifi)) return;
    int now = atomic_load(&s_level), want = with_margin(now, dbm);
    if (want == now) { atomic_store(&s_next, 0); return; }
    if (atomic_load(&s_next) != want) { atomic_store(&s_next, want); return; }
    atomic_store(&s_next, 0);
    atomic_store(&s_level, want);
}

ov_conn_t ov_conn_bt(bool switch_on) { return !switch_on ? OV_CONN_OFF : atomic_load(&s_bt) ? OV_CONN_FULL : OV_CONN_IDLE; }
ov_conn_t ov_conn_wifi(bool switch_on, bool ride_off)
{
    return !switch_on ? OV_CONN_OFF : atomic_load(&s_wifi) ? (ov_conn_t)atomic_load(&s_level) : ride_off ? OV_CONN_RIDE : OV_CONN_IDLE;
}
