/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/ui_port.h
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (ui_lock_for()); see UPSTREAM.md. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

esp_err_t ui_port_init(void);

/* Hold this around any lv_* call made outside the LVGL task. Recursive. */
void ui_lock(void);
bool ui_lock_for(uint32_t ms);   /* false: not free in time, do not unlock */
void ui_unlock(void);

/* Last raw touch point (screen coordinates) and whether a finger is down. */
bool ui_port_touch_state(int16_t *x, int16_t *y);
/* Simulate a finger at (x, y) for hold_ms (developer console). */
void ui_port_inject_touch(int16_t x, int16_t y, uint32_t hold_ms);
void ui_port_inject_swipe(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint32_t ms);
