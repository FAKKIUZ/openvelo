/* Host test of app/main/tracklog.c: the metres climbed in the ride, as a data page asks for them, and the slope of records, laps and ride.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_mac.h"
#include "ant.h"
#include "config.h"
#include "fit.h"
#include "gps.h"
#include "health.h"
#include "ov_profile.h"
#include "ov_recover.h"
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
static float s_alt, s_baro_alt, s_dist, s_noise;
static bool s_baro;
bool utc_now(uint32_t *t) { *t = 1800000000u + (uint32_t)(s_us / 1000000); return s_clock; }
uint32_t utc_from_civil(uint16_t y, uint8_t mo, uint8_t d, uint8_t h, uint8_t mi, uint8_t s) { (void)y; (void)mo; (void)d; (void)h; (void)mi; (void)s; return 946684800u; }
const sdcard_info_t *sdcard_info(void) { static sdcard_info_t i; i.mounted = s_card; return &i; }
bool ov_store_dir(const char *path) { (void)path; return true; }
bool ov_store_ready(void) { return s_card; }
void gps_get(gps_fix_t *g)
{
    memset(g, 0, sizeof *g);
    g->valid = s_fix;
    g->alt_m = s_alt + ((s_us / 5000000) % 2 ? s_noise : -s_noise);   /* moves every 5 s */
    g->speed_kmh = 20;
    g->last_rx_ms = (uint32_t)(s_us / 1000);
}

/* the file: accepts everything; the climb must be readable while a record is being written */
static int16_t s_grade, s_lap_grade, s_avg_grade;   /* of the last record, lap and ride, 1/100 % */
static bool s_recovering;   /* at the start of the unit: no lock */
static FILE *const k_file = (FILE *)&s_held;
esp_err_t fit_open(fit_writer_t *w, const char *path)
{
    if (s_recovering) fclose(fopen(path, "wb"));   /* it is renamed afterwards */
    w->f = k_file;
    return ESP_OK;
}
esp_err_t fit_write(fit_writer_t *w, uint8_t l, const fit_mesg_t *m, const void *p, size_t n)
{
    (void)w; (void)l; (void)n;
    assert(s_held || s_recovering);
    tracklog_ascent_m();
    const uint8_t *b = p;
    for (int i = 0; m->global == 20 && i < m->nfields; b += m->fields[i++].size) {   /* a record: keep its slope */
        if (m->fields[i].num == 9) memcpy(&s_grade, b, sizeof s_grade);
    }
    b = p;
    for (int i = 0; (m->global == 18 || m->global == 19) && i < m->nfields; b += m->fields[i++].size) {   /* session, lap: the average */
        if (m->global == 18 && m->fields[i].num == 52) memcpy(&s_avg_grade, b, sizeof s_avg_grade);
        if (m->global == 19 && m->fields[i].num == 45) memcpy(&s_lap_grade, b, sizeof s_lap_grade);
    }
    return ESP_OK;
}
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
bool stats_baro_alt(float *alt_m) { if (s_baro) *alt_m = s_baro_alt; return s_baro; }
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
float trip_distance_m(void) { return s_dist; }
static uint32_t s_laps;
static float s_lap_from, s_prev_lap;
uint32_t trip_laps(void) { return s_laps; }
float trip_lap_distance_m(void) { return s_dist - s_lap_from; }
uint32_t trip_lap_time_ms(void) { return 0; }
uint32_t trip_prev_lap_time_ms(void) { return 0; }
float trip_prev_lap_distance_m(void) { return s_prev_lap; }
bool trip_prev_lap_manual(void) { return false; }
bool ride_recording(void) { return true; }

static void at(float alt) { s_alt = alt; s_us += 1000000; tracklog_tick(); }

/* one second at `kmh` on a slope of `pct`; the altitude from the pressure is 50 m lower than that of the satellites */
static void ride(float kmh, float pct)
{
    s_dist += kmh / 3.6f;
    s_alt += kmh / 3.6f * pct / 100;
    s_baro_alt = s_alt - 50;
    s_grade = 32000;   /* neither a slope nor "none": a record must be written */
    at(s_alt);
}
static void ride_s(int s, float kmh, float pct) { while (s-- > 0) ride(kmh, pct); }
static bool none(void) { return s_grade == FIT_INV_S16; }
static bool is(float pct) { return !none() && fabsf(s_grade / 100.0f - pct) < 0.1f; }
static bool avg(int16_t grade, float pct) { return fabsf(grade / 100.0f - pct) < 0.1f; }
static void new_ride(void)
{
    tracklog_stop();
    s_dist = s_lap_from = 0; s_alt = 300; s_baro_alt = s_alt - 50; s_baro = s_fix = s_clock = s_card = true;
    s_us += 60000000;
    assert(tracklog_start() == ESP_OK);
}

static void slope(void)
{
    static const float k_kmh[] = { 5, 7, 10, 11.5f, 20, 60 };
    for (unsigned i = 0; i < sizeof k_kmh / sizeof *k_kmh; i++) {
        for (int pct = -12; pct <= 12; pct += 12) {
            new_ride();
            ride(k_kmh[i], pct); assert(none());               /* nothing behind yet */
            ride_s(35, k_kmh[i], pct); assert(is(pct));
        }
    }
    new_ride(); ride_s(60, 3, 8); assert(none());              /* 30 records are 25 m */

    /* how far back: 10 s at speed; slowly the first record at 60 m, so the slope before that is forgotten */
    new_ride(); ride_s(40, 20, 0); ride_s(9, 20, 8); assert(!is(8)); ride(20, 8); assert(is(8));
    new_ride(); ride_s(40, 9, 0); ride_s(23, 9, 8); assert(!is(8)); ride(9, 8); assert(is(8));

    /* standing: the last slope goes away within 30 s */
    new_ride(); ride_s(40, 7, 8); ride_s(5, 0, 0); assert(!none());
    ride_s(25, 0, 0); assert(none());

    /* pressure lost and back, 50 m apart: the satellites at once, no false slope */
    new_ride(); ride_s(40, 8, 8);
    s_baro = false; ride_s(40, 8, 8); assert(is(8));
    s_baro = true;
    for (int i = 0; i < 40; i++) { ride(8, 8); assert(is(8)); }
    /* pressure that comes and goes: a slope at every record */
    for (int i = 0; i < 100; i++) { s_baro = i % 20 < 12; ride(8, 8); assert(is(8)); }
    /* too slow for the satellites: missing only while the pressure is */
    new_ride(); ride_s(40, 6, 8);
    for (int i = 0; i < 100; i++) { s_baro = i % 20 < 12; ride(6, 8); assert(s_baro ? is(8) : none()); }
    /* no altitude at all for a moment: it goes on */
    new_ride(); ride_s(40, 7, 8);
    s_baro = s_fix = false; ride(7, 8); assert(none());
    s_baro = s_fix = true; ride(7, 8); assert(is(8));

    /* satellites only, 3 m of noise: wrong by 5 % at most, 3 % from 13 km/h (100 m in 30 s) */
    static const float k_noisy[] = { 8, 13, 20, 40 };
    for (int i = 0; i < 4; i++) {
        new_ride(); s_baro = false; s_noise = 1.5f;
        ride_s(40, k_noisy[i], 8);
        for (int j = 0; j < 60; j++) { ride(k_noisy[i], 8); assert(!none() && fabsf(s_grade / 100.0f - 8) < (i ? 3.1f : 5.1f)); }
        s_noise = 0;
    }

    /* the average of the ride: never the pressure against the satellites */
    new_ride(); s_baro = false; ride_s(20, 20, 6); s_baro = true; ride_s(200, 20, 6);
    s_baro = false; ride_s(20, 20, 6); tracklog_stop(); assert(avg(s_avg_grade, 6));
    new_ride(); ride_s(20, 20, 6); s_baro = false; ride_s(200, 20, 6);    /* the pressure for a short part only */
    tracklog_stop(); assert(avg(s_avg_grade, 6));
    new_ride(); s_baro = s_fix = false; ride_s(60, 20, 6); tracklog_stop(); assert(s_avg_grade == FIT_INV_S16);

    /* laps: each its own average, the ride that of both */
    new_ride(); ride_s(100, 20, 8);
    s_prev_lap = s_lap_from = s_dist; s_laps++;
    ride(20, 8); assert(avg(s_lap_grade, 8));
    ride_s(99, 20, -4); tracklog_stop(); assert(avg(s_lap_grade, -4) && avg(s_avg_grade, 2.06f));

    /* a long pause, 20 m more afterwards: not a climb; in a short one it counts */
    new_ride(); ride_s(50, 20, 6);
    tracklog_pause(); s_us += 600000000; s_alt += 20; tracklog_resume();
    ride_s(50, 20, 6); tracklog_stop(); assert(avg(s_avg_grade, 6) && avg(s_lap_grade, 6));
    new_ride(); ride_s(50, 20, 6);
    tracklog_pause(); s_us += 20000000; s_alt += 20; tracklog_resume();
    ride_s(50, 20, 6); tracklog_stop(); assert(avg(s_avg_grade, 9.6f));

    new_ride(); ride_s(40, 7, 8);
    /* a short pause changes nothing, after a long one the pressure may be another */
    tracklog_pause(); s_us += 20000000; tracklog_resume();
    ride(7, 8); assert(is(8));
    tracklog_pause(); s_us += 40000000; s_alt += 5; tracklog_resume();
    ride(7, 8); assert(none());
    for (int i = 0; i < 40; i++) { ride(7, 8); assert(none() || is(8)); }
    assert(is(8));
    tracklog_stop();
}

/* a ride cut off by a power loss: 100 s at +8 %, a lap, 100 s at -4 % with an hour of pause and 20 m more in the middle */
static char s_cut_path[] = "/tmp/ov_tracklog_XXXXXX";
bool ov_recover_is_open(const char *path) { (void)path; return true; }
bool ov_recover_find(const char *dir, char *out, size_t size) { (void)dir; snprintf(out, size, "%s", s_cut_path); return true; }
size_t ov_recover_scan(FILE *f, ov_rec_cb_t rec, ov_lap_cb_t lap, void *ctx)
{
    (void)f;
    float alt = 300;
    for (uint32_t i = 0; i < 200; i++) {
        ov_rec_t r = { .timestamp = 1000 + i + (i >= 150 ? 3600 : 0), .distance = i * 500, .lat = FIT_INV_S32, .lon = FIT_INV_S32,
                       .speed = 5000, .power = FIT_INV_U16, .calories = FIT_INV_U16, .grade = FIT_INV_U16,
                       .heart_rate = FIT_INV_U8, .cadence = FIT_INV_U8, .temperature = FIT_INV_S8 };
        alt += i < 100 ? 0.4f : i == 150 ? 20 : -0.2f;
        r.altitude = (uint16_t)((alt + 500) * 5 + 0.5f);
        rec(&r, ctx);
        if (i == 99) lap(r.timestamp, ctx);
    }
    return 20;
}

static void recovered(void)
{
    int fd = mkstemp(s_cut_path);
    assert(fd >= 0 && write(fd, "01234567890123456789", 20) == 20 && close(fd) == 0);
    float km;
    assert(tracklog_interrupted(&km) && fabsf(km - 0.995f) < 0.001f);
    s_recovering = true;
    assert(tracklog_recover());
    s_recovering = false;
    assert(avg(s_lap_grade, -4) && avg(s_avg_grade, 2.06f));
    char old[sizeof s_cut_path + 4];
    snprintf(old, sizeof old, "%s.old", s_cut_path);
    assert(remove(s_cut_path) == 0 && remove(old) == 0);
}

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
    slope();
    recovered();
    assert(!s_held);
    puts("PASS: climb of the ride, slope of records, laps and ride");
    return 0;
}
