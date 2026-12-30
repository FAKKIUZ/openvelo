/* PC simulator of the firmware interface: the screens, menus and map are the code of app/main,
 * the hardware is faked here. Positions and sensor values are SIMULATED.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 *   sim_app CARD_DIR TRACK.txt      CARD_DIR stands for the eMMC, TRACK.txt ("lat lon" lines) is ridden
 * Commands on stdin:  p X Y DOWN (pointer) | k KEY HOW (key_cmd) | v KMH (0 = stand still) | t 0|1 (night / day)
 *                     m DRINK EAT MIN (reminders every so many minutes, 0 = off; the clock of the ride goes MIN minutes on)
 *                     h BPM W FTP (heart rate, power, 0 = no sensor; FTP of the profile)
 *                     x 0|1 (the status bar with everything on, as wide as it gets; 0 = the same without Bluetooth)
 *                     s 0|1 (fake heart rate sensor off / on) | r (restart the track) | f (reply: 240*320*2 bytes of RGB565) */
#include <dirent.h>
#include <math.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "ov_beep.h"
#include "ov_notify.h"
#include "ov_bt.h"
#include "ov_conn.h"
#include "ov_net.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "board.h"
#include "ant.h"
#include "config.h"
#include "dbglog.h"
#include "esp_app_desc.h"
#include "ov_newver.h"
#include "fields.h"
#include "gps.h"
#include "health.h"
#include "ov_hist.h"
#include "ov_home.h"
#include "l10n.h"
#include "mapview.h"
#include "ov_keyflow.h"
#include "ov_upload.h"
#include "ride.h"
#include "route.h"
#include "sdcard.h"
#include "stats.h"
#include "trip.h"
#include "sun.h"
#include "theme.h"
#include "tracklog.h"
#include "trail.h"
#include "trip.h"
#include "ui.h"
#include "ui_fonts.h"
#include "ui_port.h"
#include "wifi_aid.h"
#include "ov_scan.h"
#include "ov_calib.h"
#include "ov_pages.h"

#define W 240
#define H 320

/* ---- the eMMC is a directory ----------------------------------------------- */
static const char *s_card;
static const char *map_path(const char *p, char *buf)
{
    if (strncmp(p, "/sdcard", 7) != 0) return p;
    snprintf(buf, 1024, "%s%s", s_card, p + 7);
    return buf;
}
FILE *__real_fopen(const char *, const char *);
DIR *__real_opendir(const char *);
int __real_stat(const char *, struct stat *);
int __real_mkdir(const char *, mode_t);
int __real_rename(const char *, const char *);
int __real_remove(const char *);
int __real_rmdir(const char *);
int __real_unlink(const char *);
FILE *__wrap_fopen(const char *p, const char *m) { char b[1024]; return __real_fopen(map_path(p, b), m); }
DIR *__wrap_opendir(const char *p) { char b[1024]; return __real_opendir(map_path(p, b)); }
int __wrap_stat(const char *p, struct stat *s) { char b[1024]; return __real_stat(map_path(p, b), s); }
int __wrap_mkdir(const char *p, mode_t m) { char b[1024]; return __real_mkdir(map_path(p, b), m); }
int __wrap_rename(const char *a, const char *z) { char b[1024], c[1024]; return __real_rename(map_path(a, b), map_path(z, c)); }
int __wrap_remove(const char *p) { char b[1024]; return __real_remove(map_path(p, b)); }
int __wrap_rmdir(const char *p) { char b[1024]; return __real_rmdir(map_path(p, b)); }
int __wrap_unlink(const char *p) { char b[1024]; return __real_unlink(map_path(p, b)); }

/* ---- FreeRTOS ------------------------------------------------------------- */
typedef struct { pthread_mutex_t m; pthread_cond_t c; unsigned count; void (*fn)(void *); void *arg; } task_t;
static __thread task_t *s_self;
static void *trampoline(void *p) { s_self = p; s_self->fn(s_self->arg); return NULL; }
int xTaskCreate(void (*fn)(void *), const char *name, int stack, void *arg, int prio, TaskHandle_t *out)
{
    task_t *t = calloc(1, sizeof *t);
    pthread_mutex_init(&t->m, NULL);
    pthread_cond_init(&t->c, NULL);
    t->fn = fn;
    t->arg = arg;
    if (out) *out = t;
    pthread_t th;
    pthread_create(&th, NULL, trampoline, t);
    pthread_detach(th);
    return pdPASS;
}
unsigned ulTaskNotifyTake(int clear, unsigned wait)
{
    task_t *t = s_self;
    pthread_mutex_lock(&t->m);
    while (!t->count) pthread_cond_wait(&t->c, &t->m);
    unsigned n = t->count;
    t->count = clear ? 0 : n - 1;
    pthread_mutex_unlock(&t->m);
    return n;
}
int xTaskNotifyGive(TaskHandle_t h)
{
    task_t *t = h;
    pthread_mutex_lock(&t->m);
    t->count++;
    pthread_cond_signal(&t->c);
    pthread_mutex_unlock(&t->m);
    return pdPASS;
}
void vTaskDelay(unsigned ms) { usleep(ms * 1000); }
void vTaskDelete(TaskHandle_t t) { pthread_exit(NULL); }
static pthread_mutex_t *new_mutex(void)
{
    pthread_mutex_t *m = malloc(sizeof *m);
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(m, &a);
    return m;
}
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return new_mutex(); }
int xSemaphoreTake(SemaphoreHandle_t s, unsigned wait) { return !pthread_mutex_lock(s); }
int xSemaphoreGive(SemaphoreHandle_t s) { return !pthread_mutex_unlock(s); }

/* ---- ESP-IDF and the hardware modules ------------------------------------- */
static int64_t s_skip_us;   /* command m: only the clock of the firmware goes on, not LVGL and not the way ridden */
static int64_t real_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    static int64_t t0;
    int64_t us = t.tv_sec * 1000000LL + t.tv_nsec / 1000;
    if (!t0) t0 = us - 1000000;
    return us - t0;
}
int64_t esp_timer_get_time(void) { return real_us() + s_skip_us; }
static uint32_t tick_ms(void) { return (uint32_t)(real_us() / 1000); }
static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
const char *esp_err_to_name(esp_err_t e) { return e == ESP_OK ? "ESP_OK" : "error"; }
const esp_app_desc_t *esp_app_get_description(void)
{
    static const esp_app_desc_t d = { "0.5.1", "openvelo", __DATE__, __TIME__, "PC" };
    return &d;
}

static pthread_mutex_t *s_ui;
void ui_lock(void) { pthread_mutex_lock(s_ui); }
void ui_unlock(void) { pthread_mutex_unlock(s_ui); }
static int s_px, s_py, s_down;
bool ui_port_touch_state(int16_t *x, int16_t *y) { *x = s_px; *y = s_py; return s_down; }

static gps_fix_t s_fix;
static int s_gps_off;   /* command 'g 1': the receiver sees no fix, 3 satellites */
static pthread_mutex_t s_fix_m = PTHREAD_MUTEX_INITIALIZER;
void gps_get(gps_fix_t *out) { pthread_mutex_lock(&s_fix_m); *out = s_fix; pthread_mutex_unlock(&s_fix_m); }

const sdcard_info_t *sdcard_info(void)
{
    static const sdcard_info_t i = { .mounted = true, .name = "SIM", .size_mb = 7300 };
    return &i;
}

/* a search finds one made-up power meter, which answers a calibration at once */
static ant_scan_cb_t s_scan_cb_sim;
void ant_set_scan_cb(ant_scan_cb_t cb, void *ctx) { s_scan_cb_sim = cb; }
esp_err_t ant_scan(uint16_t s)
{
    static const ant_scan_result_t r = { .dev_type = ANT_DEV_POWER, .dev_num = 4711, .trans_type = 5, .rssi = -60 };
    if (s && s_scan_cb_sim) { s_scan_cb_sim(&r, false, NULL); s_scan_cb_sim(&r, true, NULL); }
    return ESP_OK;
}
esp_err_t ant_power_zero(void)
{
    static const uint8_t ok[8] = { 0x01, 0xAC, 0xFF, 0xFF, 0xFF, 0xFF, 0x9C, 0x01 };
    ov_calib_page(ok);
    return ESP_OK;
}
esp_err_t ant_connect(uint8_t t, uint16_t n, uint8_t tr) { return ESP_OK; }
void ant_forget(uint8_t t) {}
static int s_hr_on;   /* command 's 1': a paired heart rate sensor is heard, 's 0': it goes silent */
bool ant_live(uint8_t a, uint8_t b) { return a == ANT_DEV_POWER || (s_hr_on && a == ANT_DEV_HR); }
bool ant_nrf_live(uint8_t t) { return false; }
void ant_get(ant_sensors_t *o) { memset(o, 0, sizeof *o); }
void ant_set_wheel_mm(uint16_t mm) {}
float ant_wheel_m(void) { return 2.1f; }
const ant_channel_t *ant_channels(size_t *n) { static ant_channel_t hr = { .dev_type = ANT_DEV_HR, .state = ANT_ST_SEARCHING }; *n = 1; return &hr; }
const char *ant_dev_name(uint8_t t) { return "sensor"; }
int nrf_link_send(uint8_t type, uint8_t cmd, const uint8_t *p, size_t n) { return 0; }
int nrf_link_send_ctrl(uint8_t type, uint8_t grp, uint8_t id, uint8_t val)
{
    if (grp == 1) fprintf(stderr, "beep %u\n", id);   /* no buzzer here: say it in the log */
    return 0;
}

static bool s_rec;
esp_err_t tracklog_start(void) { s_rec = true; return ESP_OK; }
void tracklog_pause(void) {}
void tracklog_resume(void) {}
void tracklog_stop(void) { s_rec = false; }
bool tracklog_discard(void) { return true; }
int tracklog_ascent_m(void) { return 612; }
bool tracklog_active(void) { return s_rec; }
const char *tracklog_filename(void) { return ""; }

void dbglog_set_enabled(bool on) {}
bool dbglog_enabled(void) { return false; }
esp_err_t wifi_aid_start(void) { return ESP_FAIL; }
esp_err_t wifi_aid_start_epo(void) { return ESP_FAIL; }
void wifi_aid_stop(void) {}
void wifi_aid_status(char *o, size_t n) { snprintf(o, n, "simulator: no Wi-Fi"); }
bool wifi_aid_busy(void) { return false; }
static const ov_wifi_seen_t s_seen[] = { { "Casa", -48, false }, { "Ufficio", -61, false }, { "Bar Centrale", -74, true } };
esp_err_t ov_scan_start(void) { return ESP_OK; }
bool ov_scan_busy(void) { return false; }
bool ov_scan_failed(void) { return false; }
int ov_scan_count(void) { return 3; }
const ov_wifi_seen_t *ov_scan_get(int i) { return i >= 0 && i < 3 ? &s_seen[i] : NULL; }
static ov_upload_info_t s_rx;
void ov_upload_start(void) { s_rx = (ov_upload_info_t){ .ssid = "OpenVelo", .password = "00000000", .ready = true, .message = "Simulatore: nessun Wi-Fi vero" }; }
/* command 'd i n': the phone "sends" route i of n; 'd 0 0': it leaves the network; 'd 1 0': one alone that cannot be read */
static void route_from_phone(int i, int n)
{
    if (!i) { ov_upload_left(&s_rx); return; }
    char path[80];
    snprintf(s_rx.received, sizeof s_rx.received, n ? "Dal telefono %d.gpx" : "Rotto %d.gpx", i);
    snprintf(s_rx.message, sizeof s_rx.message, "Percorso ricevuto");
    snprintf(path, sizeof path, OV_ROUTES_DIR "/%s", s_rx.received);
    FILE *f = ov_store_dir(OV_ROUTES_DIR) ? fopen(path, "wb") : NULL;
    if (f) {
        if (n) fprintf(f, "<gpx><trk><trkseg><trkpt lat=\"45.70\" lon=\"9.66\"/><trkpt lat=\"45.7%d\" lon=\"9.68\"/></trkseg></trk></gpx>", i);
        fclose(f);
    }
    ov_upload_count(&s_rx, i, n, f != NULL);
}
bool ov_upload_take_profile(ov_upload_profile_t *out) { (void)out; return false; }
void ov_upload_stop(void) {}
static int s_wifi_from_phone;   /* command 'w 1': the phone "sends" a network */
bool ov_upload_take_wifi(ov_upload_wifi_t *out)
{
    if (!s_wifi_from_phone) return false;
    snprintf(out->ssid, sizeof out->ssid, "Casa %d", s_wifi_from_phone);
    snprintf(out->pass, sizeof out->pass, "password123");
    s_wifi_from_phone = 0;
    return true;
}
void ov_upload_info(ov_upload_info_t *o)
{
    *o = s_rx;
}

/* ---- what main.c does ------------------------------------------------------ */
static void on_ride_mode(ride_mode_t mode) { ui_set_mode(mode); }
static void start_ride(void) { ride_start(); }
static void end_ride(void) { ride_end(); ui_show_summary(); }
static void recover_ride(void) { ui_toast_icon(UI_TOAST_UNDO, "Corsa recuperata"); }
static void drop_ride(void) { ui_toast_icon(UI_TOAST_TRASH, "Corsa scartata"); }
static void discard_ride(void) { ride_end(); ui_toast_icon(UI_TOAST_TRASH, "Corsa scartata"); }
static void sim_screen(bool on) { (void)on; }   /* the black cover of ov_power shows it */
static void nothing(void) {}

static bool s_off;           /* "switched off": black screen until the power key is pressed */
static char **s_argv;
static void power_off_sim(void) { ov_pages_save_now(); s_off = true; }   /* saves as main.c */

static void restart_sim(void) { ov_pages_save_now(); ui_show_restarting(); ride_end(); fprintf(stderr, "sim: restart\n"); fflush(stdout); execv(s_argv[0], s_argv); }

/* one frame of the nRF: the keys work as in the firmware, but the route of the simulator stays when a ride starts */
static void key(uint8_t k, uint8_t evt)
{
    static const ov_keyflow_ops_t ops = { .power_off = power_off_sim, .end_ride = end_ride };
    if (s_off) {   /* power on: the firmware starts again from the boot screen */
        if (k == KEY_POWER) { fflush(stdout); execv(s_argv[0], s_argv); }
        return;
    }
    ov_keyflow(&ops, k, evt);
}

/* k <key> 0 = click, 1 = held and let go, 2 = held, still down, 3 = let go */
static void key_cmd(uint8_t k, int how)
{
    if (how == 0) key(k, KEY_EVT_CLICK);
    if (how == 1 || how == 2) key(k, KEY_EVT_LONG_START);
    if (how == 1 || how == 3) key(k, KEY_EVT_LONG_RELEASE);
}

/* ---- the simulated ride ----------------------------------------------------- */
#define TRACK_MAX 4000
static double s_lat[TRACK_MAX], s_lon[TRACK_MAX];
static int s_n, s_seg;
static double s_in_seg, s_kmh = 18;

static double metres(int i)
{
    double dn = (s_lat[i + 1] - s_lat[i]) * 111320, de = (s_lon[i + 1] - s_lon[i]) * 111320 * cos(s_lat[i] * M_PI / 180);
    return hypot(dn, de);
}

static int s_bpm, s_watts;   /* from the sensors, 0 = none */

static void ride_step(double dt)
{
    if (s_bpm) stats_update(STAT_HR, s_bpm);
    if (s_watts) stats_update(STAT_POWER, s_watts);
    double kmh = s_seg + 1 < s_n ? s_kmh : 0;
    s_in_seg += kmh / 3.6 * dt;
    while (s_seg + 1 < s_n && s_in_seg >= metres(s_seg)) s_in_seg -= metres(s_seg++);
    int i = s_seg + 1 < s_n ? s_seg : s_n - 2;
    double len = metres(i), t = s_seg + 1 < s_n && len > 0 ? s_in_seg / len : 1;
    time_t now = time(NULL);
    struct tm u;
    gmtime_r(&now, &u);
    pthread_mutex_lock(&s_fix_m);
    s_fix = (gps_fix_t){ .valid = true, .fix_quality = 1, .sats_used = 11, .sats_in_view = 20, .hdop = 0.9f,
                         .lat = s_lat[i] + t * (s_lat[i + 1] - s_lat[i]), .lon = s_lon[i] + t * (s_lon[i + 1] - s_lon[i]),
                         .course_deg = (float)fmod(atan2((s_lon[i + 1] - s_lon[i]) * cos(s_lat[i] * M_PI / 180), s_lat[i + 1] - s_lat[i]) * 180 / M_PI + 360, 360),
                         .alt_m = 150, .speed_kmh = (float)kmh, .hh = u.tm_hour, .mm = u.tm_min, .ss = u.tm_sec,
                         .day = u.tm_mday, .mon = u.tm_mon + 1, .year = u.tm_year % 100,
                         .sentences = 1, .last_rx_ms = now_ms() };
    if (s_gps_off) { s_fix.valid = false; s_fix.fix_quality = 0; s_fix.sats_used = 0; s_fix.sats_in_view = 3; s_fix.baud = 9600; }
    gps_fix_t fix = s_fix;
    pthread_mutex_unlock(&s_fix_m);
    ui_set_gps(&fix);
    stats_update(STAT_SPEED, fix.speed_kmh);
    stats_update(STAT_ALTITUDE, fix.alt_m);
    sun_set_position(fix.lat, fix.lon);
    if (fix.valid) route_track(fix.lat, fix.lon, fix.course_deg, fix.speed_kmh);   /* as main.c */
    if (ride_recording()) trail_add(fix.lat, fix.lon);
    trip_gps(&fix);
    mapview_set_position(fix.lat, fix.lon, true);
    ride_speed(fix.speed_kmh, true);
    mapview_update_speed(fix.speed_kmh, true);
}

/* ---- screen ---------------------------------------------------------------- */
static uint16_t s_fb[W * H], s_buf[W * H];
static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    int w = a->x2 - a->x1 + 1;
    for (int y = a->y1; y <= a->y2; y++, px += w * 2) memcpy(&s_fb[y * W + a->x1], px, (size_t)w * 2);
    lv_display_flush_ready(d);
}
static void pointer_cb(lv_indev_t *i, lv_indev_data_t *data)
{
    data->point.x = s_px;
    data->point.y = s_py;
    data->state = s_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    ov_beep_touch(s_down, s_px, s_py);
}

/* no radio in the simulator: the rows are shown so the pages can be seen. The phone of command l; forgetting takes about 3 s */
static bool s_phone_paired, s_forget_fails, s_phone_unknown;
static ov_bt_forget_t s_forget;
static time_t s_forget_at;
bool ov_bt_available(void) { return true; }
void ov_bt_apply(void) {}
ov_bt_phone_t ov_bt_phone(void) { return s_phone_unknown ? OV_BT_PHONE_UNKNOWN : !s_phone_paired ? OV_BT_PHONE_NONE : ov_conn_bt(true) == OV_CONN_FULL ? OV_BT_PHONE_LINKED : OV_BT_PHONE_PAIRED; }
void ov_bt_forget(void) { s_forget = OV_BT_FORGET_BUSY; s_forget_at = time(NULL) + 3; }
ov_bt_forget_t ov_bt_forget_state(void)
{
    if (s_forget == OV_BT_FORGET_BUSY && time(NULL) >= s_forget_at) {
        s_forget = s_forget_fails ? OV_BT_FORGET_FAILED : OV_BT_FORGET_DONE;
        if (!s_forget_fails) { s_phone_paired = false; ov_conn_bt_link(false); }
    }
    return s_forget;
}

static void sim_pair_answer(bool match) { fprintf(stderr, "pairing answer: %s\n", match ? "match" : "no match"); }

static void command(char *line, lv_display_t *d)
{
    int a = 0, b = 0, c = 0;
    int n = sscanf(line + 1, "%d %d %d", &a, &b, &c);
    ui_lock();
    if (line[0] == 'p' && n == 3) { s_px = a; s_py = b; s_down = c != 0; lv_timer_handler(); usleep(15000); lv_timer_handler(); }
    else if (line[0] == 'k' && n == 2) key_cmd((uint8_t)a, b);
    else if (line[0] == 'v' && n == 1 && a >= 0 && a <= 100) s_kmh = a;
    else if (line[0] == 't' && n == 1) { config_get()->theme_auto = 0; config_get()->theme = a ? THEME_LIGHT : THEME_DARK; theme_set(config_get()->theme); }
    else if (line[0] == 'd' && n == 2) route_from_phone(a, b);
    else if (line[0] == 'h' && n == 3) { s_bpm = a; s_watts = b; config_get()->ftp_w = c; }   /* h 150 220 250: heart rate, power (0 = no sensor), FTP */
    else if (line[0] == 'm' && n == 3 && c >= 0) { if (a >= 0) config_get()->remind_min[0] = (uint8_t)a; if (b >= 0) config_get()->remind_min[1] = (uint8_t)b; s_skip_us += c * 60000000LL; ride_step(0); }   /* a new position at once: the last one is minutes old now */
    else if (line[0] == 'g' && n == 1) s_gps_off = a;
    else if (line[0] == 'x' && n == 1) {
        app_cfg_t *cfg = config_get();
        uint32_t now = (uint32_t)time(NULL);
        cfg->tz_min = 0;
        int tz = 20 * 60 - (int)((now + config_tz_s(now)) / 60 % 1440);   /* 20:00: wide digits */
        cfg->tz_min = (int16_t)(tz > 720 ? tz - 1440 : tz);
        cfg->bt_on = a != 0;
        ov_conn_wifi_up(-50);
        ov_bar_apply();
        ov_bar_set_lock(true);
        ov_bar_set_rec(2);
        ov_bar_set_temp(-1000);
        ov_bar_set_battery(100);
    }
    else if (line[0] == 'w' && n == 1) s_wifi_from_phone = a;
    else if (line[0] == 'l' && n >= 2) {   /* links: phone 0/1 (1 also pairs it), signal of the network in dBm (1 = no network), 1 = forgetting the phone fails, 2 = stored phone not readable */
        ov_conn_bt_link(a != 0);
        if (a) s_phone_paired = true;
        s_forget_fails = c == 1;
        s_phone_unknown = c == 2;
        if (b > 0) ov_conn_wifi_down(); else ov_conn_wifi_up(b);
    }
    else if (line[0] == 'u' && n == 1) { if (a) ov_net_claim(OV_NET_TIME); else ov_net_release(OV_NET_TIME); }   /* u1 a function uses the Wi-Fi, u0 no more */
    else if (line[0] == 'b' && n == 1 && a >= 0 && a <= 100) ui_set_battery((uint8_t)a, 3300);
    else if (line[0] == 'n' && n == 1) {   /* a phone notification: 0 short, 1 long with accents, 2 title only, 3 Cyrillic + Latin-1, 7 iPhone call, 8 iPhone calendar, 9 the name of that app comes */
        static const char *const title[] = { "Marta", "Gruppo Bici Bergamo", "Promemoria", "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82" };
        static const char *const text[] = { "Ci vediamo alle 9?", "Domani giro lungo: partenza alle 7.30 dal parcheggio, portate acqua e una camera d'aria. Pi\xC3\xB9 tardi il percorso.", "", "\xD0\x9A\xD0\xB0\xD0\xBA \xD0\xB4\xD0\xB5\xD0\xBB\xD0\xB0? Caff\xC3\xA8 pi\xC3\xB9 tardi" };
        static const char *const app[] = { "net.whatsapp.WhatsApp", "com.apple.MobileSMS", "com.apple.mobilemail", "ph.telegra.Telegraph" };
        ov_notify_t m = { .id = 1 };
        if (a >= 0 && a < 4) {
            snprintf(m.app, sizeof m.app, "%s", app[a]);
            snprintf(m.title, sizeof m.title, "%s", title[a]);
            snprintf(m.text, sizeof m.text, "%s", text[a]);
            ui_notify_push(&m);
        } else if (a == 4) {   /* the record of the Android app (silent), through the same parser as the radio */
            const char *t = "Android", *x = "Messaggio dal telefono Android";
            uint8_t rec[96] = { 1, 1, 7, 0, 0, 0, OV_NOTIFY_F_SILENT, 2, 'a', 'n', (uint8_t)strlen(t) };
            size_t p = 11;
            memcpy(rec + p, t, strlen(t)); p += strlen(t);
            rec[p++] = (uint8_t)strlen(x);
            memcpy(rec + p, x, strlen(x)); p += strlen(x);
            ui_notify_wire(rec, p);
        } else if (a == 7) {   /* a call from an iPhone: ANCS sends no call flag, the app id says it */
            snprintf(m.app, sizeof m.app, "com.apple.mobilephone");
            snprintf(m.title, sizeof m.title, "Marta");
            snprintf(m.text, sizeof m.text, "Chiamata in arrivo");
            ui_notify_push(&m);
        } else if (a == 8) {   /* an app whose name the iPhone has not said yet */
            snprintf(m.app, sizeof m.app, "com.apple.mobilecal");
            snprintf(m.title, sizeof m.title, "Riunione");
            snprintf(m.text, sizeof m.text, "Oggi alle 15");
            ui_notify_push(&m);
        } else if (a == 9) {
            ui_notify_app_name("com.apple.mobilecal", "Calendario");
        } else if (a == 5) {   /* pairing code of a phone */
            ui_show_pair(123456, sim_pair_answer);
        } else if (a == 6) {   /* a ride question: a pairing code asked now is refused */
            ui_show_end_ride_popup();
        }
    }
    else if (line[0] == 'a' && n == 3) {   /* a 0 4 0: the daily check has found this version */
        char v[OV_NEWVER_LEN];
        snprintf(v, sizeof v, "%d.%d.%d", a, b, c);
        ov_newver_found(v, 0);
    }
    else if (line[0] == 'c' && n == 1) ui_set_charging(a != 0);   /* c1 on the charger, c0 off */
    else if (line[0] == 's' && n == 1) {
        s_hr_on = a != 0;
        if (s_hr_on && !config_get()->nsensors) config_get()->sensors[config_get()->nsensors++] = (cfg_sensor_t){ .dev_num = 1, .dev_type = ANT_DEV_HR };
    }
    else if (line[0] == 'r') { s_seg = 0; s_in_seg = 0; route_load(getenv("OV_SIM_ROUTE") ? getenv("OV_SIM_ROUTE") : "demo.gpx", false); }
    else if (line[0] == 'f') {
        lv_timer_handler();
        lv_refr_now(d);
        if (s_off) memset(s_fb, 0, sizeof s_fb);   /* switched off */
        if (fwrite(s_fb, 1, sizeof s_fb, stdout) != sizeof s_fb || fflush(stdout)) exit(1);
    }
    ui_unlock();
}

int main(int argc, char **argv)
{
    s_argv = argv;
    if (argc != 3) { fprintf(stderr, "usage: %s CARD_DIR TRACK.txt\n", argv[0]); return 2; }
    s_card = argv[1];
    FILE *f = __real_fopen(argv[2], "r");
    while (f && s_n < TRACK_MAX && fscanf(f, "%lf %lf", &s_lat[s_n], &s_lon[s_n]) == 2) s_n++;
    if (s_n < 2) { fprintf(stderr, "no track\n"); return 1; }
    fclose(f);

    s_ui = new_mutex();
    lv_init();
    ui_fonts_init();
    lv_tick_set_cb(tick_ms);
    lv_display_t *d = lv_display_create(W, H);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, s_buf, NULL, sizeof s_buf, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush_cb);
    lv_indev_t *in = lv_indev_create();
    lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(in, pointer_cb);
    lv_obj_set_style_text_font(lv_layer_top(), ui_font(&lv_font_montserrat_14), 0);
    lv_obj_set_style_text_font(lv_screen_active(), ui_font(&lv_font_montserrat_14), 0);

    ui_lock();
    stats_init();
    health_init();
    config_load();
    l10n_set(config_get()->language);
    fields_init();
    sun_init();
    ui_create();
    ui_set_actions(start_ride, nothing, nothing);
    ui_set_power_off_cb(power_off_sim);
    ui_set_restart_cb(restart_sim);
    ui_power_init(sim_screen, power_off_sim, NULL);
    ui_set_end_ride_cb(end_ride);
    ui_set_discard_ride_cb(discard_ride);
    ride_init(on_ride_mode);
    if (getenv("OV_SIM_CUT")) ui_show_recover(24.3f, recover_ride, drop_ride);   /* the ride recorder is a stub here */
    ui_set_sd(true, "SIM", 7300);
    ui_set_battery(82, 3900);
    mapview_init();
    route_load(getenv("OV_SIM_ROUTE") ? getenv("OV_SIM_ROUTE") : "demo.gpx", false);   /* OV_SIM_ROUTE: another file of the card */
    ui_maps_changed();
    ui_boot_ready();
    ui_unlock();

    uint32_t last = tick_ms(), last_tick = 0;
    char line[64];
    size_t len = 0;
    for (;;) {
        struct pollfd p = { .fd = 0, .events = POLLIN };
        if (poll(&p, 1, 10) > 0) {
            char ch;
            while (read(0, &ch, 1) == 1) {
                if (ch != '\n') { if (len + 1 < sizeof line) line[len++] = ch; }
                else { line[len] = 0; len = 0; command(line, d); }
                if (poll(&p, 1, 0) <= 0) break;
            }
            if (p.revents & (POLLHUP | POLLERR) && !(p.revents & POLLIN)) return 0;
        }
        ui_lock();
        uint32_t now = tick_ms();
        if (now - last >= 1000) {   /* the receiver reports once a second */ ride_step((now - last) / 1000.0); last = now; }
        if (now - last_tick >= 1000) { ui_tick(now / 1000); health_tick(); ov_hist_tick(); last_tick = now; }
        lv_timer_handler();
        ui_unlock();
    }
}
