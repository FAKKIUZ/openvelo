/* openvelo: touch pages opened from Home (activity, sensors, routes, history), after the design canvas of 09/12/2026.
 * SPDX-License-Identifier: GPL-3.0-or-later
 * They live on the top layer under the status bar and are created when opened and deleted when closed
 * (no page is kept in RAM). Call with the LVGL lock held. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

void ov_pages_init(void (*start_ride)(void), void (*end_ride)(void));
void ov_pages_open_activity(int profile);
/* from Home: the activity page opens with no route (a route stays only while it is being used) */
void ov_pages_open_activity_fresh(int profile);
/* no ride running: drop the route in use (memory only, no write to the card) */
void ov_pages_forget_route(void);
/* From the map: asks "Rimuovere il percorso?"; on yes the route goes at once, also while riding (the recording goes on) */
void ov_pages_ask_remove_route(void);
void ov_pages_open_sensors(void);
void ov_pages_open_routes(void);
void ov_pages_open_history(void);
void ov_pages_open_goal(void);        /* Allenamento: the goal of the ride */
void ov_pages_open_first_run(void);   /* language, then the personal data */
void ov_pages_open_control_center(void);   /* pulled down from the status bar */
void ov_pages_toggle_control_center(void);   /* the same from a key: a second press closes it */
void ov_pages_open_settings(void);   /* Impostazioni: the list of the design canvas */
void ov_pages_set_usb_cb(void (*cb)(void));   /* the USB disk page of Sistema */
void ov_pages_set_backlight_cb(void (*cb)(void));   /* called after each brightness change */
void ov_pages_open_diagnostics(void);   /* Settings > System > Diagnostics */
void ov_pages_open_pause(void);   /* during a ride: resume, route, sensors, end */
/* While riding: true when a paired sensor that was live has gone away; `out` gets the title for the warning
 * ("Fascia cardio scollegata"). Not riding: forgets what was live. */
bool ov_pages_sensor_lost(bool riding, char *out, unsigned n);
bool ov_pages_active(void);
bool ov_pages_news_open(void);   /* the window of a new version is over Home: the left key closes it */
void ov_pages_close_all(void);
void ov_pages_save_now(void);   /* before the power goes: writes a page change that is still waiting. With the ui lock held */
/* Physical keys while a page is open. Returns true when the key was used (the left key goes back). */
bool ov_pages_key(uint8_t key, uint8_t evt);
