/* openvelo: see ov_keys.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include "board.h"
#include "config.h"
#include "ov_keys.h"

ov_key_do_t ov_key_do(uint8_t key, ov_key_place_t place)
{
    static const uint8_t ride[KEYACT_COUNT] = { OV_DO_NONE, OV_DO_PAGE, OV_DO_RIDE, OV_DO_LAP };
    static const uint8_t home[KEYHOME_COUNT] = { OV_DO_NONE, OV_DO_RIDE, OV_DO_SCREEN_OFF, OV_DO_CENTER };
    static const uint8_t menu[KEYMENU_COUNT] = { OV_DO_NONE, OV_DO_BACK, OV_DO_HOME, OV_DO_RIDE, OV_DO_SCREEN_OFF };
    const app_cfg_t *c = config_get();
    int k;
    if (key == KEY_NEXT_PAGE) k = OV_KEY_LEFT;
    else if (key == KEY_RIDE) k = OV_KEY_RIGHT;
    else if (key == KEY_POWER) k = OV_KEY_POWER;
    else return OV_DO_NONE;
    if (place == OV_KEYS_HOME) return c->key_home[k] < KEYHOME_COUNT ? home[c->key_home[k]] : OV_DO_NONE;
    if (place == OV_KEYS_MENU) return c->key_menu[k] < KEYMENU_COUNT ? menu[c->key_menu[k]] : OV_DO_NONE;
    return c->key_act[k] < KEYACT_COUNT ? ride[c->key_act[k]] : OV_DO_NONE;
}

void ov_keys_from_ride(const uint8_t ride[OV_KEY_COUNT], uint8_t home[OV_KEY_COUNT], uint8_t menu[OV_KEY_COUNT])
{
    for (int k = 0; k < OV_KEY_COUNT; k++) {
        bool start = ride[k] == KEYACT_PAUSE;
        home[k] = start ? KEYHOME_START : k == OV_KEY_POWER ? KEYHOME_SCREEN_OFF : KEYHOME_NONE;
        menu[k] = k == OV_KEY_LEFT ? KEYMENU_BACK : start ? KEYMENU_START : k == OV_KEY_POWER ? KEYMENU_SCREEN_OFF : KEYMENU_NONE;
    }
}

bool ov_key_hold(ov_key_hold_t *h, uint8_t evt, bool can)
{
    bool ask = !h->asked && can && (evt == KEY_EVT_LONG_START || evt == KEY_EVT_LONG_RELEASE);   /* the release: no long-press frame came */
    if (evt == KEY_EVT_LONG_START) h->asked = h->asked || ask;
    else h->asked = false;   /* released; a click: the release was lost */
    return ask;
}
