/* Host test of the search task of app/main/ov_nav.c, included here: which turns get a card while riding along a route.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include "../../app/main/ov_nav.c"

#define POINTS 700
#define PX_M 6.6983f
static int32_t rx[POINTS], ry[POINTS], rele[POINTS];   /* zoom 20 pixels at the equator */
static float rcum[POINTS];
static size_t rn;
static uint32_t generation;
static float px, py, along, ride_to;
static float event_at;             /* metres where `event` happens, once; 0 = never */
static void (*event)(void);
static jmp_buf done;
static int64_t now_ms = 1000;
static float read_m;               /* metres ridden while the map is read once, 10 m/s */
static void (*reading)(void);     /* happens once, while the map is read with a card shown */
static float shown_m;              /* the metres on the card then */
static float other_m;              /* and at the end of that search; -1 = not over */
static float done_from, done_to;   /* on a stretch done long ago between these metres */
static bool home;                  /* ... and the other way */
static int off_route, wrong_way;   /* rounds with that shown */
static float speed = 1;            /* metres ridden between two rounds of the task */
static float lag_m;                /* the most the metres on the card were behind, during a search */

/* the cards seen: one more each time a card comes up or its turn changes */
static struct { float at_m, then_gap_m, angle, last; char name[OV_TURN_NAME]; } card[16];
static int cards;
static float first_m;              /* metres ridden when the first card came */

static void point(float m)
{
    assert(rn < POINTS);
    rx[rn] = lrintf(px * PX_M);
    ry[rn] = lrintf(-py * PX_M);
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
    now_ms += ticks < pdMS_TO_TICKS(1000) ? 10 : 1000;
    if (ticks < pdMS_TO_TICKS(1000)) {         /* the pause between two points of the map */
        if (read_m > 0 && s_nav.state == OV_NAV_TURN && s_nav.at_m > along) lag_m = fmaxf(lag_m, s_nav.dist_m - (s_nav.at_m - along));
        return;
    }
    if (other_m < 0) other_m = s_nav.dist_m;
    off_route += s_nav.state == OV_NAV_OFF_ROUTE;
    wrong_way += s_nav.state == OV_NAV_BACKWARDS;
    const bool was = cards && on;
    on = s_nav.state == OV_NAV_TURN;
    if (on) {
        if (!was || card[cards - 1].at_m != s_nav.at_m) {
            assert(cards < 16);
            card[cards].at_m = s_nav.at_m;
            card[cards].angle = s_nav.angle;
            strcpy(card[cards].name, s_nav.name);
            if (!cards) first_m = along;
            cards++;
        }
        card[cards - 1].last = along;
        card[cards - 1].then_gap_m = s_nav.then_gap_m;   /* it comes one round later */
    }
    along += speed;
    if (event_at > 0 && along >= event_at) { event_at = 0; event(); }
    if (along > ride_to) longjmp(done, 1);
}

static void ride(float from, float to)
{
    along = from - 1; ride_to = to;
    s_nav = (nav_t){ 0 };
    s_straight_m = -1000;
    memset(card, 0, sizeof card);
    cards = 0;
    if (!setjmp(done)) nav_task(NULL);
}

bool ov_store_ready(void) { return true; }
size_t ov_store_load(const char *name, void *data, size_t n) { return 0; }
int64_t esp_timer_get_time(void) { return now_ms * 1000; }
void gps_get(gps_fix_t *f) { memset(f, 0, sizeof *f); f->valid = true; f->last_rx_ms = (uint32_t)now_ms; }
bool route_loaded(void) { return true; }
bool route_backwards(void) { return home; }
bool route_behind(void) { return along >= done_from && along < done_to; }
uint32_t route_generation(void) { return generation; }
float route_length_m(void) { return rcum[rn - 1]; }
bool route_remaining(float *remaining, float *off) { *remaining = rcum[rn - 1] - along; *off = 0; return true; }
void route_lock(void) {}
void route_unlock(void) {}
size_t route_points(const int32_t **x, const int32_t **y) { *x = rx; *y = ry; return rn; }
size_t route_profile(const float **cum, const int32_t **ele) { *cum = rcum; *ele = rele; return rn; }
/* a millionth of a degree stands for one metre: all at the equator */
double mapfile_py_to_lat(double y, uint8_t zoom) { return -y / PX_M * 1e-6; }
double mapfile_px_to_lon(double x, uint8_t zoom) { return x / PX_M * 1e-6; }

/* the roads: none = no map, every turn counts */
static struct { float e[40], n[40]; int pts; const char *name; } road[24];
static int roads_n;
static bool roads_fail;   /* mapview_roads() says no */

static void street(float e0, float n0, float e1, float n1, const char *name)
{
    assert(roads_n < 24);
    road[roads_n].e[0] = e0; road[roads_n].n[0] = n0;
    road[roads_n].e[1] = e1; road[roads_n].n[1] = n1;
    road[roads_n].pts = 2;
    road[roads_n++].name = name;
}

/* a ring of radius r around (e, n) with its four streets, `len` metres long */
static void ring_roads_at(float e, float n, float r, float len)
{
    static const char *const k_name[4] = { "Nord", "Est", "Sud", "Ovest" };
    assert(roads_n < 24);
    for (int i = 0; i <= 24; i++) {
        road[roads_n].e[i] = e + r * sinf(i * (float)M_PI / 12);
        road[roads_n].n[i] = n + r * cosf(i * (float)M_PI / 12);
    }
    road[roads_n].pts = 25;
    road[roads_n++].name = "";
    for (int i = 0; i < 4; i++) {
        const float s = i == 1 ? 1 : i == 3 ? -1 : 0, c = i == 0 ? 1 : i == 2 ? -1 : 0;
        street(e + r * s, n + r * c, e + (r + len) * s, n + (r + len) * c, k_name[i]);
    }
}

bool mapview_arms(double lat, double lon, ov_arms_t *arms)
{
    static ov_ways_t ways;
    along += read_m;
    if (reading && s_nav.state == OV_NAV_TURN) { shown_m = s_nav.dist_m; reading(); reading = NULL; }
    now_ms += lrintf(read_m * 100);
    ways.n = ways.n_pts = 0;
    for (int i = 0; i < roads_n; i++) {
        float e[40], n[40];
        for (int k = 0; k < road[i].pts; k++) { e[k] = road[i].e[k] - lon * 1e6; n[k] = road[i].n[k] - lat * 1e6; }
        ov_arms_way(arms, e, n, road[i].pts, road[i].name, OV_WAY_ROAD);
        ov_ways_add(&ways, e, n, road[i].pts, road[i].name, OV_WAY_ROAD);
    }
    if (roads_n) ov_arms_join(arms, &ways);
    return roads_n > 0;
}

bool mapview_roads(double lat, double lon, ov_roads_t *roads)
{
    roads->n = roads->n_pts = 0;
    for (int i = 0; i < roads_n; i++) {
        float e[40], n[40];
        for (int k = 0; k < road[i].pts; k++) { e[k] = road[i].e[k] - lon * 1e6; n[k] = road[i].n[k] - lat * 1e6; }
        ov_roads_add(roads, e, n, road[i].pts, OV_WAY_ROAD);
    }
    return roads_n > 0 && !roads_fail;
}

static bool about(float a, float b) { return fabsf(a - b) < 2.5f; }

/* right at 100 m; the road bends a little more 20 m on: seen from there it is a turn, but it is the same corner */
static void route_tail(void) { route_new(); go(0, 100); go(90, 20); go(130, 180); }

/* a road that turns right only once, at 120 m, and leaves as the corner of route_tail() ends */
static void route_other(void) { route_new(); go(70, 120); go(130, 180); }

static void back_to_start(void) { along = 20; }

/* counter-clockwise along a ring of radius r, from the south, `deg` degrees; then out. The end of the ring, in metres */
static float around(float r, int deg)
{
    const float ce = px, cn = py + r, m0 = rcum[rn - 1];
    const int steps = (int)(r * deg * (float)M_PI / 180);
    for (int i = 1; i <= steps; i++) {
        const float a = (float)i / steps * deg * (float)M_PI / 180;
        px = ce + r * sinf(a);
        py = cn - r * cosf(a);
        point(m0 + r * a);
    }
    return rcum[rn - 1];
}

/* the same way, but 100 m of it are gone */
static void route_shorter(void) { other_m = -1; route_new(); go(0, 200); go(90, 200); along = 100; }

static bool angle_is(float a, float b) { return fabsf(remainderf(a - b, 360)) < 20; }

static void roundabouts(void)
{
    static const struct { int deg, out; const char *name; } k[] = { { 90, 90, "Est" }, { 180, 0, "Nord" }, { 270, 270, "Ovest" }, { 360, 180, "Sud" } };
    static const float k_r[] = { 12, 20, 40 };
    float end;
    for (int s = 0; s < 3; s++) {
        const float r = k_r[s];
        roads_n = 0;
        ring_roads_at(0, 150 + r, r, 200);
        for (int i = 0; i < 4; i++) {
            /* one card: metres to the entry, the way out, its street; it stays until the exit */
            route_new(); go(0, 150);
            end = around(r, k[i].deg);
            go(k[i].out, 150);
            ride(0, end + 140);
            assert(cards == 1 && fabsf(card[0].at_m - 144) < 4 && angle_is(card[0].angle, k[i].out));
            assert(!strcmp(card[0].name, k[i].name) && card[0].then_gap_m == 0);
            assert(card[0].last > end && card[0].last < end + 9);
            /* the ride starts in the ring */
            if (k[i].deg >= 180) {
                ride(150 + r, end + 140);
                assert(cards == 1 && fabsf(card[0].at_m - 144) < 4 && angle_is(card[0].angle, k[i].out) && card[0].last < end + 9);
            }
            /* a second lap */
            event = back_to_start; event_at = end + 60;
            ride(0, end + 140);
            assert(cards == 2 && card[1].at_m == card[0].at_m);
        }
    }

    /* a real turn soon after the exit: its metres are from the exit */
    roads_n = 0;
    ring_roads_at(0, 170, 20, 200);
    street(-100, 230, 100, 230, "Traversa");
    route_new(); go(0, 150); end = around(20, 180); go(0, 40); go(90, 90);
    ride(0, end + 120);
    assert(cards == 2 && angle_is(card[0].angle, 0) && about(card[1].at_m, end + 40) && !strcmp(card[1].name, "Traversa"));
    assert(fabsf(card[0].then_gap_m - 34) < 4);

    /* a real turn 21 to 40 m after the exit, or before the entry: two cards, and it does not bend the arrow of the ring */
    static const int k_d[] = { 21, 22, 25, 30, 40 };
    for (size_t i = 0; i < sizeof k_d / sizeof *k_d; i++) {
        const int d = k_d[i];
        roads_n = 0;
        ring_roads_at(0, 170, 20, 200);
        street(-90, 190 + d, 90, 190 + d, "Traversa");
        route_new(); go(0, 150); end = around(20, 180); go(0, d); go(90, 120);
        ride(0, end + 100);
        assert(cards == 2 && fabsf(card[0].angle) < 5 && !strcmp(card[0].name, "Nord"));
        assert(card[1].angle > 80 && card[1].angle < 130 && !strcmp(card[1].name, "Traversa") && fabsf(card[1].at_m - end - d) < 5);

        roads_n = 0;
        ring_roads_at(150, d + 20, 20, 200);
        road[3].n[1] = 0;
        street(-50, 0, 300, 0, "Prima");
        route_new(); go(90, 150); go(0, d); end = around(20, 180); go(0, 120);
        ride(0, end + 100);
        assert(cards == 2 && card[0].angle < -45 && about(card[0].at_m, 150));
        assert(fabsf(card[1].angle) < 5 && !strcmp(card[1].name, "Nord") && fabsf(card[1].at_m - (144 + d)) < 4);
    }

    /* two roundabouts, 40 to 25 m apart (closer than about 20 m the second one still bends the arrow of the first) */
    for (int gap = 40; gap >= 25; gap -= 5) {
        roads_n = 0;
        ring_roads_at(0, 170, 20, (float)gap);
        ring_roads_at(0, 210 + (float)gap, 20, (float)gap);
        street(20, 210 + gap, 200, 210 + gap, "Est");
        route_new(); go(0, 150); end = around(20, 180); go(0, gap); const float end2 = around(20, 90); go(90, 120);
        ride(0, end2 + 100);
        assert(cards == 2 && angle_is(card[0].angle, 0) && angle_is(card[1].angle, 90) && card[0].then_gap_m > 0);
        assert(fabsf(card[1].at_m - (end + gap - 6)) < 4 && card[1].last < end2 + 9 && !strcmp(card[1].name, "Est"));
    }

    /* the road changes its name 15 m before the ring: no "straight on" there */
    roads_n = 0;
    ring_roads_at(0, 170, 20, 200);
    road[3].n[1] = 135;
    street(0, 135, 0, -50, "Vecchia");
    street(-60, 135, 60, 135, "Incrocio");
    route_new(); go(0, 150); end = around(20, 90); go(90, 120);
    ride(0, end + 100);
    assert(cards == 1 && angle_is(card[0].angle, 90));

    /* the road changes its name at a crossing after the ring: 6 m on it is still the exit; further on, "straight on", never
     * stepped over, whatever the speed and the place where the search begins */
    static const int k_after[] = { 6, 12, 15, 18, 21, 24, 27, 40, 60 };
    for (size_t i = 0; i < sizeof k_after / sizeof *k_after; i++) {
        const float d = (float)k_after[i], at_n = 190 + d;
        roads_n = 0;
        ring_roads_at(0, 170, 20, 200);
        road[1].n[1] = at_n;
        street(0, at_n, 0, 400, "Dopo");
        street(-60, at_n, 60, at_n, "Incrocio");
        route_new(); go(0, 150); end = around(20, 180); go(0, 200);
        for (int s = 0; s < 30; s++) {
            speed = (float)(1 + s / 10 * 6);             /* 1, 7, 13 m/s */
            ride((float)(s % 10) * speed / 10, end + 150);
            assert(cards == (d < 9 ? 1 : 2) && fabsf(card[0].angle) < 5 && card[0].last < end + 9);
            if (cards == 2) assert(fabsf(card[1].angle) < 22 && !strcmp(card[1].name, "Dopo") && fabsf(card[1].at_m - end - d) < 15);
        }
        speed = 1;
    }

    /* the roads cannot be read: the turns are told one by one, exactly as before roundabouts were known (values of 501bcc8) */
    static const struct { int r, deg, out, cards; float at_m[4], angle[4], gap[4]; } k_old[] = {
        { 12, 180, 0, 0, { 0 }, { 0 }, { 0 } },
        { 20, 90, 90, 2, { 150, 181 }, { 54, 54 }, { 31, 0 } },
        { 20, 180, 0, 3, { 171, 187, 213 }, { -58, -72, 54 }, { 16, 25, 0 } },
        { 20, 270, 270, 3, { 171, 215, 244 }, { -57, -72, 54 }, { 44, 29, 0 } },
        { 20, 360, 180, 4, { 171, 212, 246, 276 }, { -58, -72, -72, 54 }, { 41, 33, 30, 0 } },
        { 40, 270, 270, 2, { 150, 338 }, { 72, 72 }, { 0, 0 } },
    };
    roads_fail = true;
    for (size_t i = 0; i < sizeof k_old / sizeof *k_old; i++) {
        roads_n = 0;
        ring_roads_at(0, 150 + (float)k_old[i].r, (float)k_old[i].r, 200);
        route_new(); go(0, 150); end = around((float)k_old[i].r, k_old[i].deg); go((float)k_old[i].out, 150);
        ride(0, end + 140);
        assert(cards == k_old[i].cards);
        for (int c = 0; c < cards; c++) {
            assert(fabsf(card[c].at_m - k_old[i].at_m[c]) < 1 && fabsf(card[c].angle - k_old[i].angle[c]) < 1);
            assert(fabsf(card[c].then_gap_m - k_old[i].gap[c]) < 1 && about(card[c].last, card[c].at_m + 10));
        }
    }
    roads_fail = false;

    /* the map is slow to read: the metres on the card go on while the second turn is searched */
    roads_n = 0;
    street(0, -50, 0, 400, "Dritta");
    street(-90, 300, 90, 300, "Traversa");
    route_new(); go(0, 300); go(90, 200);
    read_m = 3;
    ride(0, 400);
    read_m = 0;
    assert(cards == 1 && lag_m > 0 && lag_m < 10);

    /* another route comes during that search: the card keeps its metres until the search is over */
    reading = route_shorter;
    read_m = 3;
    ride(0, 400);
    read_m = 0;
    assert(!reading && other_m == shown_m);
    roads_n = 0;
}

/* "Straight on" over a crossing at 200 m: only when the road changes its name, wherever the search begins.
 * `middle` is the name for `half` metres on each side. */
static void straight_on(void)
{
    static const struct { const char *before, *middle, *after; float half, side_e, side_n; bool crossing; int cards; } k[] = {
        { "Via", "", "Via", 0, 50, 113, false, 0 },      /* seen from 13 m before, the road ahead has the name of the side street */
        { "Via", "", "Via", 30, 100, 200, true, 0 },     /* no name at the crossing itself */
        { "Via", "", "Dopo", 0, 100, 200, false, 1 },
        { "Via", "", "Dopo", 0, 100, 200, true, 1 },
        { "Via", "", "", 0, 100, 200, true, 1 },         /* a name is missing: a real crossing is told */
        { "", "", "Via", 0, 100, 200, true, 1 },
    };
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) {
        roads_n = 0;
        street(0, 200, k[i].side_e, k[i].side_n, "Traversa");   /* read first: its name wins on the road ahead */
        street(0, 0, 0, 200 - k[i].half, k[i].before);
        if (k[i].half) { street(0, 200 - k[i].half, 0, 200, k[i].middle); street(0, 200, 0, 200 + k[i].half, k[i].middle); }
        street(0, 200 + k[i].half, 0, 500, k[i].after);
        if (k[i].crossing) street(0, 200, -k[i].side_e, k[i].side_n, "Traversa");
        route_new(); go(0, 500);
        for (int from = 0; from < 20; from++) {
            ride((float)from, 400);
            assert(cards == k[i].cards);
            if (cards) assert(fabsf(card[0].angle) < 5 && fabsf(card[0].at_m - 200) < 15);
        }
    }

    /* another name only on the 40 m before the crossing: a look from 189 to 192 m finds the same name on both sides, the next one tells it */
    roads_n = 0;
    street(0, 0, 0, 160, "Via");
    street(0, 160, 0, 200, "Corta");
    street(0, 200, 0, 500, "Via");
    street(0, 200, 100, 200, "Traversa");
    route_new(); go(0, 500);
    int later = 0;
    for (int from = 0; from < 20; from++) {
        ride((float)from, 400);
        assert(cards == 1 && !strcmp(card[0].name, "Via") && fabsf(card[0].at_m - 200) < 15);
        later += card[0].at_m > 208.5f;
    }
    assert(later == 4);
    roads_n = 0;
}

/* A bend of the road, and a junction so close to it that both are one change of direction. */
static void bend_then_junction(void)
{
    /* a one-way loop, points only at its corners: it bends left, and 19 m on it meets a road, where the route turns left again.
     * Seen over 25 m the bend is the sharper of the two, but it is no junction */
    static const float k_pt[][2] = { { 0, 200 }, { 10, 223 }, { 8, 233 }, { 2, 257 }, { -16, 251 }, { -11, 236 }, { -6, 219 }, { -2, 205 } };
    for (int same = 0; same < 2; same++) {
        const char *const name = same ? "Prima" : "Seconda";
        roads_n = 0;
        street(0, 0, 0, 200, "Prima");
        for (int i = 0; i < 4; i++) street(k_pt[i][0], k_pt[i][1], k_pt[i + 1][0], k_pt[i + 1][1], "Prima");
        for (int i = 4; i < 7; i++) street(k_pt[i][0], k_pt[i][1], k_pt[i + 1][0], k_pt[i + 1][1], name);
        street(-16, 251, -80, 290, name);
        route_new(); go(0, 199);
        for (int i = 0; i < 8; i++) {
            const float e = px, n = py;
            px = k_pt[i][0]; py = k_pt[i][1];
            point(rcum[rn - 1] + hypotf(px - e, py - n));
        }
        const float bend = rcum[rn - 5], corner = rcum[rn - 4];
        ov_turn_t t;
        assert(ov_turn_next(rx, ry, rcum, rn, 200, 400, &t) && t.at_m == bend);
        for (int from = 0; from < 20; from++) {
            ride((float)from, corner + 30);
            /* the road met changes its name where the loop closes: that is told too */
            assert(cards == (same ? 1 : 2) && card[0].at_m == corner && card[0].angle < -80 && !strcmp(card[0].name, name));
        }
    }
    /* the same bend with a side street 20 m on, and the route stays on its road: silent */
    roads_n = 0;
    street(0, 0, 0, 200, "Prima");
    street(0, 200, -190, 260, "Prima");
    street(-19, 206, -19, 100, "Laterale");
    route_new(); go(0, 200); go(-72.5f, 180);
    for (int from = 0; from < 20; from++) { ride((float)from, 360); assert(cards == 0); }

    /* a bend of 50 degrees, and 14 m on a fork where the road changes its name: told in time, wherever the search begins */
    roads_n = 0;
    street(0, 0, 0, 186, "Prima");
    street(0, 186, 11, 195, "Prima");
    street(11, 195, 110, 278, "Dopo");
    street(11, 195, -60, 250, "Laterale");
    route_new(); go(0, 186); go(50, 160);
    for (int from = 0; from < 20; from++) {
        ride((float)from, 340);
        assert(cards == 1 && fabsf(card[0].at_m - 200) < 15 && !strcmp(card[0].name, "Dopo"));
        assert(first_m < 60);
    }
    roads_n = 0;
}

/* The slip road after a real turn joins the road it leads to: no "straight on" there; at a crossing further on, yes. */
static void straight_after_turn(void)
{
    static const int k_d[] = { 15, 25, 60, 90 };
    for (size_t i = 0; i < sizeof k_d / sizeof *k_d; i++) {
        const float d = (float)k_d[i];
        roads_n = 0;
        street(0, 0, 0, 300, "Prima");
        street(0, 200, d, 200, "Rampa");
        street(d, 200, 400, 200, "Dopo");
        street(d, 200, d, 100, "Laterale");
        route_new(); go(0, 200); go(90, 250);
        for (int from = 0; from < 20; from++) {
            ride((float)from, 400);
            assert(cards == (d < 30 ? 1 : 2) && about(card[0].at_m, 200));
            if (cards == 2) assert(!strcmp(card[1].name, "Dopo") && fabsf(card[1].at_m - 200 - d) < 15);
        }
    }
    roads_n = 0;
}

/* On a stretch done long ago its turns are not shown: off the route when only crossed, the wrong way going home. Then the turn is back. */
static void done_stretch(void)
{
    route_new(); go(0, 200); go(90, 200);
    done_from = 60; done_to = 120;
    for (int i = 0; i < 2; i++) {
        home = i;
        off_route = wrong_way = 0;
        ride(0, 130);   /* `home` holds for the whole ride: no card at all */
        assert(off_route == (home ? 0 : 60) && (wrong_way > 0) == home);
        assert(home ? !cards : cards == 2 && about(card[0].last, 60) && about(card[1].at_m, 200));
    }
    home = false;
    done_from = done_to = 0;
}

/* the arrows, at the sizes in use: left and right are mirrored, the shapes differ, nothing is cut at the edge */
static void arrows(void)
{
    static const int k_side[] = { 26, 40, 48, 72 };
    static uint32_t l[72 * 72 + 1], r[72 * 72 + 1], other[72 * 72 + 1];
    for (int s = 0; s < 4; s++) {
        int n = k_side[s];
        l[n * n] = r[n * n] = 0x12345678;
        for (int a = 0; a <= 135; a += 45) {
            arrow_pixels(r, n, a);
            arrow_pixels(l, n, -a);
            int ink = 0, off = 0;
            long x_mid = 0;
            for (int y = 0; y < n; y++) {
                for (int x = 0; x < n; x++) {
                    int v = r[y * n + x] >> 24;
                    assert((r[y * n + x] & 0xffffff) == 0xffffff);
                    if (a) assert(l[y * n + x] == r[y * n + n - 1 - x]);
                    if (!x || !y || x == n - 1 || y == n - 1) assert(!v);
                    ink += v;
                    x_mid += (long)v * (2 * x - n + 1);
                }
            }
            assert(ink > 255 * n * n / 10 && ink < 255 * n * n / 2);
            if (!a) assert(labs(x_mid) < ink);          /* straight on: in the middle */
            arrow_pixels(other, n, a + 45);
            for (int i = 0; i < n * n; i++) off += (other[i] >> 24) != (r[i] >> 24);
            assert(off > n * n / 10);
        }
        /* 270 is a left turn; both ways to turn round are the same drawing, with the head at the left */
        arrow_pixels(r, n, 270);
        arrow_pixels(l, n, -90);
        assert(!memcmp(l, r, sizeof *l * n * n));
        arrow_pixels(r, n, 180);
        arrow_pixels(l, n, -180);
        assert(!memcmp(l, r, sizeof *l * n * n));
        long low = 0;
        for (int y = n * 3 / 4; y < n; y++) for (int x = 0; x < n; x++) low += (long)(r[y * n + x] >> 24) * (2 * x - n + 1);
        assert(low < 0);
        assert(l[n * n] == 0x12345678 && r[n * n] == 0x12345678);
    }
}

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
    roundabouts();
    straight_on();
    bend_then_junction();
    straight_after_turn();
    done_stretch();
    arrows();
    puts("nav: ok");
    return 0;
}
