/* Host test of the search task of app/main/ov_nav.c, included here: which turns get a card while riding along a route.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include "../../app/main/ov_nav.c"

#define POINTS 400
static int32_t rx[POINTS], ry[POINTS], rele[POINTS];   /* 100 units = 1 m: only directions are read from them */
static float rcum[POINTS];
static size_t rn;
static uint32_t generation;
static float px, py, along, ride_to;
static float event_at;             /* metres where `event` happens, once; 0 = never */
static void (*event)(void);
static jmp_buf done;

/* the cards seen: one more each time a card comes up or its turn changes */
static struct { float at_m, then_gap_m; } card[16];
static int cards;

static void point(float m)
{
    assert(rn < POINTS);
    rx[rn] = lrintf(px * 100);
    ry[rn] = lrintf(-py * 100);
    rcum[rn++] = m;
}

static void route_new(void) { rn = 0; px = py = 0; generation++; point(0); }

/* `m` metres (whole) towards `deg`, one point per metre */
static void go(float deg, int m)
{
    for (int i = 0; i < m; i++) {
        px += sinf(deg * (float)M_PI / 180.0f);
        py += cosf(deg * (float)M_PI / 180.0f);
        point(rcum[rn - 1] + 1);
    }
}

void vTaskDelay(unsigned ticks)
{
    static bool on;
    if (ticks < pdMS_TO_TICKS(1000)) return;   /* the pause between two points of the map */
    const bool was = cards && on;
    on = s_nav.state == OV_NAV_TURN;
    if (on) {
        if (!was || card[cards - 1].at_m != s_nav.at_m) {
            assert(cards < 16);
            card[cards].at_m = s_nav.at_m;
            cards++;
        }
        card[cards - 1].then_gap_m = s_nav.then_gap_m;   /* it comes one round later */
    }
    along += 1;
    if (event_at > 0 && along >= event_at) { event_at = 0; event(); }
    if (along > ride_to) longjmp(done, 1);
}

static void ride(float from, float to)
{
    along = from - 1; ride_to = to;
    s_nav = (nav_t){ 0 };
    s_straight_m = -1000;
    cards = 0;
    if (!setjmp(done)) nav_task(NULL);
}

bool ov_store_ready(void) { return true; }
size_t ov_store_load(const char *name, void *data, size_t n) { return 0; }
int64_t esp_timer_get_time(void) { return 1000000; }
void gps_get(gps_fix_t *f) { memset(f, 0, sizeof *f); f->valid = true; f->last_rx_ms = 1000; }
bool route_loaded(void) { return true; }
bool route_backwards(void) { return false; }
uint32_t route_generation(void) { return generation; }
float route_length_m(void) { return rcum[rn - 1]; }
bool route_remaining(float *remaining, float *off) { *remaining = rcum[rn - 1] - along; *off = 0; return true; }
void route_lock(void) {}
void route_unlock(void) {}
size_t route_points(const int32_t **x, const int32_t **y) { *x = rx; *y = ry; return rn; }
size_t route_profile(const float **cum, const int32_t **ele) { *cum = rcum; *ele = rele; return rn; }
double mapfile_py_to_lat(double y, uint8_t zoom) { return 0; }
double mapfile_px_to_lon(double x, uint8_t zoom) { return 0; }
bool mapview_arms(double lat, double lon, ov_arms_t *arms) { return false; }   /* no map: every turn counts */

static bool about(float a, float b) { return fabsf(a - b) < 2.5f; }

/* right at 100 m; the road bends a little more 20 m on: seen from there it is a turn, but it is the same corner */
static void route_tail(void) { route_new(); go(0, 100); go(90, 20); go(130, 180); }

/* a road that turns right only once, at 120 m, and leaves as the corner of route_tail() ends */
static void route_other(void) { route_new(); go(70, 120); go(130, 180); }

static void back_to_start(void) { along = 20; }

int main(void)
{
    s_mode = OV_NAV_STREET;

    /* the end of the corner is not a second turn: neither on the card, nor once the corner is passed */
    route_tail();
    ov_turn_t t;
    assert(ov_turn_next(rx, ry, rcum, rn, 116, 400, &t) && about(t.at_m, 118));   /* there is one to be mistaken for a turn */
    ride(0, 250);
    assert(cards == 1 && about(card[0].at_m, 100) && card[0].then_gap_m == 0);

    /* back before the corner, as on a second lap: it is announced again */
    event = back_to_start; event_at = 200;
    ride(0, 250);
    assert(cards == 2 && about(card[0].at_m, 100) && card[1].at_m == card[0].at_m);

    /* another route, loaded just after the corner: its turn is not the end of the old one */
    event = route_other; event_at = 112;
    ride(0, 250);
    assert(cards == 2 && about(card[0].at_m, 100) && about(card[1].at_m, 120));

    /* two right turns 27 m apart are two, on the same card first; then a left one */
    route_new(); go(0, 100); go(90, 27); go(180, 80); go(90, 150);
    ride(0, 300);
    assert(cards == 3 && about(card[0].at_m, 100) && about(card[0].then_gap_m, 27));
    assert(about(card[1].at_m, 127) && about(card[2].at_m, 207));

    /* the same when the ride starts between the two */
    ride(112, 300);
    assert(cards == 2 && about(card[0].at_m, 127) && about(card[1].at_m, 207));
    puts("nav: ok");
    return 0;
}
