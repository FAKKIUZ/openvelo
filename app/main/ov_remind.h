/* openvelo: reminders to drink and to eat, every so many minutes of riding. Only when: no screen, no sound, no
 * settings here. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { OV_REMIND_DRINK, OV_REMIND_EAT, OV_REMIND_COUNT } ov_remind_kind_t;
#define OV_REMIND_BIT(kind) (1u << (kind))
#define OV_REMIND_BACK_MS 1000u   /* a smaller step back of the time is a pause that begins, not another ride */

typedef struct {
    bool on;                               /* a ride is open */
    uint8_t every_min[OV_REMIND_COUNT];    /* the settings the count was started with */
    uint8_t due;                           /* OV_REMIND_BIT of those over and not shown yet */
    uint32_t last_ms;                      /* moving time of the last call */
    uint32_t since_ms[OV_REMIND_COUNT];    /* moving time the count started from */
} ov_remind_t;                             /* all zero to begin with */

/* Once a second. `ride`: a ride is open, also in a pause; `moving_ms`: its time without the pauses; `every_min`: 0 = off;
 * `can_show`: nothing more important is on the screen. Returns the OV_REMIND_BIT to show now, once each time: those that
 * are over while !can_show wait and come together. The count goes on from when a reminder was over, not from when it was
 * shown, so that 15 and 45 minutes keep meeting. It starts again when its setting changes, and from the first call in a
 * ride, also one recovered after a power-off. */
unsigned ov_remind_step(ov_remind_t *r, bool ride, uint32_t moving_ms, const uint8_t every_min[OV_REMIND_COUNT], bool can_show);

/* The directions come first: a turn within 200 m (`turn_m`, < 0 = none) and the way back to the route. But in a town there
 * is always a turn, and a way back can be long: after OV_REMIND_WAIT_S (`waited`) only a turn within 50 m. */
#define OV_REMIND_WAIT_S 60
#define OV_REMIND_TURN_M 200.0f
#define OV_REMIND_NEAR_M 50.0f
bool ov_remind_clear(float turn_m, bool way_back, bool waited);
