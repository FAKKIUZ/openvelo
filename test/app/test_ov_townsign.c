/* Host test of app/main/ov_townsign.c, included here: when the town sign shows and when it plays its tone.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* the few LVGL names of the file and of mapview.h */
typedef struct lv_obj_t lv_obj_t;
typedef struct lv_image_dsc_t lv_image_dsc_t;
typedef struct lv_timer_t lv_timer_t;
typedef void (*lv_timer_cb_t)(lv_timer_t *t);
static lv_timer_t *lv_timer_create(lv_timer_cb_t cb, uint32_t ms, void *user) { (void)cb; (void)ms; (void)user; return (lv_timer_t *)1; }
static void lv_timer_reset(lv_timer_t *t) { (void)t; }

#include "../../app/main/ov_townsign.c"

static bool map_on, enabled = true;
static ride_mode_t mode;
static const char *entered;
static int signs, tones;

ride_mode_t ride_mode(void) { return mode; }
bool mapview_sign_show(const char *name) { assert(name[0]); signs += map_on; return map_on; }
void mapview_sign_hide(void) {}
void ov_beep_alert(int tone) { assert(tone == OV_TONE_START); tones++; }
void gps_get(gps_fix_t *f) { memset(f, 0, sizeof *f); f->valid = true; f->last_rx_ms = (uint32_t)(esp_timer_get_time() / 1000); }
int64_t esp_timer_get_time(void) { return 1000000; }
bool ov_store_ready(void) { return true; }
size_t ov_store_load(const char *name, void *data, size_t n) { (void)name; (void)n; *(char *)data = enabled ? '1' : '0'; return 1; }
bool ov_store_save(const char *name, const void *data, size_t n) { (void)name; (void)data; (void)n; return true; }
const char *ov_towns_at(const ov_towns_t *t, int32_t lat, int32_t lon, double *edge) { (void)t; (void)lat; (void)lon; (void)edge; return "X"; }
const char *ov_towns_update(const ov_towns_t *t, ov_town_state_t *s, int32_t lat, int32_t lon)
{
    (void)t; (void)s; (void)lat; (void)lon;
    const char *n = entered;
    entered = NULL;
    return n;
}
bool ov_towns_stale(int32_t a, int32_t b, int32_t c, int32_t d) { (void)a; (void)b; (void)c; (void)d; return false; }
bool ov_towns_open(ov_towns_t *t, const void *data, size_t len) { (void)t; (void)data; (void)len; return false; }
size_t ov_towns_window(FILE *f, int32_t lat, int32_t lon, void *buf, size_t cap) { (void)f; (void)lat; (void)lon; (void)buf; (void)cap; return 0; }
int ov_towns_find(int have, bool stale, ov_towns_t *out, int n, bool (*want_cb)(void *, int),
                  bool (*load_cb)(void *, int, ov_towns_t *), void *ctx, int32_t lat, int32_t lon)
{
    (void)have; (void)stale; (void)out; (void)n; (void)want_cb; (void)load_cb; (void)ctx; (void)lat; (void)lon;
    return -1;
}
bool ov_mapfile_covers(const char *path, int32_t lat, int32_t lon) { (void)path; (void)lat; (void)lon; return false; }
int ov_mapfiles_list(const char *root, const char *ext, char out[][OV_MAPFILE_PATH], int max) { (void)root; (void)ext; (void)out; (void)max; return 0; }
int xTaskCreate(void (*fn)(void *), const char *name, int stack, void *arg, int prio, TaskHandle_t *out)
{
    (void)fn; (void)name; (void)stack; (void)arg; (void)prio; (void)out;
    return 0;
}
void vTaskDelete(TaskHandle_t t) { (void)t; }
void vTaskDelay(unsigned ticks) { (void)ticks; }

/* One second; `town`: the one just entered, or NULL. True if exactly these happened. */
static bool tick(const char *town, int sign, int tone)
{
    entered = town;
    signs = tones = 0;
    tick_cb(NULL);
    return signs == sign && tones == tone;
}

int main(void)
{
    s_towns.data = malloc(1);
    map_on = true;
    mode = RIDE_RIDING;
    assert(tick(NULL, 0, 0));
    assert(tick("Chiari", 1, 1) && tick(NULL, 0, 0));      /* once */
    mode = RIDE_PAUSED;
    assert(tick("Pontoglio", 1, 1));                       /* a pause is still the ride */
    mode = RIDE_IDLE;
    assert(tick("Chiari", 1, 0));                          /* no ride: the sign alone (in a car, in a bag, screen off) */
    mode = RIDE_RIDING;
    map_on = false;
    assert(tick("Pontoglio", 0, 0) && tick(NULL, 0, 0));   /* another page: kept */
    map_on = true;
    assert(tick(NULL, 1, 0) && tick(NULL, 0, 0));          /* back on the map: late, so without the tone */
    ov_townsign_enable(false);
    assert(tick("Chiari", 0, 0));
    drop(&s_towns);
    puts("townsign: ok");
    return 0;
}
