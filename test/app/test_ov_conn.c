/* Host test of app/main/ov_conn.c: switch and link give the icon state, the Wi-Fi level needs two readings that agree and
 * does not flicker around a limit. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "ov_conn.h"

static ov_conn_t twice(int dbm)
{
    ov_conn_wifi_signal(dbm);
    ov_conn_wifi_signal(dbm);
    return ov_conn_wifi(true, false);
}

int main(void)
{
    /* Bluetooth */
    assert(ov_conn_bt(false) == OV_CONN_OFF && ov_conn_bt(true) == OV_CONN_IDLE);
    ov_conn_bt_link(true);
    assert(ov_conn_bt(true) == OV_CONN_FULL && ov_conn_bt(false) == OV_CONN_OFF);
    ov_conn_bt_link(false);
    assert(ov_conn_bt(true) == OV_CONN_IDLE);

    /* Wi-Fi: switch and link; readings without a link count for nothing */
    assert(ov_conn_wifi(false, false) == OV_CONN_OFF && ov_conn_wifi(true, false) == OV_CONN_IDLE);
    assert(twice(-50) == OV_CONN_IDLE);
    ov_conn_wifi_up(0);
    assert(ov_conn_wifi(true, false) == OV_CONN_FULL && ov_conn_wifi(false, false) == OV_CONN_OFF);
    ov_conn_wifi_down();
    assert(ov_conn_wifi(true, false) == OV_CONN_IDLE);

    /* the first level is taken at once, at the exact limits */
    ov_conn_wifi_up(-60); assert(ov_conn_wifi(true, false) == OV_CONN_FULL);
    ov_conn_wifi_up(-61); assert(ov_conn_wifi(true, false) == OV_CONN_MID);
    ov_conn_wifi_up(-72); assert(ov_conn_wifi(true, false) == OV_CONN_MID);
    ov_conn_wifi_up(-73); assert(ov_conn_wifi(true, false) == OV_CONN_LOW);
    ov_conn_wifi_up(-99); assert(ov_conn_wifi(true, false) == OV_CONN_LOW);

    /* down only below the lower limit, up only at the upper one */
    ov_conn_wifi_up(-55);
    assert(twice(-65) == OV_CONN_FULL && twice(-66) == OV_CONN_MID);
    assert(twice(-61) == OV_CONN_MID && twice(-77) == OV_CONN_MID && twice(-78) == OV_CONN_LOW);
    assert(twice(-73) == OV_CONN_LOW && twice(-72) == OV_CONN_MID && twice(-60) == OV_CONN_FULL);
    assert(twice(-90) == OV_CONN_LOW && twice(-40) == OV_CONN_FULL);   /* two steps at once */

    /* one odd reading changes nothing, also when they alternate */
    ov_conn_wifi_signal(-90); assert(ov_conn_wifi(true, false) == OV_CONN_FULL);
    ov_conn_wifi_signal(-50);
    ov_conn_wifi_signal(-90); assert(ov_conn_wifi(true, false) == OV_CONN_FULL);
    ov_conn_wifi_signal(-70); assert(ov_conn_wifi(true, false) == OV_CONN_FULL);
    ov_conn_wifi_signal(-70); assert(ov_conn_wifi(true, false) == OV_CONN_MID);

    /* a new link forgets the pending reading */
    ov_conn_wifi_signal(-90);
    ov_conn_wifi_up(-70);
    ov_conn_wifi_signal(-90); assert(ov_conn_wifi(true, false) == OV_CONN_MID);
    /* a ride: barred only with the switch on and no link; the level is not lost */
    assert(ov_conn_wifi(true, true) == OV_CONN_MID && ov_conn_wifi(false, true) == OV_CONN_OFF);
    ov_conn_wifi_down();
    assert(ov_conn_wifi(true, true) == OV_CONN_RIDE && ov_conn_wifi(false, true) == OV_CONN_OFF);
    assert(ov_conn_wifi(true, false) == OV_CONN_IDLE);
    puts("test_ov_conn: ok");
    return 0;
}
