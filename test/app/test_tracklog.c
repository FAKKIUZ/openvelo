/* Host test of app/main/tracklog.c: the metres climbed in the ride, as a data page asks for them.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_mac.h"
#include "ant.h"
#include "config.h"
#include "fit.h"
#include "gps.h"
#include "health.h"
#include "ov_profile.h"
#include "ov_store.h"
#include "ride.h"
#include "route.h"
#include "sdcard.h"
#include "shifting.h"
#include "stats.h"
#include "tracklog.h"
#include "trip.h"
#include "utc.h"

/* the lock: only one holder, and nobody may ask for the climb and wait for it */
static int s_held;
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &s_held; }
int xSemaphoreTake(SemaphoreHandle_t s, unsigned wait) { (void)s; (void)wait; assert(!s_held); s_held = 1; return 1; }
int xSemaphoreGive(SemaphoreHandle_t s) { (void)s; assert(s_held); s_held = 0; return 1; }

static int64_t s_us = 1000000;
int64_t esp_timer_get_time(void) { return s_us; }
static bool s_clock = true, s_card = true, s_fix = true;
static float s_alt;
bool utc_now(uint32_t *t) { *t = 1800000000u + (uint32_t)(s_us / 1000000); return s_clock; }
uint32_t utc_from_civil(uint16_t y, uint8_t mo, uint8_t d, uint8_t h, uint8_t mi, uint8_t s) { (void)y; (void)mo; (void)d; (void)h; (void)mi; (void)s; return 946684800u; }
const sdcard_info_t *sdcard_info(void) { static sdcard_info_t i; i.mounted = s_card; return &i; }
bool ov_store_dir(const char *path) { (void)path; return true; }
bool ov_store_ready(void) { return s_card; }
void gps_get(gps_fix_t *g)
{
    memset(g, 0, sizeof *g);
    g->valid = s_fix;
    g->alt_m = s_alt;
    g->speed_kmh = 20;
    g->last_rx_ms = (uint32_t)(s_us / 1000);
}

/* the file: accepts everything; the climb must be readable while a record is being written */
static FILE *const k_file = (FILE *)&s_held;
esp_err_t fit_open(fit_writer_t *w, const char *path) { (void)path; w->f = k_file; return ESP_OK; }
esp_err_t fit_write(fit_writer_t *w, uint8_t l, const fit_mesg_t *m, const void *p, size_t n) { (void)w; (void)l; (void)m; (void)p; (void)n; assert(s_held); tracklog_ascent_m(); return ESP_OK; }
esp_err_t fit_raw(fit_writer_t *w, const void *d, size_t n) { (void)w; (void)d; (void)n; return ESP_OK; }
void fit_sync(fit_writer_t *w) { (void)w; }
esp_err_t fit_close(fit_writer_t *w) { w->f = NULL; return ESP_OK; }

static app_cfg_t s_cfg;
app_cfg_t *config_get(void) { return &s_cfg; }
int32_t config_tz_s(uint32_t utc) { (void)utc; return 0; }
int esp_efuse_mac_get_default(uint8_t *mac) { memset(mac, 1, 6); return 0; }
void ant_get(ant_sensors_t *a) { memset(a, 0, sizeof *a); }
bool ant_live(uint8_t a, uint8_t b) { (void)a; (void)b; return false; }
const ant_channel_t *ant_channels(size_t *n) { *n = 0; return NULL; }
void stats_get(stat_id_t id, stat_values_t *v) { (void)id; memset(v, 0, sizeof *v); }
uint32_t stats_session_ms(void) { return 0; }
bool stats_baro_alt(float *alt_m) { (void)alt_m; return false; }
int health_age(void) { return 0; }
int health_max_hr(void) { return 180; }
int health_lthr(void) { return 160; }
float health_kcal(void) { return 0; }
bool health_pwr_zones_available(void) { return false; }
uint32_t health_hr_zone_ms(int z) { (void)z; return 0; }
uint32_t health_pwr_zone_ms(int z) { (void)z; return 0; }
const ov_profile_t *ov_profile(int i) { (void)i; return NULL; }
int ov_profile_current(void) { return 0; }
bool route_loaded(void) { return false; }
const char *route_name(void) { return ""; }
void route_title(const char *f, char *t, size_t n) { (void)f; if (n) t[0] = 0; }
void shifting_get(shifting_t *g) { memset(g, 0, sizeof *g); }
void shifting_clear_changes(void) { }
bool shifting_next_change(shift_change_t *c) { (void)c; return false; }
float trip_distance_m(void) { return 0; }
uint32_t trip_laps(void) { return 0; }
float trip_lap_distance_m(void) { return 0; }
uint32_t trip_lap_time_ms(void) { return 0; }
uint32_t trip_prev_lap_time_ms(void) { return 0; }
float trip_prev_lap_distance_m(void) { return 0; }
bool trip_prev_lap_manual(void) { return false; }
bool ride_recording(void) { return true; }

static void at(float alt) { s_alt = alt; s_us += 1000000; tracklog_tick(); }

int main(void)
{
    assert(tracklog_ascent_m() == -1);                     /* no ride yet */
    s_fix = false;
    assert(tracklog_start() == ESP_OK);
    at(100); assert(tracklog_ascent_m() == -1);            /* a ride without an altitude */
    s_fix = true;
    at(100); assert(tracklog_ascent_m() == 0);
    at(103); assert(tracklog_ascent_m() == 0);             /* less than the noise */
    at(110); assert(tracklog_ascent_m() == 10);
    at(90);  assert(tracklog_ascent_m() == 10);            /* going down takes nothing away */
    at(120); assert(tracklog_ascent_m() == 40);
    s_fix = false;
    at(500); assert(tracklog_ascent_m() == 40);            /* no satellites: the last value stays */
    tracklog_pause(); at(600); assert(tracklog_ascent_m() == 40);
    assert(tracklog_start() == ESP_OK && tracklog_ascent_m() == 40);   /* already recording: nothing starts again */
    tracklog_stop(); assert(tracklog_ascent_m() == 40);    /* for the summary */

    s_clock = false;                                       /* the next ride waits for the clock: not the old climb */
    assert(tracklog_start() == ESP_OK && tracklog_ascent_m() == -1);
    s_clock = s_fix = true;
    at(200); at(230); assert(tracklog_ascent_m() == 30);
    tracklog_stop();
    s_card = false;                                        /* nor when it cannot be recorded */
    assert(tracklog_start() != ESP_OK && tracklog_ascent_m() == -1);
    assert(!s_held);
    puts("PASS: climb of the ride");
    return 0;
}
