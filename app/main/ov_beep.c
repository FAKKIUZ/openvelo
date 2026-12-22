/* openvelo: the buzzer behind the nRF. SPDX-License-Identifier: GPL-3.0-or-later */
#include "ov_beep.h"
#include "config.h"
#include "nrf_link.h"

#define NRF_SET  2   /* frame type of a command */

bool ov_beep_any_on(void)
{
    const app_cfg_t *c = config_get();
    return c->sound_keys || c->sound_touch || c->sound_system;
}

bool ov_beep_muted(void) { return config_get()->sound_muted != 0; }

void ov_beep_set_muted(bool on)
{
    config_get()->sound_muted = on;
    config_save();
    if (!on && ov_beep_any_on()) nrf_link_send_ctrl(NRF_SET, 0x01, OV_TONE_CLICK, 0);
}

static bool s_hush, s_dark;
void ov_beep_hush_touch(bool on) { s_hush = on; }
void ov_beep_dark(bool on) { s_dark = on; }

void ov_beep_key(void)
{
    if (!s_dark && !ov_beep_muted() && config_get()->sound_keys) nrf_link_send_ctrl(NRF_SET, 0x01, OV_TONE_CLICK, 0);
}

void ov_beep_alert(int tone)
{
    if (!s_dark && !ov_beep_muted() && config_get()->sound_system) nrf_link_send_ctrl(NRF_SET, 0x01, (uint8_t)tone, 0);
}

void ov_beep_touch(bool pressed, int x, int y)
{
    static bool down, moved;
    static int x0, y0;
    if (pressed) {
        if (!down) { x0 = x; y0 = y; moved = false; }
        else if (x - x0 > 12 || x0 - x > 12 || y - y0 > 12 || y0 - y > 12) moved = true;
    } else if (down && !moved) {
        if (!s_hush && !s_dark && !ov_beep_muted() && config_get()->sound_touch) nrf_link_send_ctrl(NRF_SET, 0x01, OV_TONE_CLICK, 0);
    }
    down = pressed;
}
