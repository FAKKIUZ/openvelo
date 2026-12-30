/* Host test of app/main/ov_beep.c: the mute flag silences keys, touch and alerts, the three settings are kept.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "config.h"
#include "nrf_link.h"
#include "ov_beep.h"

static app_cfg_t s_cfg;
static int s_sent, s_saved;

app_cfg_t *config_get(void) { return &s_cfg; }
esp_err_t config_save(void) { s_saved++; return 0; }
esp_err_t nrf_link_send_ctrl(uint8_t type, uint8_t grp, uint8_t id, uint8_t val) { (void)type; (void)grp; (void)id; (void)val; s_sent++; return 0; }

static int count(void (*f)(void))
{
    s_sent = 0;
    f();
    return s_sent;
}
static void key(void) { ov_beep_key(); }
static void alert(void) { ov_beep_alert(OV_TONE_NOTICE); }
static void tap(void) { ov_beep_touch(true, 10, 10); ov_beep_touch(false, 10, 10); }

/* the numbers are the tones of the original firmware, heard on the device: do not renumber */
_Static_assert(OV_TONE_CLICK == 0 && OV_TONE_PAUSE == 0 && OV_TONE_START == 1 && OV_TONE_ARRIVED == 2 && OV_TONE_END == 3 &&
               OV_TONE_MESSAGE == 4 && OV_TONE_LOST == 5 && OV_TONE_POWER_OFF == 7 && OV_TONE_NOTICE == 8 &&
               OV_TONE_CALL == 9 && OV_TONE_OFF_ROUTE == 20 && OV_TONE_REMIND == 21 && OV_TONE_GPS_FIX == 23, "tone numbers");

int main(void)
{
    s_cfg.sound_keys = s_cfg.sound_system = s_cfg.sound_touch = 1;
    assert(count(key) == 1 && count(alert) == 1 && count(tap) == 1);

    ov_beep_set_muted(true);
    assert(ov_beep_muted() && s_saved == 1);
    assert(count(key) == 0 && count(alert) == 0 && count(tap) == 0);
    assert(s_cfg.sound_keys && s_cfg.sound_system && s_cfg.sound_touch);   /* the settings stay */

    s_sent = 0;
    ov_beep_set_muted(false);
    assert(!ov_beep_muted() && s_saved == 2);
    assert(s_sent == 1);   /* one click: the tones are back */
    assert(count(key) == 1 && count(alert) == 1 && count(tap) == 1);

    s_cfg.sound_keys = 0;   /* the settings still decide when not muted */
    assert(count(key) == 0 && count(alert) == 1);

    ov_beep_hush_touch(true);   /* the tap on the mute tile itself */
    assert(count(tap) == 0);
    ov_beep_hush_touch(false);
    assert(count(tap) == 1);
    s_cfg.sound_keys = 1;
    ov_beep_dark(true);   /* "In carica": silent, the settings stay */
    assert(count(key) == 0 && count(alert) == 0 && count(tap) == 0);
    ov_beep_dark(false);
    assert(count(key) == 1 && count(alert) == 1 && count(tap) == 1);
    /* every setting off: nothing to mute, and no confirmation click */
    s_cfg.sound_keys = s_cfg.sound_system = s_cfg.sound_touch = 0;
    assert(!ov_beep_any_on());
    ov_beep_set_muted(true);
    s_sent = 0;
    ov_beep_set_muted(false);
    assert(s_sent == 0);
    s_cfg.sound_touch = 1;
    assert(ov_beep_any_on());
    puts("test_ov_beep: ok");
    return 0;
}
