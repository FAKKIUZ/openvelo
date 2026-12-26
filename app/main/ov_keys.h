/* openvelo: what a short press of each physical key does. SPDX-License-Identifier: GPL-3.0-or-later
 * Three keys on the CC700 Pro: left (bottom edge), right (bottom edge), power (top edge). Each has one action on the ride
 * pages, one on Home and one on every other page. The holds are fixed: power = switch off, right = end the ride.
 * No drivers here (keys-test). */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Stored in the settings: new actions go last, before the count. */
typedef enum { KEYACT_NONE, KEYACT_PAGE, KEYACT_PAUSE, KEYACT_LAP, KEYACT_COUNT } ov_key_action_t;
typedef enum { KEYHOME_NONE, KEYHOME_START, KEYHOME_SCREEN_OFF, KEYHOME_CENTER, KEYHOME_COUNT } ov_key_home_t;
typedef enum { KEYMENU_NONE, KEYMENU_BACK, KEYMENU_HOME, KEYMENU_START, KEYMENU_SCREEN_OFF, KEYMENU_COUNT } ov_key_menu_t;
enum { OV_KEY_LEFT, OV_KEY_RIGHT, OV_KEY_POWER, OV_KEY_COUNT };

typedef enum { OV_KEYS_RIDE, OV_KEYS_HOME, OV_KEYS_MENU } ov_key_place_t;
typedef enum { OV_DO_NONE, OV_DO_PAGE, OV_DO_RIDE /* start, or pause */, OV_DO_LAP, OV_DO_SCREEN_OFF, OV_DO_CENTER, OV_DO_BACK, OV_DO_HOME } ov_key_do_t;

/* what a click of a board key index (KEY_* of board.h) does there; OV_DO_NONE for a key that is not one of the three */
ov_key_do_t ov_key_do(uint8_t key, ov_key_place_t place);

/* The actions on Home and on the other pages for settings that only had those of the ride (version 45): as the keys worked
 * until then, and the power key, which did nothing there, switches the screen off. */
void ov_keys_from_ride(const uint8_t ride[OV_KEY_COUNT], uint8_t home[OV_KEY_COUNT], uint8_t menu[OV_KEY_COUNT]);

/* A held key asks its question once, while it is still down: the nRF repeats the long-press frame until the release. */
typedef struct { bool asked; } ov_key_hold_t;
/* evt: KEY_EVT_*; can: the question may be asked now. Returns true when it must be asked. */
bool ov_key_hold(ov_key_hold_t *h, uint8_t evt, bool can);
