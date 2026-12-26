/* Host test of app/main/ov_keys.c: what a click does on the ride pages, on Home and on the other pages, the settings made
 * from those of an older version, and one question for every hold. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../app/main/board.h"   /* not the one of firmware/ */
#include "config.h"
#include "ov_keys.h"

static app_cfg_t s_cfg;
app_cfg_t *config_get(void) { return &s_cfg; }

static void from(uint8_t left, uint8_t right, uint8_t power)
{
    uint8_t a[OV_KEY_COUNT] = { left, right, power };
    memcpy(s_cfg.key_act, a, sizeof a);
    ov_keys_from_ride(s_cfg.key_act, s_cfg.key_home, s_cfg.key_menu);
}

int main(void)
{
    const uint8_t L = KEY_NEXT_PAGE, R = KEY_RIDE, P = KEY_POWER;

    from(KEYACT_PAGE, KEYACT_PAUSE, KEYACT_LAP);   /* the defaults */
    assert(ov_key_do(L, OV_KEYS_RIDE) == OV_DO_PAGE && ov_key_do(R, OV_KEYS_RIDE) == OV_DO_RIDE && ov_key_do(P, OV_KEYS_RIDE) == OV_DO_LAP);
    assert(ov_key_do(L, OV_KEYS_HOME) == OV_DO_NONE && ov_key_do(R, OV_KEYS_HOME) == OV_DO_RIDE && ov_key_do(P, OV_KEYS_HOME) == OV_DO_SCREEN_OFF);
    assert(ov_key_do(L, OV_KEYS_MENU) == OV_DO_BACK && ov_key_do(R, OV_KEYS_MENU) == OV_DO_RIDE && ov_key_do(P, OV_KEYS_MENU) == OV_DO_SCREEN_OFF);
    assert(ov_key_do(7, OV_KEYS_HOME) == OV_DO_NONE && ov_key_do(KEY_NONE, OV_KEYS_RIDE) == OV_DO_NONE);

    from(KEYACT_LAP, KEYACT_PAGE, KEYACT_PAUSE);   /* the pause on the power key: it starts the ride too */
    assert(ov_key_do(R, OV_KEYS_HOME) == OV_DO_NONE && ov_key_do(P, OV_KEYS_HOME) == OV_DO_RIDE);
    assert(ov_key_do(L, OV_KEYS_MENU) == OV_DO_BACK && ov_key_do(R, OV_KEYS_MENU) == OV_DO_NONE && ov_key_do(P, OV_KEYS_MENU) == OV_DO_RIDE);

    from(KEYACT_PAUSE, KEYACT_LAP, KEYACT_NONE);   /* on the left key: the other pages keep the way back */
    assert(ov_key_do(L, OV_KEYS_HOME) == OV_DO_RIDE && ov_key_do(L, OV_KEYS_MENU) == OV_DO_BACK);

    s_cfg.key_home[OV_KEY_LEFT] = KEYHOME_CENTER;
    s_cfg.key_menu[OV_KEY_LEFT] = KEYMENU_HOME;
    assert(ov_key_do(L, OV_KEYS_HOME) == OV_DO_CENTER && ov_key_do(L, OV_KEYS_MENU) == OV_DO_HOME);
    s_cfg.key_act[0] = s_cfg.key_home[0] = s_cfg.key_menu[0] = 200;   /* a value of a newer firmware */
    for (int p = OV_KEYS_RIDE; p <= OV_KEYS_MENU; p++) assert(ov_key_do(L, (ov_key_place_t)p) == OV_DO_NONE);

    ov_key_hold_t h = { 0 };
    assert(ov_key_hold(&h, KEY_EVT_LONG_START, true));    /* while the key is still down */
    assert(!ov_key_hold(&h, KEY_EVT_LONG_START, true));   /* repeated by the nRF; the question may have gone meanwhile */
    assert(!ov_key_hold(&h, KEY_EVT_LONG_RELEASE, true));
    assert(ov_key_hold(&h, KEY_EVT_LONG_START, true));    /* the next hold asks again */
    assert(!ov_key_hold(&h, KEY_EVT_CLICK, true));        /* its release was lost */
    assert(ov_key_hold(&h, KEY_EVT_LONG_RELEASE, true));  /* no long-press frame came */
    assert(!ov_key_hold(&h, KEY_EVT_LONG_START, false));  /* nothing to ask now... */
    assert(ov_key_hold(&h, KEY_EVT_LONG_START, true));    /* ...but the key is still down when there is */
    assert(!ov_key_hold(&h, KEY_EVT_LONG_RELEASE, false) && !h.asked);

    puts("test_ov_keys: ok");
    return 0;
}
