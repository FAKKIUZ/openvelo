/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/ui.h
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (mini menu); see UPSTREAM.md. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "gps.h"
#include "ant.h"
#include "ride.h"

typedef void (*ui_action_cb_t)(void);

/* All functions take the LVGL lock themselves; safe to call from any task. */
void ui_create(void);

void ui_set_battery(uint8_t pct, uint16_t mv);
void ui_set_env(int16_t temp_c100, uint32_t pressure_pa100);
/* Cable: the bolt on the battery icon; the full "In carica" screen when the unit was switched on by the cable. */
void ui_set_charging(bool on);
bool ui_power_ok_for_update(void);   /* the cable is in, or the battery is at 40% or more */
void ui_show_charge_screen(void);
void ui_boot_ready(void);     /* maps and route are loaded: the logo may close */
void ui_boot_hide(void);      /* no logo when the cable started the unit */
bool ui_boot_active(void);    /* the logo is up: keys are ignored, but for a held power key */
void ui_boot_show(void);      /* a full logo from now: screen lit, or power hold on the charging screen */
bool ui_charge_screen_active(void);
void ui_bt_apply_async(void);   /* from another task: Bluetooth on or off as set, run on the screen task (ov_bt_apply) */
void ui_hide_charge_screen(void);
void ui_set_unplugged_cb(ui_action_cb_t cb);   /* the cable left while the charge screen was up: switch off */
void ui_set_nrf(bool alive, uint8_t reason, const uint8_t fw[3]);
void ui_set_backlight(uint8_t pct);
void ui_set_gps(const gps_fix_t *fix);
void ui_set_sensors(const ant_sensors_t *s, const ant_channel_t *ch, size_t nch);
void ui_set_sd(bool mounted, const char *name, uint32_t size_mb);
void ui_key_event(uint8_t key, uint8_t evt);
bool ui_key_wake(uint8_t key, uint8_t event);   /* wake the screen; true = swallow this key press (all but the power-key hold) */
void ui_power_init(void (*screen)(bool on), void (*off)(void), bool (*busy)(void));
void ui_next_page(void);
/* What the diagnostics page (ov_pages) shows; read with the LVGL lock held. */
typedef struct {
    uint8_t bat_pct; uint16_t bat_mv;
    bool env_ok; int16_t temp_c100; uint32_t press_pa100;
    bool nrf_alive; uint8_t nrf_fw[3];
    bool sd_ok; uint32_t sd_mb; char sd_name[16];
    int ant_live, ant_n;
    char touch_chip[16];
    bool key_held[5]; uint32_t key_until_ms[5];   /* held now / pressed until this lv_tick */
} ui_diag_t;
void ui_diag_get(ui_diag_t *out);
void ui_screen_off(void);       /* now, until a touch or a key; not while riding */
void ui_control_center(void);   /* opens it, or closes it when it is open; not with the touch locked */
void ui_prev_page(void);   /* KEY_PREV_PAGE (C706) */
void ui_set_mode(ride_mode_t mode);
void ui_maps_changed(void);   /* after mapview_init(): adds the map page to the key-0 ring */
void ui_show_usb_mode(void);
void ui_set_usb_reboot_cb(ui_action_cb_t cb);   /* "Reboot" button of the USB page */
/* Settings menu (opened with the gear icon): route key events to it while
 * it is open. */
bool ui_menu_active(void);
bool ui_home_free(void);    /* Home is on the lit screen, no ride, nothing over it: a question may be asked. With the LVGL lock held */
bool ui_turn_cell_visible(void);   /* the page on screen has a next turn cell, and no menu is over it */
bool ui_map_visible(void);   /* the page on screen shows the map (a data page with a map cell) */
void ui_settings_closed(void);   /* after settings changed (restore defaults, ...): rebuild the pages that depend on them */
/* Mini menu of a ride (Home, routes, resume, stop): pauses, left key moves, right key selects.
 */
void ui_open_mini(void);
bool ui_menu_key(uint8_t key, uint8_t evt);

/* Touch: chip name for the status page; callbacks for the idle page's START
 * button and the menu's System -> USB storage entry. */
void ui_set_touch(const char *chip_name);
/* on_backlight: apply config_get()->backlight (menu). */
void ui_set_actions(ui_action_cb_t on_start, ui_action_cb_t on_usb, ui_action_cb_t on_backlight);

/* Confirmation popups: power off (hold KEY_POWER) and end ride (hold KEY_RIDE).
 * The key that opened it confirms, any other key / Cancel / 8 s dismisses. */
typedef enum { UI_POPUP_NONE, UI_POPUP_POWER, UI_POPUP_END_RIDE, UI_POPUP_BATTERY, UI_POPUP_ARRIVAL, UI_POPUP_RECOVER, UI_POPUP_MOVING, UI_POPUP_BTPAIR } ui_popup_t;
void ui_set_power_off_cb(ui_action_cb_t cb);
void ui_set_restart_cb(ui_action_cb_t cb);   /* "Riavvia" in the power off popup */
void ui_set_end_ride_cb(ui_action_cb_t cb);
void ui_set_discard_ride_cb(ui_action_cb_t cb);   /* the "Scarta" button: end the ride and delete its file */
void ui_show_power_popup(void);
void ui_show_end_ride_popup(void);
void ui_hide_popup(void);
ui_popup_t ui_popup_active(void);
/* A ride cut off by a power loss: "Recupera" or "Scarta". Stays until one is touched. */
void ui_show_recover(float km, ui_action_cb_t recover, ui_action_cb_t drop);
void ui_tick(uint32_t uptime_s);   /* call ~1x per second */

/* Ride summary, shown after a ride was ended; any key click or "Done"
 * dismisses it. */
void ui_show_summary(void);
void ui_hide_summary(void);
bool ui_summary_active(void);
/* Short message over the current page (e.g. "LAP 3"), gone after 1.5 s. */
void ui_toast(const char *text);
/* The same with an icon over the text (the panel look). Text is the Italian key, translated. */
typedef enum { UI_TOAST_TEXT, UI_TOAST_TRASH, UI_TOAST_UNDO, UI_TOAST_OK, UI_TOAST_WARN, UI_TOAST_INFO, UI_TOAST_SDCARD } ui_toast_kind_t;
void ui_toast_icon(ui_toast_kind_t kind, const char *text);
void ui_show_restarting(void);   /* drawn at once: call it in the LVGL task, just before the restart */
int ui_strip_bottom(void);   /* lower edge of the warning strip under the status bar, 0 with none */
void ui_show_lap(uint32_t n);   /* strip after a manual lap */
/* Phone notification (docs/NOTIFICHE.md, F1 step 3): queued from any task, shown by the LVGL timer as a band at the
 * bottom of the screen for 6 s; a tap closes it. The text is cleaned already (ov_notify) and never stored. */
struct ov_notify_s;
void ui_notify_push(const struct ov_notify_s *n);
/* The name of an iPhone app, as the phone sent it, that came after its notifications: those in the queue and the open band
 * take it. `app` is the id, as in ov_notify_t. From any task. */
void ui_notify_app_name(const char *app, const char *name);
/* One record from the Android app (ov_notify_wire.h), applied under the LVGL lock like ui_notify_push. Malformed: dropped.
 * Returns true when the record was valid and taken (false: malformed, or notifications off). */
bool ui_notify_wire(const uint8_t *rec, size_t len);
/* Bluetooth pairing with a phone (numeric comparison): shows the 6-digit code and two buttons; `answer(true)` when the
 * code matches. Stays up to 31 s (the pairing timeout) or until ui_pair_close(). Called from the BLE task. */
void ui_show_pair(uint32_t code, void (*answer)(bool match));
void ui_pair_close(void);
