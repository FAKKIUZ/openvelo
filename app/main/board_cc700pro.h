/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/board_cc700pro.h
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (left key changes page); see UPSTREAM.md. */
/*
 * Geoid CC700 Pro board definition: the C606 Pro's pins, 8-bit panel bus,
 * octal PSRAM and keys (board_c606pro.h), with the plain C606's ST7789 init
 * and GPIO43/44 driven high.
 *
 * From its vendor firmware CC700Pro_V1.712 (Apr 2 2026) and the running
 * device: the pin map read live from the GPIO matrix / IO_MUX over JTAG
 * matches board_c606pro.h + board.h; the panel init sends the init sequence
 * of the Magene C606 (a different product, not this device) byte for byte; the
 * C606 Pro's gamma tables are not used. See upstream c606-oss docs/HARDWARE.md,
 * "Geoid CC700 Pro".
 */
#pragma once

#define BOARD_NAME           "CC700 Pro"
#define LCD_ST7789_INIT_PRO  0    /* the C606's init table */
#include "board_c606pro.h"

/* openvelo: the two DMA draw buffers live in internal RAM; 30 lines each (not 60) free 29 KB for the Wi-Fi driver. */
#undef LCD_BUF_LINES
#define LCD_BUF_LINES        30

/* openvelo: what a click of the three keys does is a setting, see ov_keys.h; KEY_NEXT_PAGE is only the name of the left
 * one, and no key is reserved to the manual lap. That index 1 is the left key is not verified on the device. */
#undef KEY_NEXT_PAGE
#define KEY_NEXT_PAGE        1
#undef KEY_LAP
#define KEY_LAP              KEY_NONE

/* The vendor firmware leaves GPIO43/44 (default UART0 pins) as plain
 * outputs driven high; mirror that before LCD init. The C606 / C706 vendor
 * builds do the same only on an NVS HW-variant flag. */
#define LCD_AUX_HIGH_MASK    ((1ULL << 43) | (1ULL << 44))
