/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/health.c
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (real time between ticks, calories from the heart rate), comments edited (vendor references removed); see UPSTREAM.md. */
/*
 * Rider profile, calories and training zones. See health.h.
 *
 * Once a second the best source decides the rate. Power and speed follow the
 * vendor firmware (see upstream c606-oss docs/HARDWARE.md); the heart rate
 * is ours.
 *   power meter:  kcal/s = W / 990         (1 kJ of work ~ 1.01 kcal; the
 *                                           usual ~24 % metabolic efficiency)
 *   heart rate:   Keytel et al. 2005, kcal/min =
 *                   male   (-55.0969 + 0.6309 HR + 0.1988 kg + 0.2017 age) / 4.184
 *                   female (-20.4022 + 0.4472 HR - 0.1263 kg + 0.0740 age) / 4.184
 *                 (the vendor adds the weight term for women; the paper
 *                 subtracts it, which is what we do)
 *                 With a resting HR in the profile: the paper's other
 *                 equation, which knows the fitness (see hr_kcal_min()).
 *   speed only:   kcal/s = MET x kg / 3600 with the vendor's MET steps for
 *                 cycling: 4.2 below 16 km/h, 6.3 / 8.4 / 10.5 / 12.6 / 14.7
 *                 from 16 / 19.2 / 22.4 / 25.6 / 30.6 km/h, 16.8 from 32.
 */
#include <string.h>
#include <time.h>
#include "esp_timer.h"

#include "health.h"
#include "config.h"
#include "ant.h"
#include "gps.h"
#include "stats.h"
#include "utc.h"

#define GPS_FRESH_MS 3000
#define HR_FIT_PCT_MAX 57     /* Keytel's exercise started here, in percent of max HR */
#define HR_REST_DEFAULT 60    /* bpm, when the profile has none */
#define VO2MAX_LOW   25.0f    /* ml/min/kg: an estimate outside these is not believed; limits chosen by us, not from a study */
#define VO2MAX_HIGH  65.0f
#define TICK_CAP_MS  5000     /* a longer gap between two ticks counts as this much */

/* zone lower bounds in percent of the reference value */
static const uint8_t k_hr_pct_max[HR_ZONES]   = { 50, 60, 70, 80, 90 };
static const uint8_t k_hr_pct_lthr[HR_ZONES]  = { 68, 85, 90, 95, 100 };
static const uint8_t k_pwr_pct_ftp[PWR_ZONES] = { 0, 55, 75, 90, 105, 120, 150 };

static float s_kcal;
static const char *s_source = "--";
static uint32_t s_tick_ms;               /* session time at the last tick */
static uint32_t s_hr_zone_ms[HR_ZONES + 1];
static uint32_t s_pwr_zone_ms[PWR_ZONES + 1];
static int s_hr_zone = -1;               /* zone of the last live HR sample */
static uint32_t s_hr_zone_since_ms;      /* session time when it changed */

void health_init(void)
{
    health_reset();
}

void health_reset(void)
{
    s_kcal = 0;
    s_source = "--";
    s_tick_ms = 0;
    memset(s_hr_zone_ms, 0, sizeof s_hr_zone_ms);
    memset(s_pwr_zone_ms, 0, sizeof s_pwr_zone_ms);
    s_hr_zone = -1;
    s_hr_zone_since_ms = 0;
}

/* ---- profile ------------------------------------------------------------ */

int health_age(void)
{
    uint32_t unix_s;
    uint16_t by = config_get()->birth_year;
    if (!by || !utc_now(&unix_s)) return 0;
    time_t t = (time_t)unix_s;
    struct tm tm;
    gmtime_r(&t, &tm);
    int age = tm.tm_year + 1900 - by;
    return age > 0 && age < 120 ? age : 0;
}

bool health_max_hr_auto(void) { return config_get()->max_hr == 0; }
bool health_lthr_auto(void)   { return config_get()->lthr == 0; }

int health_max_hr(void)
{
    const app_cfg_t *c = config_get();
    if (c->max_hr) return c->max_hr;
    int age = health_age();
    return age ? 220 - age : 180;
}

int health_lthr(void)
{
    const app_cfg_t *c = config_get();
    if (c->lthr) return c->lthr;
    return (health_max_hr() * 89 + 50) / 100;
}

float health_bmi(void)
{
    const app_cfg_t *c = config_get();
    if (!c->weight_kg || !c->height_cm) return 0;
    float h = c->height_cm / 100.0f;
    return c->weight_kg / (h * h);
}

const char *health_bmi_class(float bmi)
{
    if (bmi <= 0) return "--";
    if (bmi < 18.5f) return "underweight";
    if (bmi < 25.0f) return "normal";
    if (bmi < 30.0f) return "overweight";
    return "obese";
}

/* Mifflin-St Jeor resting energy expenditure */
int health_bmr_kcal(void)
{
    const app_cfg_t *c = config_get();
    int age = health_age();
    if (!c->weight_kg || !c->height_cm || !age) return 0;
    float bmr = 10.0f * c->weight_kg + 6.25f * c->height_cm - 5.0f * age + (c->sex ? -161.0f : 5.0f);
    return bmr > 0 ? (int)(bmr + 0.5f) : 0;
}

/* ---- zones -------------------------------------------------------------- */

int health_hr_zone_low(int z)
{
    if (z < 1 || z > HR_ZONES) return 0;
    if (config_get()->hr_zone_mode == HRZ_PCT_LTHR) return (health_lthr() * k_hr_pct_lthr[z - 1] + 50) / 100;
    return (health_max_hr() * k_hr_pct_max[z - 1] + 50) / 100;
}

int health_hr_zone(int bpm)
{
    int z = 0;
    for (int i = 1; i <= HR_ZONES; i++) {
        if (bpm >= health_hr_zone_low(i)) z = i;
    }
    return z;
}

bool health_pwr_zones_available(void) { return config_get()->ftp_w != 0; }

int health_pwr_zone_low(int z)
{
    if (z < 1 || z > PWR_ZONES) return 0;
    return (config_get()->ftp_w * k_pwr_pct_ftp[z - 1] + 50) / 100;
}

int health_pwr_zone(int watts)
{
    if (!health_pwr_zones_available()) return 0;
    int z = 0;
    for (int i = 1; i <= PWR_ZONES; i++) {
        if (watts >= health_pwr_zone_low(i)) z = i;
    }
    return z;
}

uint32_t health_hr_zone_ms(int z)  { return z >= 0 && z <= HR_ZONES ? s_hr_zone_ms[z] : 0; }
uint32_t health_pwr_zone_ms(int z) { return z >= 0 && z <= PWR_ZONES ? s_pwr_zone_ms[z] : 0; }

int health_hr_zone_current(void)
{
    stat_values_t v;
    stats_get(STAT_HR, &v);
    return v.valid && v.live ? health_hr_zone((int)v.cur) : -1;
}

int health_pwr_zone_current(void)
{
    stat_values_t v;
    stats_get(STAT_POWER, &v);
    return v.valid && v.live && health_pwr_zones_available() ? health_pwr_zone((int)v.cur) : -1;
}

uint32_t health_zone_since_ms(void)
{
    return s_hr_zone < 0 ? 0 : stats_session_ms() - s_hr_zone_since_ms;
}

/* ---- calories ----------------------------------------------------------- */

float health_kcal(void) { return s_kcal; }

float health_kcal_per_h(void)
{
    uint32_t ms = stats_session_ms();
    return ms >= 60000 ? s_kcal * 3600000.0f / ms : 0;
}

const char *health_kcal_source(void) { return s_source; }

static float met_for_speed(float kmh)
{
    if (kmh <= 0) return 0;
    if (kmh < 16.0f) return 4.2f;
    if (kmh < 19.2f) return 6.3f;
    if (kmh < 22.4f) return 8.4f;
    if (kmh < 25.6f) return 10.5f;
    if (kmh < 30.6f) return 12.6f;
    if (kmh < 32.0f) return 14.7f;
    return 16.8f;
}

/* kcal/min at rest */
static float rest_kcal_min(float kg)
{
    int bmr = health_bmr_kcal();
    return bmr ? bmr / 1440.0f : kg / 60.0f;   /* profile incomplete: 1 kcal/kg/h */
}

/* Keytel et al. 2005, kcal/min; vo2max in ml/min/kg, 0 = not known */
static float keytel_kcal_min(float bpm, float kg, float age, float vo2max, bool woman)
{
    float kj;
    if (vo2max > 0) {
        kj = woman ? -59.3954f + 0.4498f * bpm + 0.3802f * vo2max + 0.1032f * kg + 0.2735f * age
                   : -95.7735f + 0.6344f * bpm + 0.4044f * vo2max + 0.3942f * kg + 0.2713f * age;
    } else {
        kj = woman ? -20.4022f + 0.4472f * bpm - 0.1263f * kg + 0.0740f * age
                   : -55.0969f + 0.6309f * bpm + 0.1988f * kg + 0.2017f * age;
    }
    return kj / 4.184f;
}

/* kcal/min from the heart rate. A resting HR gives the fitness: VO2max = 15.3 x max HR / resting HR (Uth et al. 2004,
 * tested on trained men only). Below the range of Keytel's data a straight line goes down to the consumption at rest,
 * at the resting HR. */
static float hr_kcal_min(int bpm)
{
    const app_cfg_t *c = config_get();
    int years = health_age();
    float age = years ? years : 35;
    float kg = c->weight_kg ? c->weight_kg : 75;
    float max = health_max_hr();
    float vo2max = c->rest_hr ? 15.3f * max / c->rest_hr : 0;
    if (vo2max > 0) vo2max = vo2max < VO2MAX_LOW ? VO2MAX_LOW : vo2max > VO2MAX_HIGH ? VO2MAX_HIGH : vo2max;
    float at_rest = rest_kcal_min(kg);
    float low = max * HR_FIT_PCT_MAX / 100.0f;
    float rate = keytel_kcal_min(bpm > low ? bpm : low, kg, age, vo2max, c->sex);
    if (rate < at_rest) rate = at_rest;
    if (bpm >= low) return rate;
    float rest = c->rest_hr ? c->rest_hr : HR_REST_DEFAULT;
    if (rest > low - 10) rest = low - 10;      /* an odd profile: keep a slope */
    return bpm <= rest ? at_rest : at_rest + (rate - at_rest) * (bpm - rest) / (low - rest);
}

/* kcal burnt in one second from the best available source */
static float kcal_second(void)
{
    const app_cfg_t *c = config_get();
    ant_sensors_t a;
    ant_get(&a);
    if (ant_live(ANT_DEV_POWER, ANT_DEV_POWER)) {
        s_source = "power";
        return a.power_w / 990.0f;
    }
    if (ant_live(ANT_DEV_HR, ANT_DEV_HR) && a.hr_bpm) {
        s_source = "HR";
        return hr_kcal_min(a.hr_bpm) / 60.0f;
    }
    float kmh = -1;
    if (ant_live(ANT_DEV_SPEED, ANT_DEV_SPD_CAD)) {
        kmh = a.speed_kmh;
    } else {
        gps_fix_t g;
        gps_get(&g);
        uint32_t now = esp_timer_get_time() / 1000;
        if (g.valid && now - g.last_rx_ms < GPS_FRESH_MS) kmh = g.speed_kmh;
    }
    if (kmh < 0) {
        s_source = "--";
        return 0;
    }
    s_source = "speed";
    float kg = c->weight_kg ? c->weight_kg : 75;
    return met_for_speed(kmh) * kg / 3600.0f;
}

void health_tick(void)
{
    if (stats_paused()) return;
    /* the main loop takes a second plus its own work: count the time that went by, pauses left out */
    uint32_t now = stats_session_ms();
    uint32_t dt = now >= s_tick_ms ? now - s_tick_ms : now;   /* the session can restart just before health_reset() */
    s_tick_ms = now;
    if (dt > TICK_CAP_MS) dt = TICK_CAP_MS;
    s_kcal += kcal_second() * dt / 1000.0f;

    int z = health_hr_zone_current();
    if (z >= 0) {
        s_hr_zone_ms[z] += dt;
        if (z != s_hr_zone) {
            s_hr_zone = z;
            s_hr_zone_since_ms = now;
        }
    }
    z = health_pwr_zone_current();
    if (z >= 0) s_pwr_zone_ms[z] += dt;
}
