/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/main.c (on_key)
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * openvelo: taken out of main.c and changed; see ov_keyflow.h and UPSTREAM.md. */
#include "board.h"
#include "esp_timer.h"
#include "ov_beep.h"
#include "ov_keyflow.h"
#include "ov_keys.h"
#include "ov_pages.h"
#include "ride.h"
#include "trip.h"
#include "ui.h"

static void manual_lap(void)
{
    if (ride_mode() != RIDE_IDLE) ui_show_lap(trip_lap_manual());
}

void ov_keyflow(const ov_keyflow_ops_t *ops, uint8_t key, uint8_t evt)
{
    const bool usb = ops->usb_active && ops->usb_active();
    /* nothing happens unseen under the logo; a held power key still asks to switch off, and that question (drawn over the logo) takes keys */
    if (ui_boot_active() && ui_popup_active() != UI_POPUP_POWER && key != KEY_USB_EXIT && !(key == KEY_POWER && evt == KEY_EVT_LONG_RELEASE)) return;
    static ov_key_hold_t power_hold, ride_hold_key;
    if (evt == KEY_EVT_CLICK) {   /* the release of a hold before this click was lost */
        if (key == KEY_POWER) ov_key_hold(&power_hold, evt, false);
        if (key == KEY_RIDE) ov_key_hold(&ride_hold_key, evt, false);
    }
    if (ui_key_wake(key, evt)) {   /* the screen was off: this press only wakes it */
        if (key == KEY_RIDE && evt == KEY_EVT_LONG_START) ride_hold_key.asked = true;   /* the whole hold, not its first frame only */
        return;
    }
    ui_key_event(key, evt);
    if (evt == KEY_EVT_CLICK) ov_beep_key();
    if (key == KEY_USB_EXIT && evt == KEY_EVT_LONG_RELEASE && usb) {
        ops->usb_leave();   /* restores USB-Serial-JTAG, then reboots */
        return;
    }
    if (key == KEY_POWER && (evt == KEY_EVT_LONG_START || evt == KEY_EVT_LONG_RELEASE)) {
        /* long press on the power key -> confirmation popup. It opens while the key is still held (the first
         * long-press frame from the nRF), not on release; the release that follows only closes the gesture.
         * Holding the key also makes the nRF start its IMU/baro/RTC stream (it does that as part of its own
         * power-on gesture), so after a USB/software reset one hold + cancel re-enables temperature. */
        if (evt == KEY_EVT_LONG_START && esp_timer_get_time() < 6000000) power_hold.asked = true;   /* the hold that switched the unit on: no question until the key is released */
        if (ov_key_hold(&power_hold, evt, ui_popup_active() == UI_POPUP_NONE)) ui_show_power_popup();
        return;
    }
    if (key == KEY_RIDE && evt != KEY_EVT_CLICK) {   /* held: "end the ride?", as for the power key while it is still down */
        bool can = ride_mode() != RIDE_IDLE && ui_popup_active() == UI_POPUP_NONE && !usb && !ui_summary_active() &&
                   !(ui_menu_active() && ui_menu_key(key, evt));   /* a page may keep the key for itself */
        if (ov_key_hold(&ride_hold_key, evt, can)) ui_show_end_ride_popup();
        return;
    }
    ui_popup_t popup = ui_popup_active();
    if (popup == UI_POPUP_RECOVER || popup == UI_POPUP_BTPAIR) return;   /* only a touch answers: a key must not throw the question away */
    if (popup != UI_POPUP_NONE) {
        /* the key that opened the popup confirms, anything else cancels */
        if (evt == KEY_EVT_CLICK) {
            ui_hide_popup();
            if (popup == UI_POPUP_POWER && key == KEY_POWER) ops->power_off();
            if (popup == UI_POPUP_END_RIDE && key == KEY_RIDE) ops->end_ride();
            if (popup == UI_POPUP_MOVING && key == KEY_RIDE) ride_resume();
        }
        return;
    }
    if (usb) {
        return;   /* only the holds above are meaningful in USB mode */
    }
    if (ui_summary_active()) {
        if (evt == KEY_EVT_CLICK) ui_hide_summary();
        return;
    }
    if (ui_menu_active() && ui_menu_key(key, evt)) {
        return;   /* settings menu: KEY_MENU_UP / DOWN / SELECT / BACK */
    }
    if (evt != KEY_EVT_CLICK) {
        return;
    }
    /* roles may share a key (C706: lap = click on the power key), so no switch */
    ov_key_place_t place = ov_pages_active() ? OV_KEYS_MENU : ride_mode() == RIDE_IDLE ? OV_KEYS_HOME : OV_KEYS_RIDE;
    switch (ov_key_do(key, place)) {           /* set in Settings > Buttons; back and Home are done by ui_menu_key() */
    case OV_DO_RIDE:                               /* start; during a ride: pause and mini menu */
        if (ride_mode() == RIDE_IDLE) {
            if (!ov_pages_active() && ops->start_clean) ops->start_clean();   /* from Home the key starts clean; from a page the route chosen there stays */
            ride_toggle();
        } else ui_open_mini();
        break;
    case OV_DO_LAP: manual_lap(); break;
    case OV_DO_PAGE: ui_next_page(); break;
    case OV_DO_SCREEN_OFF: ui_screen_off(); break;
    case OV_DO_CENTER: ui_control_center(); break;
    default: break;
    }
    if (key == KEY_LAP) manual_lap();
    if (key == KEY_PREV_PAGE) ui_prev_page();
}

