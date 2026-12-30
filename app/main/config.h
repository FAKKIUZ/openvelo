/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/config.h
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (settings in openvelo/); see UPSTREAM.md. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "ov_grid.h"

/* User configuration: the data pages (widgets on a grid) and a few
 * settings. Persisted as one blob in openvelo/config/ on the eMMC. */

#define CFG_PAGES 5

#define CFG_ACTIVITIES 4   /* = OV_TYPES; the activities themselves live in ov_profile */

#define CFG_NAME_LEN 24   /* rider's name, bytes with the final 0 */

/* A data page: widgets on the 2 x 5 grid, see ov_grid.h. */
typedef grid_page_t page_cfg_t;

/* Until version 35 a page was a layout of layouts.c and a field per cell. Those bytes stay in app_cfg_t (fields are only
 * appended) and are not used: pages start again from the factory ones, see config_load(). */
typedef struct {
    uint8_t enabled;
    uint8_t layout;
    uint8_t field[12];
} page_v1_t;

#define CFG_MAX_SENSORS 8
typedef struct {
    uint16_t dev_num;
    uint8_t dev_type;                   /* ANT+ device type */
    uint8_t trans_type;
} cfg_sensor_t;

typedef struct {
    uint16_t magic;
    uint8_t version;
    int16_t tz_min;                     /* local time = UTC + tz_min */
    page_v1_t page_v1[CFG_PAGES];       /* unused since version 36, see page[] at the end */
    uint8_t theme;                      /* theme_id_t (added in version 2) */
    uint16_t lap_len_m;                 /* auto lap every N metres, 0 = off (version 3) */
    uint8_t backlight;                  /* percent, 10..100 (version 4) */
    uint8_t auto_pause;                 /* 0 / 1 (version 5) */
    /* version 6 */
    uint16_t wheel_mm;                  /* wheel circumference for the speed sensor */
    uint8_t nsensors;
    uint8_t sensors_imported;           /* vendor sensor_list.json copied once */
    cfg_sensor_t sensors[CFG_MAX_SENSORS];
    page_v1_t map_page_v1;              /* old map page (version 7), unused since version 26: the map is a field, FIELD_MAP */
    uint32_t map_layers;                /* bit per mapview layer group, 1 = drawn (version 8) */
    char route[40];                     /* GPX file in openvelo/routes shown on the map, "" = none (version 9) */
    uint8_t theme_auto;                 /* light theme by day, dark after sunset (version 10) */
    uint8_t route_reverse;              /* ride the route from its end to its start (version 11) */
    /* rider profile (version 12), see health.h */
    uint8_t weight_kg;
    uint8_t height_cm;
    uint16_t birth_year;
    uint8_t sex;                        /* 0 = male, 1 = female */
    uint8_t max_hr;                     /* bpm, 0 = estimate from the age */
    uint8_t lthr;                       /* lactate threshold HR, 0 = estimate from max HR */
    uint8_t hr_zone_mode;               /* hr_zone_mode_t: zones as % of max HR or of LTHR */
    uint16_t ftp_w;                     /* functional threshold power, 0 = unknown (no power zones) */
    uint16_t bike_kg10;                 /* bike weight in 0.1 kg, for the FIT bike_profile (version 13) */
    uint8_t debug_log;                  /* write the log to openvelo/logs (version 14) */
    uint8_t language;                   /* language_t, version 15 (uses previous tail padding) */
    uint8_t map_auto_zoom;              /* speed-based map zoom, version 16 */
    uint8_t auto_pause_kmh10;           /* auto pause below this speed in 0.1 km/h (version 17, uses tail padding) */
    uint8_t climb_len_100m;             /* smallest climb: length in 100 m (version 18) */
    uint8_t climb_grad10;               /* smallest climb: average gradient in 0.1 % (version 18) */
    /* per activity (index = ov_profile): the stored values; lap_len_m, auto_pause and auto_pause_kmh10 above hold those of the
     * current activity, see config_activity_apply() (version 19) */
    uint16_t act_lap_m[CFG_ACTIVITIES];
    uint8_t act_pause10[CFG_ACTIVITIES];
    uint8_t act_pause_on;               /* bit per activity */
    uint8_t sound_keys;                 /* key tones on/off (version 20, uses tail padding) */
    uint8_t sound_system;               /* system tones (alerts, events) on/off (version 20) */
    uint8_t autolock_s;                 /* touch lock after this many idle seconds while riding, 0 = off (version 20, tail padding) */
    uint8_t map_no_street_names;        /* 1 = street names hidden on the map (version 21) */
    uint8_t screen_off_5s;              /* screen off after this many idle 5 s steps, not while riding, 0 = never (version 22, tail padding) */
    uint8_t autooff_min;                /* power off after this many idle minutes without a ride, 0 = never (version 22) */
    uint8_t rest_hr;                    /* resting heart rate in bpm, 0 = not set (version 23) */
    uint8_t climb_off;                  /* 1 = climb detection and the climb page are off (version 23) */
    char name[CFG_NAME_LEN];            /* rider's name, "" = not set; typed on the phone (version 24) */
    uint8_t key_act[3];                 /* short-press action of the left, right and power key on the ride pages, see ov_keys.h (version 25) */
    uint8_t climb_page;                 /* 1 = the ride page with the climb opens by itself near a climb (version 27, tail padding) */
    uint8_t climb_warn_100m;            /* ... this far before the climb starts, in 100 m (version 27) */
    uint8_t dst_eu;                     /* 1 = add an hour in European summer time (version 28) */
    uint8_t bar_hide;                   /* BAR_HIDE_* bits: what the status bar does not show (version 29, tail padding) */
    uint8_t goal_kind;                  /* ov_goal_t: 0 = no goal (version 30) */
    uint8_t goal_zone;                  /* 1..5 */
    uint16_t goal_km, goal_min;         /* the last values asked for, kept per kind */
    uint8_t turn_mute;                  /* 1 = no tone for the turns (version 31) */
    uint8_t progress_off;               /* 1 = no route progress bar at the bottom of the ride pages (version 32, tail padding) */
    uint8_t imperial;                   /* 1 = miles and feet on screen (version 33) */
    uint8_t clock12;                    /* 1 = 12 hour clock (version 33) */
    uint8_t sound_touch;                /* 1 = tone when the screen is touched (version 34; the physical keys follow sound_keys) */
    uint8_t backlight_auto;             /* 1 = brightness follows the ambient light sensor, see ov_autobl.h (version 35) */
    int8_t backlight_bias;              /* the rider's correction of the automatic level, in percent points (version 35) */
    page_cfg_t page[CFG_PAGES];         /* the data pages of the activity in use (version 36); the others are in ov_actpages */
    uint8_t rejoin_off;                 /* 1 = no way back to the track when off it: no line, card, strip, toast or tone (version 37, tail padding) */
    uint8_t climb_gain_10m;             /* smallest climb: height gained in 10 m, 0 = any (version 38) */
    uint8_t map_no_place_names;         /* 1 = names of towns and hamlets hidden on the map (version 39, tail padding) */
    uint8_t sound_muted;                /* 1 = every tone off (control center); the three sound_* settings are kept (version 40, tail padding) */
    uint8_t map_poi_hidden;             /* 1 = no points of interest on the map (pause menu); the per layer choices are kept (version 41, tail padding) */
    uint8_t notif_off;                  /* 1 = phone notifications not shown (version 42) */
    uint8_t notif_mute;                 /* 1 = no tone with a phone notification (version 42) */
    uint8_t notif_title_only;           /* 1 = the band shows the title only, not the text (version 42) */
    uint8_t bt_on;                      /* 1 = Bluetooth on, only where the firmware has it, see ov_bt.h (version 42) */
    uint8_t wifi_on;                    /* 1 = Wi-Fi allowed (default); 0 = every function that needs it refuses with a notice, see ov_pages.c wifi_gate (version 43, tail padding) */
    uint8_t auto_update;                /* 1 = time and GPS help are updated by themselves over Wi-Fi (default), see ov_autosync.h (version 44, tail padding) */
    uint8_t key_home[3];                /* the same three keys on Home: ov_key_home_t (version 45) */
    uint8_t key_menu[3];                /* ... and on the other pages: ov_key_menu_t (version 45) */
    uint8_t remind_min[2];              /* reminders to drink and to eat, minutes of riding between two of them, 0 = off; order of ov_remind_kind_t (version 46) */
} app_cfg_t;

#define CFG_BL_BIAS_MAX 90   /* limit of backlight_bias */

#define BAR_HIDE_TEMP    0x01
#define BAR_HIDE_GPS     0x02
#define BAR_HIDE_SENSORS 0x04
#define BAR_HIDE_WIFI    0x08   /* no longer used: the Wi-Fi icon follows the switch in Connessioni; the bit stays reserved */
#define BAR_HIDE_BATPCT  0x10

/* Climb thresholds: defaults are those of the original firmware (400 m, 2.5 %) */
#define CFG_CLIMB_LEN_MIN 1
#define CFG_CLIMB_LEN_MAX 100
#define CFG_CLIMB_LEN_DEF 4
#define CFG_CLIMB_GRAD_MIN 10
#define CFG_CLIMB_GRAD_MAX 100
#define CFG_CLIMB_GRAD_DEF 25
#define CFG_CLIMB_GAIN_MAX 30   /* 300 m */
#define CFG_CLIMB_WARN_MIN 0   /* 0 = the page opens when the climb starts */
#define CFG_CLIMB_WARN_MAX 5
#define CFG_CLIMB_WARN_DEF 2

#define CFG_REMIND_MAX_MIN 120
#define CFG_REMIND_STEP_MIN 5

#define CFG_AUTO_PAUSE_MIN 5      /* 0.5 km/h */
#define CFG_AUTO_PAUSE_MAX 80     /* 8.0 km/h */
#define CFG_AUTO_PAUSE_DEF 15     /* 1.5 km/h */
#define CFG_WHEEL_MIN_MM 1000
#define CFG_WHEEL_MAX_MM 3000

/* Sensor list helpers; both save the config. */
bool config_sensor_add(uint8_t dev_type, uint16_t dev_num, uint8_t trans_type);
void config_sensor_remove(int idx);

#define CFG_WEIGHT_MIN_KG 30
#define CFG_WEIGHT_MAX_KG 200
#define CFG_HEIGHT_MIN_CM 100
#define CFG_HEIGHT_MAX_CM 230
#define CFG_BIRTH_MIN     1920
#define CFG_BIRTH_MAX     2020
#define CFG_HR_MIN        100      /* max HR / LTHR when set by hand; 0 = auto */
#define CFG_HR_MAX        230
#define CFG_REST_HR_MIN   30       /* resting HR when set by hand; 0 = not set */
#define CFG_REST_HR_MAX   100
#define CFG_FTP_MAX_W     600
#define CFG_BIKE_MAX_KG10 500

#define CFG_AUTOLOCK_MAX_S 60
#define CFG_SCREEN_OFF_MAX_S 300
#define CFG_AUTOOFF_MAX_MIN 60
#define CFG_LAP_STEP_M 500
#define CFG_LAP_MAX_M  10000

app_cfg_t *config_get(void);
int32_t config_tz_s(uint32_t utc);      /* local time = utc + this, summer time included */
void config_defaults(app_cfg_t *c);
void config_load(void);                 /* eMMC -> config_get(); defaults if absent/invalid */
bool config_first_boot(void);          /* config_load found a card with no settings on it, prepared or that can be */
esp_err_t config_store_created(void);  /* just after ov_store_create(): what was set until now is kept */
esp_err_t config_save(void);           /* also stores the current activity's values */
void config_bike_apply(void);   /* the current activity's bike: wheel and weight */
void config_activity_apply(int activity);   /* the stored values of this activity become the ones in use */
void config_activity_store(int activity);   /* the values in use are kept for this activity */
