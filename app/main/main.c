/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/main.c
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (TinyUSB removed, card mounted before the settings are loaded, mini menu on the ride key); see UPSTREAM.md. */
/*
 * Magene C606 / C706 open firmware - proof of concept.
 *
 * Brings up the LCD over the i80 bus, LVGL 9 with draw buffers in internal
 * RAM and objects in PSRAM, the backlight, and the UART link to the nRF
 * co-processor, and the GNSS receiver on UART0.
 * Keys (roles per board in board_*.h): KEY_NEXT_PAGE / KEY_PREV_PAGE,
 * KEY_LAP = manual lap, KEY_RIDE = start ride / pause / resume, hold
 * KEY_RIDE = end ride (dialog), hold KEY_POWER = power off (nRF cuts power;
 * next power-on is a full POR). USB mass storage mode: Settings -> System.
 * Rides are recorded as FIT files (tracklog.c) on the eMMC.
 */
#include <stdio.h>
#include <string.h>
#include "ov_beep.h"
#include "ov_boot.h"
#include "ov_clock.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"

#include "board.h"
#include "lcd.h"
#include "backlight.h"
#include "nrf_link.h"
#include "ui_port.h"
#include "ui.h"
#include "gps.h"
#include "sun.h"
#include "sdcard.h"
#include "ov_keys.h"
#include "ov_pages.h"
#include "ov_autobl.h"
#include "ov_power.h"
#include "ov_store.h"
#include "agnss.h"
#include "ov_autosync_esp.h"
#include "ov_netkeep.h"
#include "ov_netkeep_esp.h"
#include "ov_mapnet.h"
#include "ov_mapdl.h"
#include "tracklog.h"
#include "usb_msc.h"
#include "ov_townsign.h"
#include "mapview.h"
#include "route.h"
#include "touch.h"
#include "ant.h"
#include "sensor_list.h"
#include "stats.h"
#include "fields.h"
#include "config.h"
#include "devcon.h"
#include "ride.h"
#include "trip.h"
#include "health.h"
#include "ov_hist.h"
#include "shifting.h"
#include "trail.h"
#include "utc.h"
#include "dbglog.h"
#include "l10n.h"
#include "esp_system.h"
#include "cJSON.h"
#include "driver/usb_serial_jtag.h"

static const char *TAG = "main";

static bool s_nrf_alive;
static uint8_t s_nrf_reason;
static uint8_t s_nrf_fw[3];
static uint8_t s_bl_pct = 70;
static int16_t s_temp_c100;
static uint32_t s_press_pa100;

static void set_backlight(int pct)
{
    if (pct < OV_AUTOBL_MIN) pct = OV_AUTOBL_MIN;
    if (pct > 100) pct = 100;
    s_bl_pct = pct;
    backlight_set(pct);
    ui_set_backlight(pct);
}

static void on_ride_mode(ride_mode_t mode)
{
    ui_set_mode(mode);
}

/* "End ride?" confirmed: close the ride and show what it was */
static void end_ride(void)
{
    ride_end();
    ui_show_summary();
}

/* "Scarta": the ride ends and its file is deleted (only the one just recorded) */
static void toast_ride(bool ok, ui_toast_kind_t kind, const char *done, const char *failed)
{
    ui_toast_icon(ok ? kind : UI_TOAST_WARN, ok ? done : failed);
}
static void recover_ride(void) { bool ok = tracklog_recover(); toast_ride(ok, UI_TOAST_UNDO, "Corsa recuperata", "Non recuperata"); }
static void drop_ride(void) { bool ok = tracklog_drop(); toast_ride(ok, UI_TOAST_TRASH, "Corsa scartata", "Non scartata"); }

static void discard_ride(void)
{
    ride_end();
    bool gone = tracklog_discard();
    toast_ride(gone, UI_TOAST_TRASH, "Corsa scartata", "Non scartata");
}

/* the level for the backlight: the manual one, or the automatic one plus the rider's correction */
static int backlight_target(void)
{
    const app_cfg_t *c = config_get();
    return ov_autobl_shown(c->backlight_auto, c->backlight, c->backlight_bias);
}

static void apply_backlight(void)
{
    set_backlight(backlight_target());
}

/* KEY_LAP during a ride: manual lap */
static void manual_lap(void)
{
    char msg[16];
    if (ride_mode() == RIDE_IDLE) return;
    uint32_t n = trip_lap_manual();
    (void)msg;
    ui_show_lap(n);
}

static void enter_usb_mode(void)
{
    if (usb_msc_active() || ov_mapnet_busy()) {   /* the map download may still be writing on the card */
        return;
    }
    if (usb_msc_enter() == ESP_OK) {
        ui_show_usb_mode();
    } else {
        ESP_LOGW(TAG, "USB mode failed");
        agnss_card_open();
        ov_townsign_resume();
    }
}

static void power_off(void)
{
    ESP_LOGI(TAG, "power off");
    bool ui_ok = ui_lock_for(1000);   /* a stuck screen must not keep the unit on */
    if (ui_ok) {
        ov_pages_save_now();
        ui_unlock();
    }
    ov_beep_alert(OV_TONE_POWER_OFF);
    vTaskDelay(pdMS_TO_TICKS(500));   /* the tone is sent to the nRF before it cuts the power */
    if (ui_ok) ride_end();
    else tracklog_stop();   /* the ride is saved all the same; ride_end() would wait for the screen */
    dbglog_shutdown();
    usb_phy_route_to_serial_jtag();
    nrf_link_send_power_off();
}

static void screen_power(bool on)
{
    if (on) {
        set_backlight(backlight_target());
        ov_netkeep_woken();
    } else backlight_set(0);
}

static bool power_busy(void) { return usb_msc_active(); }

/* Bluetooth waits for the maps and the route to be loaded; app_main() applies it then. */
static volatile bool s_init_done;
static void bt_apply(void)
{
    if (s_init_done) ui_bt_apply_async();
}

static void on_key(const nrf_key_event_t *ev)
{
    ESP_LOGI(TAG, "KEY idx=%u event=%u aux=%u", ev->key, ev->event, ev->aux);
    /* The release of a power hold that already closed "In carica" must not open the power popup. */
    static bool swallow_power_release;
    if (swallow_power_release && ev->key == KEY_POWER) {
        if (ev->event == KEY_EVT_LONG_RELEASE || ev->event == KEY_EVT_CLICK) swallow_power_release = false;   /* a click: the release was lost */
        if (ev->event != KEY_EVT_CLICK) return;
    }
    if (ui_charge_screen_active()) {   /* switched on by the cable: "In carica" until the power key is held */
        ui_key_wake(ev->key, ev->event);   /* any key lights a dark screen */
        if (ev->key == KEY_POWER && ev->event == KEY_EVT_LONG_START) {
            ui_hide_charge_screen();
            bt_apply();   /* the unit is really on now */
            ui_boot_show();
            swallow_power_release = true;
        } else if (ev->key == KEY_POWER && ev->event == KEY_EVT_LONG_RELEASE) {
            ui_hide_charge_screen();   /* no start frame came: the release is enough */
            bt_apply();
            ui_boot_show();
        }
        return;
    }
    /* nothing happens unseen under the logo; a held power key still asks to switch off, and that question (drawn over the logo) takes keys */
    if (ui_boot_active() && ui_popup_active() != UI_POPUP_POWER && ev->key != KEY_USB_EXIT && !(ev->key == KEY_POWER && ev->event == KEY_EVT_LONG_RELEASE)) return;
    if (ui_key_wake(ev->key, ev->event)) return;   /* the screen was off: this press only wakes it */
    ui_key_event(ev->key, ev->event);
    if (ev->event == KEY_EVT_CLICK) ov_beep_key();
    if (ev->key == KEY_USB_EXIT && ev->event == KEY_EVT_LONG_RELEASE && usb_msc_active()) {
        usb_msc_leave_and_restart();   /* restores USB-Serial-JTAG, then reboots */
        return;
    }
    if (ev->key == KEY_POWER && (ev->event == KEY_EVT_LONG_START || ev->event == KEY_EVT_LONG_RELEASE)) {
        /* long press on the power key -> confirmation popup. It opens while the key is still held (the first
         * long-press frame from the nRF), not on release; the release that follows only closes the gesture.
         * Holding the key also makes the nRF start its IMU/baro/RTC stream (it does that as part of its own
         * power-on gesture), so after a USB/software reset one hold + cancel re-enables temperature. */
        static bool shown_by_hold;
        if (ev->event == KEY_EVT_LONG_START && esp_timer_get_time() < 6000000) {
            shown_by_hold = true;   /* the hold that switched the unit on: no question until the key is released */
        } else if (ev->event == KEY_EVT_LONG_START) {
            if (!shown_by_hold && ui_popup_active() == UI_POPUP_NONE) { ui_show_power_popup(); shown_by_hold = true; }
        } else {
            if (!shown_by_hold && ui_popup_active() == UI_POPUP_NONE) ui_show_power_popup();   /* no long-press frame came: as before */
            shown_by_hold = false;
        }
        return;
    }
    ui_popup_t popup = ui_popup_active();
    if (popup == UI_POPUP_RECOVER || popup == UI_POPUP_BTPAIR) return;   /* only a touch answers: a key must not throw the question away */
    if (popup != UI_POPUP_NONE) {
        /* the key that opened the popup confirms, anything else cancels */
        if (ev->event == KEY_EVT_CLICK) {
            ui_hide_popup();
            if (popup == UI_POPUP_POWER && ev->key == KEY_POWER) power_off();
            if (popup == UI_POPUP_END_RIDE && ev->key == KEY_RIDE) end_ride();
            if (popup == UI_POPUP_MOVING && ev->key == KEY_RIDE) ride_resume();
        }
        return;
    }
    if (usb_msc_active()) {
        return;   /* only the holds above are meaningful in USB mode */
    }
    if (ui_summary_active()) {
        if (ev->event == KEY_EVT_CLICK) ui_hide_summary();
        return;
    }
    if (ui_menu_active() && ui_menu_key(ev->key, ev->event)) {
        return;   /* settings menu: KEY_MENU_UP / DOWN / SELECT / BACK */
    }
    if (ev->key == KEY_RIDE && ev->event == KEY_EVT_LONG_RELEASE) {
        if (ride_mode() != RIDE_IDLE) ui_show_end_ride_popup();
        return;
    }
    if (ev->event != KEY_EVT_CLICK) {
        return;
    }
    /* roles may share a key (C706: lap = click on the power key), so no switch */
    switch (ov_key_action(ev->key)) {              /* what each key does is set in Settings > Keys */
    case KEYACT_PAUSE:                             /* start; during a ride: pause and mini menu */
        if (ride_mode() == RIDE_IDLE) {
            if (!ov_pages_active()) ov_pages_forget_route();   /* from Home the key starts clean; from a page the route chosen there stays */
            ride_toggle();
        } else ui_open_mini();
        break;
    case KEYACT_LAP: manual_lap(); break;
    case KEYACT_PAGE: ui_next_page(); break;
    default: break;
    }
    if (ev->key == KEY_LAP) manual_lap();
    if (ev->key == KEY_PREV_PAGE) ui_prev_page();
}

static void inject_key(uint8_t key, uint8_t evt)
{
    nrf_key_event_t ev = { .key = key, .event = evt };
    on_key(&ev);
}

static void on_ant(const ant_sensors_t *v, void *ctx)
{
    static uint32_t last_log;
    size_t n;
    const ant_channel_t *ch = ant_channels(&n);
    ui_set_sensors(v, ch, n);
    if (ant_live(ANT_DEV_HR, ANT_DEV_HR) && v->hr_bpm) stats_update(STAT_HR, v->hr_bpm);
    if (ant_live(ANT_DEV_CADENCE, ANT_DEV_SPD_CAD)) stats_update(STAT_CADENCE, v->cadence_rpm);
    if (ant_live(ANT_DEV_SPEED, ANT_DEV_SPD_CAD)) stats_update(STAT_ANT_SPEED, v->speed_kmh);
    if (ant_live(ANT_DEV_POWER, ANT_DEV_POWER)) stats_update(STAT_POWER, v->power_w);
    trip_wheel(v->wheel_revs, ant_live(ANT_DEV_SPEED, ANT_DEV_SPD_CAD));
    uint32_t now = esp_timer_get_time() / 1000;
    if (now - last_log >= 1000) {
        last_log = now;
        ESP_LOGI(TAG, "SENSORS hr=%u cad=%.1f spd=%.2f km/h revs=%lu pwr=%u",
                 v->hr_bpm, v->cadence_rpm, v->speed_kmh, (unsigned long)v->wheel_revs, v->power_w);
    }
}

/* Called ~8 s after boot. A channel the nRF already reports as connected is
 * only tracked; everything else gets a connect command. */
static void connect_paired_sensors(void)
{
    app_cfg_t *cfg = config_get();
    if (!cfg->sensors_imported) {
        /* first run: take over the sensors paired with the vendor firmware */
        static sensor_entry_t list[CFG_MAX_SENSORS];
        size_t n = sensor_list_load(list, CFG_MAX_SENSORS);
        for (size_t i = 0; i < n; i++) {
            config_sensor_add(list[i].ant_dev_type, list[i].dev_num, list[i].trans_type);
        }
        cfg->sensors_imported = 1;
        config_save();
        ESP_LOGI(TAG, "imported %u sensors from the vendor list", (unsigned)n);
    }
    for (int i = 0; i < cfg->nsensors; i++) {
        const cfg_sensor_t *e = &cfg->sensors[i];
        if (ant_nrf_live(e->dev_type)) {
            ant_track(e->dev_type, e->dev_num, e->trans_type);
        } else {
            ant_connect(e->dev_type, e->dev_num, e->trans_type);
            vTaskDelay(pdMS_TO_TICKS(50));
        }
    }
    size_t nch;
    const ant_channel_t *ch = ant_channels(&nch);
    ant_sensors_t v;
    ant_get(&v);
    ui_set_sensors(&v, ch, nch);
}

/* Runs in the nRF link task. */
/* The screen stays dark until the nRF says why the unit started (a cable start shows "In carica", no logo). */
static volatile bool s_screen_released;
static uint32_t s_nrf_asked_ms, s_nrf_sent_ms;   /* first question to the nRF, last power-on command */
static ov_boot_t s_boot;                          /* whether the power-on reason has arrived */
static void release_screen(void)
{
    if (s_screen_released) return;
    s_screen_released = true;
    bt_apply();   /* Bluetooth as set, but not while "In carica" is up: the power-on reason is known by now */
    apply_backlight();
    if (!ui_charge_screen_active()) ui_boot_show();   /* a full logo: the one of ui_create() may have timed out in the dark */
}

/* Vendor boot: a slave-mode query once, then a power-on command every second (ov_boot_again). The answer says why
 * the unit started. */
static void nrf_power_on(bool query)
{
    if (query) {
        uint8_t q[8] = {0x24, 0x01, 0xFF, 0xFF, 0x00, 0xFF, 0xFF, 0xFF};
        nrf_link_send(NRF_TYPE_SET, 0x01, q, sizeof q);
        vTaskDelay(pdMS_TO_TICKS(50));
        s_nrf_asked_ms = esp_timer_get_time() / 1000;
    }
    s_nrf_sent_ms = esp_timer_get_time() / 1000;
    nrf_link_send_power_on();
    nrf_link_send_gps_power(NRF_GPS_ON);  /* vendor default; harmless if already on */
}

static void on_frame(const uint8_t *f, size_t len, void *ctx)
{
    const uint8_t *p = f + 6;
    uint8_t cmd = f[5];
    nrf_key_event_t ev;

    if (ant_handle_frame(f, len)) {
        return;
    }
    if (nrf_link_decode_key(f, len, &ev)) {
        on_key(&ev);
    } else if (cmd == NRF_CMD_SYS && p[0] == NRF_SYS_CTRL && p[1] == 0x02) {
        ov_boot_answer_t a = ov_boot_answer(&s_boot, p, ride_mode() == RIDE_IDLE);
        if (a != OV_BOOT_OTHER) {
            s_nrf_reason = p[5];
            ESP_LOGI(TAG, "power-on reason %u", s_nrf_reason);
            if (a == OV_BOOT_CABLE) {   /* "In carica", no logo, even if the screen was lit without the reason */
                ui_boot_hide();
                ui_show_charge_screen();
                bt_apply();   /* off again, if it had started */
            }
            release_screen();
        }
        s_nrf_alive = true;
        ui_set_nrf(true, s_nrf_reason, s_nrf_fw);
    } else if (cmd == 0x01 && p[0] == 0x01 && len >= 18) {
        s_nrf_fw[0] = p[7]; s_nrf_fw[1] = p[8]; s_nrf_fw[2] = p[9];
        ui_set_nrf(s_nrf_alive, s_nrf_reason, s_nrf_fw);
    } else if (cmd == 0x00 && p[0] == 0x52) {
        ui_set_battery(p[6], p[4] | (p[5] << 8));
        stats_update(STAT_BATTERY, p[4] | (p[5] << 8));
        fields_set_battery_pct(p[6]);
    } else if (cmd == NRF_CMD_SYS && p[0] == 0xF0 && p[1] == 0x02) {
        /* 1-byte status: 0 with the cable in (seen on the unit: 0 with the USB cable, non-zero on the battery) */
        static int last = -1;
        if (p[2] != last) {
            ESP_LOGI(TAG, "nRF status byte %u (was %d)", p[2], last);
            last = p[2];
        }
        ui_set_charging(p[2] == 0);
    } else if (cmd == 0x00 && p[0] == 0x53) {
        utc_set_rtc(p[2], p[3], p[4], p[5], p[6], p[7]);   /* nRF RTC: ss mm hh dd MM yy, UTC */
    } else if (cmd == NRF_CMD_SYS && p[0] == 0xF1 && p[1] == 0x03) {
        s_temp_c100 = p[2] | (p[3] << 8);
        s_press_pa100 = p[4] | (p[5] << 8) | (p[6] << 16) | ((uint32_t)p[7] << 24);
        ui_set_env(s_temp_c100, s_press_pa100);
        stats_update(STAT_TEMP, s_temp_c100 / 100.0f);
        stats_update(STAT_PRESSURE, s_press_pa100 / 10000.0f);
    } else if (cmd == NRF_CMD_SYS && p[0] == 0xF1 && p[1] == 0x04) {
        uint32_t range;
        uint16_t reading;
        if (ov_autobl_decode(f, len, &range, &reading)) {
            ov_autobl_feed(range, reading);
            /* not before release_screen() (the backlight stays off until then) and not while the screen is off */
            if (config_get()->backlight_auto && s_screen_released && !ov_power_asleep()) apply_backlight();
        }
    } else if (!(cmd == NRF_CMD_SYS && (p[0] == 0xF0 || p[0] == 0xF1))) {
        ESP_LOG_BUFFER_HEX_LEVEL(TAG, f, len, ESP_LOG_INFO); /* anything not yet understood */
    }
}

static void on_gps(const gps_fix_t *fix, void *ctx)
{
    static uint32_t last_log;
    ui_set_gps(fix);
    if (fix->valid) {
        stats_update(STAT_SPEED, fix->speed_kmh);
        stats_update(STAT_ALTITUDE, fix->alt_m);
        sun_set_position(fix->lat, fix->lon);
        route_track(fix->lat, fix->lon, fix->course_deg, fix->speed_kmh);
        if (ride_recording()) trail_add(fix->lat, fix->lon);   /* the ridden path on the map */
    }
    trip_gps(fix);
    if (fix->last_rx_ms - last_log > 5000) {
        last_log = fix->last_rx_ms;
        ESP_LOGI(TAG, "GPS %s q=%u sats %u/%u hdop %.1f  %.5f %.5f alt %.0f  %.1f km/h  %02u:%02u:%02u  n=%lu bad=%lu",
                 fix->valid ? "FIX" : "nofix", fix->fix_quality, fix->sats_used, fix->sats_in_view, fix->hdop,
                 fix->lat, fix->lon, fix->alt_m, fix->speed_kmh, fix->hh, fix->mm, fix->ss,
                 (unsigned long)fix->sentences, (unsigned long)fix->bad_checksum);
        ESP_LOGI(TAG, "heap internal free %u (lowest %u, largest block %u)  psram free %u",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    }
}

/* The idle Wi-Fi link and what is updated through it, once a second, by app_main() when everything is loaded. */
static void net_tick(void)
{
    static bool before;
    const ov_netkeep_unit_t u = { .lit = s_screen_released, .charging = ui_charge_screen_active(), .logo = ui_boot_active(),
                                  .card = sdcard_info()->mounted };
    bool ready = ov_netkeep_ready(&u, &before), riding = ride_mode() != RIDE_IDLE;
    ov_autosync_tick(ready, config_get()->auto_update, riding);   /* first: a ride tells it to stop before the link asks for itself back */
    ov_netkeep_tick(ready, config_get()->wifi_on, riding);
}

/* cJSON makes hundreds of pieces under CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL: a map catalog took over 30 KB of internal RAM */
static void *json_alloc(size_t n)
{
    return heap_caps_malloc_prefer(n, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_DEFAULT);
}

void app_main(void)
{
    cJSON_InitHooks(&(cJSON_Hooks){ .malloc_fn = json_alloc, .free_fn = free });
    ESP_LOGI(TAG, "heap: internal %u KB, psram %u KB",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));

    /* if the previous run ended in USB-MSC mode the PHY mux still points at
     * the OTG controller (RTC register): put it back so the console works */
    usb_phy_route_to_serial_jtag();

    ESP_ERROR_CHECK(backlight_init());
    ESP_ERROR_CHECK(lcd_init());
    touch_init();                        /* optional: logs and continues if absent */
    stats_init();
    health_init();
    bool sd_ok = sdcard_mount() == ESP_OK;   /* before the settings: they live on the card */
    config_load();                       /* defaults if nothing saved */
    l10n_set(config_get()->language);
    fields_init();
    dbglog_init(config_get()->debug_log);   /* log to the eMMC when enabled (System menu) */
    sun_init();                          /* last GPS position for sunrise / sunset */
    devcon_init(inject_key);             /* dev console on the USB port: only in a build with -DOV_DEVCON, otherwise nothing */
    ESP_ERROR_CHECK(ui_port_init());
    ui_create();
    ui_set_touch(touch_chip_name());
    ui_set_actions(ride_start, enter_usb_mode, apply_backlight);
    ui_set_usb_reboot_cb(usb_msc_leave_and_restart);
    ui_set_power_off_cb(power_off);
    ui_set_unplugged_cb(power_off);
    ui_power_init(screen_power, power_off, power_busy);
    ui_set_end_ride_cb(end_ride);
    ui_set_discard_ride_cb(discard_ride);
    ride_init(on_ride_mode);
    vTaskDelay(pdMS_TO_TICKS(100));      /* let the first frame render; the backlight waits for release_screen() */

    ant_init(on_ant, NULL);
    ant_set_wheel_mm(config_get()->wheel_mm);
    ESP_ERROR_CHECK(nrf_link_init(on_frame, NULL));
    ESP_ERROR_CHECK(gps_init(on_gps, NULL));
    nrf_power_on(true);   /* before the maps and the route: loading them takes longer than the wait for the answer */

    if (sd_ok) {
        const sdcard_info_t *sd = sdcard_info();
        ui_set_sd(true, sd->name, sd->size_mb);
        if (ov_store_ready()) ov_mapdl_apply(OV_ROOT "/maps");  /* maps downloaded before this start */
        mapview_init();                                     /* vendor vector maps in MAP/ */
        route_load(config_get()->route, config_get()->route_reverse);                    /* GPX route shown on the map */
        ui_maps_changed();
        if (!ov_store_ready() && !config_first_boot()) ui_toast_icon(UI_TOAST_SDCARD, "Memoria non preparata: nulla si salva. Impostazioni > Sistema");
        float cut_km;
        if (tracklog_interrupted(&cut_km)) ui_show_recover(cut_km, recover_ride, drop_ride);
    }
    s_init_done = true;
    ui_boot_ready();
    if (s_screen_released) bt_apply();

    bool sensors_started = false;
    bool usb_connected = usb_serial_jtag_is_connected();
    for (;;) {
        uint32_t now = esp_timer_get_time() / 1000;
        if (!s_screen_released && now - s_nrf_asked_ms > OV_BOOT_WAIT_MS) release_screen();   /* no answer from the nRF: light the screen anyway */
        bool connected = usb_serial_jtag_is_connected();
        if (connected != usb_connected) {
            usb_connected = connected;
            ESP_LOGI(TAG, "USB console %s; uptime %lu s (no power action)",
                     connected ? "connected" : "disconnected", (unsigned long)(now / 1000));
        }

        if (ov_boot_again(&s_boot, s_nrf_alive, now - s_nrf_asked_ms, now - s_nrf_sent_ms)) nrf_power_on(false);

        /* The nRF tears its ANT channels down after our power-on command and
         * reports its device list every 5 s. A connect sent while that is in
         * progress gets killed at the next 5 s tick, so wait until after the
         * first tick (~6 s) and connect whatever is not live by then. */
        if (s_nrf_alive && !sensors_started && sdcard_info()->mounted && now > 8000) {
            sensors_started = true;
            connect_paired_sensors();
        }

        net_tick();                      /* before the ride's writes: a ride that starts closes the link first */
        ui_tick(now / 1000);
        ov_clock_sync();                 /* the date of new files */
        shifting_tick();                 /* asks a Di2 for its gear counts */
        if (ride_recording()) health_tick();   /* calories, time in zones */
        ov_hist_tick();                  /* average power, graphs */
        tracklog_tick();                 /* one FIT record per second while riding */

        /* auto pause: wheel sensor speed if live, else GPS ground speed */
        {
            ant_sensors_t v;
            gps_fix_t fix;
            ant_get(&v);
            gps_get(&fix);
            if (ant_live(ANT_DEV_SPEED, ANT_DEV_SPD_CAD)) {
                ride_speed(v.speed_kmh, true);
                mapview_update_speed(v.speed_kmh, true);
            } else {
                ride_speed(fix.speed_kmh, fix.valid && now - fix.last_rx_ms < 3000);
                mapview_update_speed(fix.speed_kmh, fix.valid && now - fix.last_rx_ms < 3000);
            }
        }
        if (sensors_started) {
            size_t nch;
            const ant_channel_t *ch = ant_channels(&nch);
            ant_sensors_t v;
            ant_get(&v);
            ui_set_sensors(&v, ch, nch);
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
