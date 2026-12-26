/* openvelo: what a key frame does, screen by screen. SPDX-License-Identifier: GPL-3.0-or-later
 * The same code runs in the firmware (main.c) and in the PC simulator; what only the device can do is passed in. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    void (*power_off)(void);
    void (*end_ride)(void);
    void (*start_clean)(void);   /* a ride is about to start from Home: forgets the route; may be NULL */
    bool (*usb_active)(void);    /* USB drive mode; NULL: never */
    void (*usb_leave)(void);     /* leaves it with a restart; needed with usb_active */
} ov_keyflow_ops_t;

/* key: KEY_* of board.h, evt: KEY_EVT_*. One task only: a hold is remembered from one frame to the next. */
void ov_keyflow(const ov_keyflow_ops_t *ops, uint8_t key, uint8_t evt);
