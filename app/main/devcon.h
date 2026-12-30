/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/devcon.h
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (no write or delete commands); see UPSTREAM.md. */
#pragma once
#include <stdint.h>
#include "esp_err.h"

/* Developer console on the USB-Serial-JTAG port (the normal log console). Compiled only with -DOV_DEVCON; in a
 * normal build devcon_init and devcon_mirror do nothing.
 * No command writes, renames or deletes files or talks raw to the nRF.
 * Line commands:
 *   key <idx> <evt>   inject a button event (evt 1 click, 4 hold, 5 release)
 *   tap <x> <y>       inject a touch tap at screen coordinates
 *   shot              dump the screen as hex rows ("SHOT 240 320" .. "SHOT_END")
 *   spd <kmh>         feed one speed sample to the auto-pause logic
 *   ls [dir]          list a directory (default openvelo/): "name size" .. "LS_END"
 *   get <path>        dump a file as hex rows ("FILE <size>", 'F'.., "FILE_END")
 *   pos <lat> <lon>   centre the map page on this position instead of the GPS ("pos" alone: back to GPS)
 *   zoom <z>          map zoom level (10..17)
 *   nmea <sentence>   feed a NMEA sentence to the GPS parser (the receiver is muted until "nmea off")
 *   shift <front> <rear> [ftot] [rtot]  feed a synthetic ANT+ shifting page (gears are 1-based,
 *                     0 = that end is absent; "shift off" forgets the drivetrain)
 *   di2 <front> <rear> [batt%]      feed a synthetic Shimano Di2 page 0
 *   di2 speeds <ftot> <rtot>        feed a synthetic Di2 page 0x11 (the gear counts)
 *   heap              print free heap
 *   route bench       time the fixed searches of the router (ov_routeprobe.c): "ROUTE_START" .. "ROUTE_END"
 *   route <lat> <lon> <lat> <lon> [profile 0-3]   time one search
 *   ble on|off|(none) Bluetooth (only with OV_BLE, docs/NOTIFICHE.md): start, stop, state + heap
 * The host script of the original project (tools/devcon.py) is not in this repository: send the lines and read the replies
 * on the serial port yourself. */

typedef void (*devcon_key_cb_t)(uint8_t key, uint8_t evt);
esp_err_t devcon_init(devcon_key_cb_t key_cb);

/* Called by the display flush: keeps a copy of the frame for `shot` (only in a build with -DOV_SCREEN_MIRROR). */
void devcon_mirror(int x1, int y1, int x2, int y2, const void *px);
