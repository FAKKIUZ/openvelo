/* openvelo: power saving, screen off and automatic power off. SPDX-License-Identifier: GPL-3.0-or-later
 * The screen goes off (black cover + backlight off) after a while without touches or keys, never while riding; the first
 * touch or key only wakes it. With no ride at all the device powers off after a longer idle time. Call with the LVGL lock held. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* screen(on): switch the backlight; off(): power the device off; busy(): true when idle time must not count (USB disk). */
void ov_power_init(void (*screen)(bool on), void (*off)(void), bool (*busy)(void));
bool ov_power_asleep(void);
void ov_power_wake(void);
void ov_power_sleep(void);   /* screen off now, on request: not while riding, nor when busy() */
