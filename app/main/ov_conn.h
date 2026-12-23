/* openvelo: what the Bluetooth and Wi-Fi icons of the status bar show (docs/guide/user-guide.md, "Status bar icons").
 * The radio tasks report the link here and the screen reads it once a second: plain atomic values, no LVGL and no lock,
 * so the setters are safe from any task. Pure C (tested on the PC). SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>

typedef enum {
    OV_CONN_OFF,       /* the switch is off: no icon */
    OV_CONN_IDLE,      /* on, nothing connected: grey */
    OV_CONN_RIDE,      /* Wi-Fi only: on, but kept off by the ride: grey, barred */
    OV_CONN_LOW,       /* Wi-Fi connected, one arc */
    OV_CONN_MID,       /* two arcs */
    OV_CONN_FULL,      /* three arcs; Bluetooth connected */
} ov_conn_t;

/* a phone is connected and the link is encrypted with the pairing code (a bare connection can be any device nearby) */
void ov_conn_bt_link(bool up);
/* joined a network. dbm: its signal, 0 = not known, or a phone on our own network: full */
void ov_conn_wifi_up(int dbm);
void ov_conn_wifi_down(void);
/* a later reading; the level changes only after two readings that agree, with a margin between up and down */
void ov_conn_wifi_signal(int dbm);

ov_conn_t ov_conn_bt(bool switch_on);
ov_conn_t ov_conn_wifi(bool switch_on, bool ride_off);   /* ride_off: a ride or its pause keeps the radio off; a link still up shows its arcs */

/* station side, in ov_conn_esp.c (not in the simulator): the same with the signal read from the radio */
void ov_conn_sta_up(void);
void ov_conn_sta_poll(void);   /* call often while connected: reads the signal every 5 s */
