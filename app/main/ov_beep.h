/* openvelo: the buzzer behind the nRF. SPDX-License-Identifier: GPL-3.0-or-later
 * Command E2 01 <tone>: found by static reading of the original firmware (see
 * docs/hardware/buzzer.md), never tried on a device. */
#pragma once
#include <stdbool.h>

/* Tone numbers of the original firmware, heard on the device 21/12 (docs/SUONI.md); 5, 10-19, 21, 22 are not used by it;
 * 6 (power on) is played by the device itself, nothing sends it */
enum {
    OV_TONE_CLICK = 0,       /* a touch or a key */
    OV_TONE_PAUSE = 0,       /* pause, resume, auto pause */
    OV_TONE_START = 1,       /* ride started, turns, town sign */
    OV_TONE_ARRIVED = 2,     /* "Sei arrivato" */
    OV_TONE_END = 3,         /* ride ended */
    OV_TONE_MESSAGE = 4,     /* a message from a chat app */
    OV_TONE_LOST = 5,        /* GPS or a sensor lost (the user's choice: the original never used 5) */
    OV_TONE_POWER_OFF = 7,
    OV_TONE_NOTICE = 8,      /* a window or a strip asks for attention; a notification of another app */
    OV_TONE_CALL = 9,
    OV_TONE_OFF_ROUTE = 20,
    OV_TONE_REMIND = 21,     /* time to drink or to eat (the user's choice: the original never used 21) */
    OV_TONE_GPS_FIX = 23,    /* first fix, or the fix is back after "GPS perso" */
};

bool ov_beep_any_on(void);            /* at least one of the three sound settings is on */
bool ov_beep_muted(void);             /* control center: every tone off, the settings stay */
void ov_beep_set_muted(bool on);      /* tones back on: one click says so (if the settings allow any) */
void ov_beep_hush_touch(bool on);     /* no touch click for the tap in progress (the mute tile itself) */
void ov_beep_dark(bool on);           /* "In carica": the unit looks off, so keys, touch and alerts are silent */
void ov_beep_key(void);               /* follows "Suono dei tasti" */
void ov_beep_alert(int tone);         /* follows "Suoni degli avvisi" */
/* the touch driver reports every reading: a tap (not a drag) clicks when the finger leaves */
void ov_beep_touch(bool pressed, int x, int y);
