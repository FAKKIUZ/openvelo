/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/health.c
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (real time between ticks, calories from the heart rate and from the speed), comments edited (vendor references removed); see UPSTREAM.md. */
/*
 * Rider profile, calories and training zones. See health.h.
 *
 * Once a second the best source decides the rate. Power follows the vendor
 * firmware (see upstream c606-oss docs/HARDWARE.md); the rest is ours.
 *   power meter:  kcal/s = W / 990         (1 kJ of work ~ 1.01 kcal; the
 *                                           usual ~24 % metabolic efficiency)
 *   heart rate:   Keytel et al. 2005, kcal/min =
 *                   male   (-55.0969 + 0.6309 HR + 0.1988 kg + 0.2017 age) / 4.184
 *                   female (-20.4022 + 0.4472 HR - 0.1263 kg + 0.0740 age) / 4.184
 *                 (the vendor adds the weight term for women; the paper
 *                 subtracts it, which is what we do)
 *                 With a resting HR in the profile: the paper's other
 *                 equation, which knows the fitness (see hr_kcal_min()).
 *   speed only:   the power that speed, slope and weight ask for, then as
 *                 with a power meter (see speed_watts()).
 *   Never below the consumption at rest, except with a power meter.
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
/* the power without a sensor: average values of a road bike, hands on the hoods; no wind, no drafting.
 * Chosen by us, not from a study */
#define ROLLING      0.006f
#define HALF_RHO_CDA 0.216f   /* 0.5 x 1.2 kg/m3 x 0.36 m2 */
#define DRIVETRAIN   0.97f
#define EST_W_PER_KG 5.0f     /* more than this is a wrong speed or slope */
#define SLOPE_TICKS  30       /* the slope looks at most this many ticks back... */
#define SLOPE_MIN_M  30.0f    /* ...and at least this far: at 4 km/h there is one too */
#define SLOPE_BARO_M 60.0f    /* the pressure is steady enough to stop here: a fast descent soon forgets the climb before it */
#define SLOPE_MAX    0.25f
#define SLOPE_GAP_MS 30000    /* a longer pause: the air pressure may have changed */
#define KG_DEFAULT   75.0f    /* when the profile has no weight */
#define TICK_CAP_MS  5000     /* a longer gap between two ticks counts as this much */

/* zone lower bounds in percent of the reference value */
static const uint8_t k_hr_pct_max[HR_ZONES]   = { 50, 60, 70, 80, 90 };
static const uint8_t k_hr_pct_lthr[HR_ZONES]  = { 68, 85, 90, 95, 100 };
static const uint8_t k_pwr_pct_ftp[PWR_ZONES] = { 0, 55, 75, 90, 105, 120, 150 };

static float s_kcal;
static const char *s_source = "--";
static uint32_t s_tick_ms;               /* session time at the last tick */
static struct { float dist_m, alt_m; } s_slope[SLOPE_TICKS];
static uint32_t s_slope_n, s_slope_ms;
static bool s_slope_baro;
static float s_slope_dist_m;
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
    s_slope_n = 0;
    s_slope_dist_m = 0;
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

/* km/h from the wheel, else from the satellites; -1 = not known */
static float speed_now(const gps_fix_t *g, bool gps_ok)
{
    if (ant_live(ANT_DEV_SPEED, ANT_DEV_SPD_CAD)) {
        ant_sensors_t a;
        ant_get(&a);
        return a.speed_kmh;
    }
    return gps_ok ? g->speed_kmh : -1;
}

/* The slope (0.08 = 8 %) of the last ticks, 0 when not known. Call it at every tick. The one in the FIT records
 * (tracklog.c) goes by records and trip distance, and at speed looks at the last 10 seconds only. */
static float slope_now(float kmh, const gps_fix_t *g, bool gps_ok, uint32_t dt_ms)
{
    float alt = g->alt_m;
    bool baro = stats_baro_alt(&alt);
    uint32_t now = esp_timer_get_time() / 1000;
    /* without speed or altitude, or from the pressure to the satellites: start again */
    if (kmh < 0 || (!baro && !gps_ok) || baro != s_slope_baro || now - s_slope_ms > SLOPE_GAP_MS) s_slope_n = 0;
    s_slope_baro = baro;
    s_slope_ms = now;
    if (kmh < 0 || (!baro && !gps_ok)) return 0;
    s_slope_dist_m += kmh / 3.6f * dt_ms / 1000.0f;
    float slope = 0;
    for (uint32_t back = 1; back <= SLOPE_TICKS && back <= s_slope_n; back++) {
        uint32_t i = (s_slope_n - back) % SLOPE_TICKS;
        float run = s_slope_dist_m - s_slope[i].dist_m;
        if (run >= SLOPE_MIN_M) slope = (alt - s_slope[i].alt_m) / run;
        if (baro && run >= SLOPE_BARO_M) break;
    }
    s_slope[s_slope_n % SLOPE_TICKS].dist_m = s_slope_dist_m;
    s_slope[s_slope_n % SLOPE_TICKS].alt_m = alt;
    s_slope_n++;
    return slope > SLOPE_MAX ? SLOPE_MAX : slope < -SLOPE_MAX ? -SLOPE_MAX : slope;
}

/* watts on the pedals at a steady speed; 0 downhill, when the bike goes by itself */
static float speed_watts(float kmh, float slope, float kg)
{
    const app_cfg_t *c = config_get();
    float bike = c->bike_kg10 ? c->bike_kg10 / 10.0f : 10.0f;
    float v = kmh / 3.6f;
    float w = ((kg + bike) * 9.81f * (ROLLING + slope) + HALF_RHO_CDA * v * v) * v / DRIVETRAIN;
    return w < 0 ? 0 : w > kg * EST_W_PER_KG ? kg * EST_W_PER_KG : w;
}

static float rider_kg(void) { return config_get()->weight_kg ? config_get()->weight_kg : KG_DEFAULT; }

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
    float kg = rider_kg();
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
static float kcal_second(float kmh, float slope)
{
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
    float kg = rider_kg();
    float at_rest = rest_kcal_min(kg) / 60.0f;
    s_source = kmh < 0 ? "--" : "speed";
    float rate = kmh < 0 ? 0 : speed_watts(kmh, slope, kg) / 990.0f;
    return rate > at_rest ? rate : at_rest;
}

void health_tick(void)
{
    if (stats_paused()) return;
    /* the main loop takes a second plus its own work: count the time that went by, pauses left out */
    uint32_t now = stats_session_ms();
    uint32_t dt = now >= s_tick_ms ? now - s_tick_ms : now;   /* the session can restart just before health_reset() */
    s_tick_ms = now;
    if (dt > TICK_CAP_MS) dt = TICK_CAP_MS;
    gps_fix_t g;
    gps_get(&g);
    bool gps_ok = g.valid && (uint32_t)(esp_timer_get_time() / 1000) - g.last_rx_ms < GPS_FRESH_MS;
    float kmh = speed_now(&g, gps_ok);
    s_kcal += kcal_second(kmh, slope_now(kmh, &g, gps_ok, dt)) * dt / 1000.0f;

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
