/* See ov_nav.h. SPDX-License-Identifier: GPL-3.0-or-later
 * A low priority task finds the next turn (it reads the map files); an LVGL timer shows it. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "units.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "board.h"
#include "gps.h"
#include "mapfile.h"
#include "mapnames.h"
#include "mapview.h"
#include "ride.h"
#include "route.h"
#include "theme.h"
#include "ov_style.h"
#include "ov_store.h"
#include "ov_turns.h"
#include "ov_nav.h"
#include "ov_pages.h"
#include "ov_beep.h"
#include "config.h"
#include "ov_back.h"
#include "ui.h"
#include "ui_fonts.h"
#include "ov_tr.h"

#define LOOK_AHEAD_M 400.0f      /* a new search starts every 200 m, so this always reaches past the 200 m card */
#define LOOK_SLACK_M 60.0f       /* a turn is found a little further than asked: it is kept */
#define STRAIGHT_STEP_M 20.0f    /* roads count when within 12 m of the point: a crossing is seen; a "straight on" that holds for less than this may be missed */
#define STRAIGHT_GAP_M 60.0f     /* one announcement per junction */
#define SAME_ROAD_M 20.0f        /* the name of the road is compared this far before and after a "straight on" */
#define STRAIGHT_CLEAR_M 30.0f   /* stay this far before a real turn */
#define OFF_ROUTE_M  50.0f
#define SHOW_M       200.0f
#define ZOOM_M       100.0f
#define PASSED_M     10.0f
#define TAIL_STEP_M  5.0f    /* the search goes on this far after the bend out of a roundabout */
#define RING_OVERLAP_M 15.0f /* the ring of a roundabout may begin this much before the end of the one before it */
#define TURN_EXIT_M  40.0f   /* nor this close to a real turn: a slip road that joins the road it leads to (roads count from 12 m) */
#define BEND_M       30.0f   /* a junction this close to a bend is looked for by itself */
#define BEND_STEP_M  10.0f
#define RING_EXIT_M  15.0f   /* no "straight on" this close to the exit of a roundabout: it is still the exit */
#define THEN_M       100.0f  /* a second turn this close to the first is on the same card */
#define BRIEF_MS     8000     /* away from the map: at SHOW_M; from NEAR_M the card stays */
#define NEAR_M       50.0f
#define SOON_M       100.0f  /* a turn that becomes the next one this close: one tone, and the card stays */
#define GPS_STALE_MS 5000    /* no fresh fix for this long: the "GPS perso" strip shows, so the way-back card hides (its arrow is old) */

typedef ov_nav_next_t nav_t;

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static nav_t s_nav;
static int s_mode = -1;
static volatile uint32_t s_asked_ms;   /* when a next turn cell last asked for the turn, 0 = never */
static lv_obj_t *s_box, *s_icon;
static uint32_t s_gen;       /* the route the search task works on */
static float s_straight_m = -1000;   /* where "straight on" was last announced */

ov_nav_mode_t ov_nav_mode(void)
{
    if (s_mode < 0) {
        if (!ov_store_ready()) return OV_NAV_STREET;
        char v = '2';
        s_mode = ov_store_load("turns", &v, 1) && v >= '0' && v <= '2' ? v - '0' : OV_NAV_STREET;
    }
    return (ov_nav_mode_t)s_mode;
}

void ov_nav_set_mode(ov_nav_mode_t mode)
{
    s_mode = mode;
    char v = (char)('0' + mode);
    ov_store_save("turns", &v, 1);
}

static void publish(const nav_t *n)
{
    portENTER_CRITICAL(&s_mux);
    s_nav = *n;
    portEXIT_CRITICAL(&s_mux);
}

void ov_nav_next(ov_nav_next_t *out)
{
    portENTER_CRITICAL(&s_mux);
    *out = s_nav;
    portEXIT_CRITICAL(&s_mux);
    s_asked_ms = (uint32_t)(esp_timer_get_time() / 1000) | 1;
}

/* A cell of the ride page, also with a menu over it, or of the editor asks twice a second. */
static bool cell_asks(void)
{
    /* signed: the cell may ask between the two readings of the clock */
    return s_asked_ms && (int32_t)((uint32_t)(esp_timer_get_time() / 1000) - s_asked_ms) < 3000;
}

/* Something to announce: a turn, a "straight on" (0 degrees), or a roundabout as one turn, from its entry to end_m. */
typedef struct {
    ov_turn_t turn;
    float end_m;   /* where a roundabout is left; else the turn itself */
    bool ring;
} step_t;

static step_t step_of(const ov_turn_t *t) { return (step_t){ .turn = *t, .end_m = t->at_m }; }

/* From here on the card is over: the exit of a roundabout, or some metres after a turn. */
static float over_m(const step_t *s) { return s->ring ? s->end_m : s->end_m + PASSED_M; }

/* `next`, found after `s`, is only the end of it: of the corner, or of the bend out of a roundabout. */
static bool step_tail(const step_t *s, const ov_turn_t *next)
{
    if (!s->ring) return ov_turn_same(&s->turn, next);
    return next->at_m - s->end_m < OV_TURN_CLUSTER_M && fabsf(remainderf(next->out - s->turn.out, 360.0f)) < 45.0f;
}

/* The track at m, and the roads there. False outside the track; *mapped = false where no map has roads. */
static bool look_at(float m, ov_turn_t *turn, ov_arms_t *arms, bool *mapped)
{
    const int32_t *x, *y, *ele;
    const float *cum;
    float px = 0, py = 0;
    route_lock();
    size_t n = route_points(&x, &y);
    route_profile(&cum, &ele);
    bool ok = ov_turn_at(x, y, cum, n, m, turn, &px, &py);
    route_unlock();
    if (!ok) return false;
    memset(arms, 0, sizeof *arms);
    *mapped = mapview_arms(mapfile_py_to_lat((int32_t)py, 20), mapfile_px_to_lon((int32_t)px, 20), arms);
    return true;
}

/* The roundabout the track goes through at m, or just after it, if it is not over at from_m and does not begin before the
 * end of `before` (NULL: any). False also when the roads cannot be read: then its turns are told one by one. */
static bool find_ring(float m, float from_m, const step_t *before, step_t *step, char *name)
{
    static ov_roads_t *roads;   /* about 18 KB in PSRAM, taken on first use */
    static ov_arms_t arms;
    if (!roads && !(roads = malloc(sizeof *roads))) return false;
    const int32_t *x, *y, *ele;
    const float *cum;
    float px = 0, py = 0, exit_m;
    ov_turn_t t;
    route_lock();
    size_t n = route_points(&x, &y);
    route_profile(&cum, &ele);
    bool ok = ov_turn_at(x, y, cum, n, m, &t, &px, &py);
    route_unlock();
    if (!ok) return false;
    const double lat = mapfile_py_to_lat(py, 20);
    ov_ring_t ring;
    if (!mapview_roads(lat, mapfile_px_to_lon(px, 20), roads) || !ov_ring_find(roads, &ring)) return false;
    const float px_m = (float)(256.0 * (1 << 20) / (40075016.7 * cos(lat * M_PI / 180.0)));   /* zoom 20 */
    route_lock();
    n = route_points(&x, &y);   /* the route may have changed meanwhile */
    route_profile(&cum, &ele);
    ok = ov_ring_pass(roads, x, y, cum, n, m, &ring, px_m, &t, &exit_m);
    route_unlock();
    if (!ok || exit_m <= from_m || (before && t.at_m < before->end_m - RING_OVERLAP_M)) return false;
    *step = (step_t){ .turn = t, .end_m = exit_m, .ring = true };
    bool mapped;
    name[0] = 0;
    if (look_at(exit_m, &t, &arms, &mapped) && mapped) strcpy(name, ov_arms_name(&arms, step->turn.out));
    return true;
}

/* The search of the second turn takes a while: the metres on the card go on meanwhile. */
static void keep_metres(void)
{
    static uint32_t last;
    const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    float remaining, off;
    if (now - last < 500 || s_gen != route_generation()) return;   /* another route: these metres are of the old one */
    last = now;
    if (!route_remaining(&remaining, &off) || off > OFF_ROUTE_M) return;
    const float along = route_length_m() - remaining;
    portENTER_CRITICAL(&s_mux);
    if (s_nav.state == OV_NAV_TURN) s_nav.dist_m = fmaxf(s_nav.at_m - along, 0);
    portEXIT_CRITICAL(&s_mux);
}

/* The road has the same name before and after m: the other one, read at the junction, is that of a side street.
 * False when a name is missing. */
static bool same_road(float m)
{
    static ov_arms_t arms;
    char before[OV_TURN_NAME];
    ov_turn_t turn;
    bool mapped;
    vTaskDelay(pdMS_TO_TICKS(10));
    if (!look_at(m - SAME_ROAD_M, &turn, &arms, &mapped) || !mapped) return false;
    strcpy(before, ov_arms_name(&arms, turn.out - turn.angle + 180.0f));
    if (!before[0]) return false;
    vTaskDelay(pdMS_TO_TICKS(10));
    return look_at(m + SAME_ROAD_M, &turn, &arms, &mapped) && mapped && !strcmp(before, ov_arms_name(&arms, turn.out));
}

/* No "straight on" before these metres: too close to what was told before. -1: nothing was, or another "straight on". */
static float straight_from(const step_t *before)
{
    if (!before) return -1;
    if (before->ring) return before->end_m + RING_EXIT_M;
    return fabsf(before->turn.angle) >= 45.0f ? before->end_m + TURN_EXIT_M : -1;
}

/* The track at m goes straight on over a junction where the road changes its name (or has four roads, if a name is
 * missing). `arms` and `turn` are those of m. */
static bool straight_at(float m, const ov_turn_t *turn, const ov_arms_t *arms, step_t *step, char *name)
{
    if (fabsf(turn->angle) >= 45.0f || !ov_arms_straight(arms, turn->out - turn->angle, turn->out) || same_road(m)) return false;
    strcpy(name, ov_arms_name(arms, turn->out));
    s_straight_m = turn->at_m;
    *step = step_of(turn);
    return true;
}

/* First roundabout between from_m and to_m, or, up to straight_m, junction where the track goes on straight and the road
 * changes its name (or has four roads, if a name is missing): a "turn" of 0 degrees.
 * Silent where the map has no roads. The map is read one point at a time, with a pause so the map page keeps drawing. */
static bool find_on_way(float from_m, float to_m, float straight_m, const step_t *before, step_t *step, char *name)
{
    static ov_arms_t arms;
    const float gap_end = s_straight_m + STRAIGHT_GAP_M;
    const float exit_end = straight_from(before);
    float next;
    for (float m = from_m; m <= to_m; m = next) {
        const bool gap = m >= s_straight_m && m < gap_end;
        next = gap ? fminf(m + STRAIGHT_STEP_M, gap_end) : m + STRAIGHT_STEP_M;
        if (m < exit_end) next = fminf(next, exit_end);   /* what comes just after it is not stepped over */
        ov_turn_t turn;
        bool mapped;
        if (!look_at(m, &turn, &arms, &mapped)) return false;
        if (mapped && ov_arms_junction(&arms)) {   /* a ring has one where it is entered and left */
            if (find_ring(m, from_m, before, step, name)) return true;
            if (!gap && m >= exit_end && m <= straight_m && fabsf(turn.angle) < 45.0f && ov_arms_straight(&arms, turn.out - turn.angle, turn.out)) {
                /* the road may change its name just before a roundabout: that one counts */
                if (find_ring(m + STRAIGHT_STEP_M, from_m, before, step, name)) return true;
                if (straight_at(m, &turn, &arms, step, name)) return true;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
        if (before) keep_metres();
    }
    return false;
}

/* The next corner by itself in (from_m, to_m]. False: none. */
static bool corner_next(float from_m, float to_m, float *at_m)
{
    const int32_t *x, *y, *ele;
    const float *cum;
    route_lock();
    size_t n = route_points(&x, &y);
    route_profile(&cum, &ele);
    bool found = ov_corner_next(x, y, cum, n, from_m, to_m, at_m);
    route_unlock();
    return found;
}

/* The bend at bend_m is no junction, but one may be so close to it that both are one change of direction: a corner of its
 * own there is the turn; else, if `straight`, a fork where the road changes its name. The end of the bend itself is neither. */
static bool find_by_bend(float bend_m, float from_m, bool straight, const step_t *before, step_t *step, char *name)
{
    static ov_arms_t arms;
    ov_turn_t turn;
    bool mapped;
    float at_m = fmaxf(from_m, bend_m - BEND_M);
    while (corner_next(at_m, bend_m + BEND_M, &at_m)) {
        if (fabsf(at_m - bend_m) <= OV_CORNER_M) continue;   /* the bend itself */
        vTaskDelay(pdMS_TO_TICKS(10));
        if (!look_at(at_m, &turn, &arms, &mapped) || !mapped || !ov_arms_junction(&arms) || fabsf(turn.angle) < 45.0f) continue;
        if (find_ring(at_m, from_m, before, step, name)) return true;
        *step = step_of(&turn);
        strcpy(name, ov_arms_name(&arms, turn.out));
        return true;
    }
    if (!straight) return false;
    float end_m = bend_m + BEND_M;
    const int32_t *x, *y, *ele;
    const float *cum;
    route_lock();
    size_t n = route_points(&x, &y);
    route_profile(&cum, &ele);
    if (ov_turn_next(x, y, cum, n, end_m, end_m + STRAIGHT_CLEAR_M, &turn)) end_m = turn.at_m - STRAIGHT_CLEAR_M;
    route_unlock();
    for (at_m = fmaxf(fmaxf(from_m, bend_m - BEND_M), straight_from(before)); at_m <= end_m; at_m += BEND_STEP_M) {
        if (at_m >= s_straight_m && at_m < s_straight_m + STRAIGHT_GAP_M) continue;
        vTaskDelay(pdMS_TO_TICKS(10));
        if (look_at(at_m, &turn, &arms, &mapped) && mapped && ov_arms_junction(&arms) && straight_at(at_m, &turn, &arms, step, name)) return true;
    }
    return false;
}

/* Next turn after from_m that is at a junction (or cannot be checked); before it, a roundabout, or a junction to go
 * straight over. With `first`: what follows that one, no "straight on". With `passed`, a turn just left behind: the end
 * of its corner is not another turn. */
static bool find(float from_m, float to_m, const step_t *first, const step_t *passed, step_t *step, char *name)
{
    static ov_arms_t arms;
    const step_t *corner = first ? first : passed;
    bool begun = !first;          /* the search may begin inside a bend: its end is not a turn */
    bool tail = corner != NULL;   /* a corner has one, looked for once: rounding must not find it for ever; after a ring the search moves on each time */
    while (true) {
        const int32_t *x, *y, *ele;
        const float *cum;
        int32_t tx = 0, ty = 0;
        ov_turn_t turn;
        route_lock();
        size_t n = route_points(&x, &y);
        route_profile(&cum, &ele);
        /* points are zoom 20 pixels: the direction does not depend on the scale */
        bool found = ov_turn_next(x, y, cum, n, from_m, to_m, &turn);
        if (found) { tx = x[turn.index]; ty = y[turn.index]; }
        ov_turn_t bend;
        begun = begun && found && ov_turn_next(x, y, cum, n, from_m - OV_TURN_CLUSTER_M, from_m, &bend) && bend.at_m < from_m && ov_turn_same(&bend, &turn);
        route_unlock();
        name[0] = 0;
        if (begun) {
            begun = false;
            from_m = bend.at_m + OV_TURN_CLUSTER_M;
            continue;
        }
        if (tail && found && step_tail(corner, &turn)) {
            /* a real turn may follow the bend out of a ring at once: look again just after it, not beyond the corner */
            tail = corner->ring;
            from_m = tail ? turn.at_m + TAIL_STEP_M : corner->end_m + OV_TURN_CLUSTER_M;
            continue;
        }
        /* a "straight on" before the turn (30 m clear of it: the turn itself is announced there) */
        const float straight_m = first ? -1 : found ? turn.at_m - STRAIGHT_CLEAR_M : to_m;
        if (find_on_way(from_m, found ? turn.at_m : to_m, straight_m, corner, step, name)) return true;
        if (!found) return false;
        if (find_ring(turn.at_m, from_m, corner, step, name)) return true;
        *step = step_of(&turn);
        memset(&arms, 0, sizeof arms);
        if (!mapview_arms(mapfile_py_to_lat(ty, 20), mapfile_px_to_lon(tx, 20), &arms)) return true;
        if (ov_arms_junction(&arms)) {
            strcpy(name, ov_arms_name(&arms, turn.out));
            return true;
        }
        if (find_by_bend(turn.at_m, from_m, !first, corner, step, name)) return true;
        from_m = turn.at_m + BEND_M;    /* a bend of the same road: not a turn */
    }
}

static void nav_task(void *arg)
{
    s_gen = 0;
    step_t turn, then, passed = { 0 };   /* `passed`: the last one left behind, all 0 = none */
    char name[OV_TURN_NAME], then_name[OV_TURN_NAME];
    bool have = false, have_then = false, then_searched = false;   /* `then`: the turn soon after `turn` */
    float searched_from = 0, searched_to = -1;
    ov_nav_state_t shown = OV_NAV_SEARCH;   /* last published */
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        nav_t out = { 0 };
        gps_fix_t fix;
        gps_get(&fix);
        float remaining, off;
        bool fresh = fix.valid && (uint32_t)(esp_timer_get_time() / 1000) - fix.last_rx_ms < 3000;
        if (ov_nav_mode() == OV_NAV_OFF && !cell_asks()) out.state = OV_NAV_SEARCH;   /* nobody looks */
        else if (!route_loaded()) out.state = OV_NAV_NO_ROUTE;
        else if (!fresh || !route_remaining(&remaining, &off)) out.state = OV_NAV_NO_GPS;
        else if (off > OFF_ROUTE_M || (route_behind() && !route_backwards())) out.state = OV_NAV_OFF_ROUTE;   /* a stretch done long ago is not the way */
        else if (route_backwards()) {
            out.state = OV_NAV_BACKWARDS;   /* the turns ahead on the route are behind the rider; the right way again: a new search */
            have = false;
            searched_to = -1;
            s_straight_m = -1000;
        } else out.state = OV_NAV_NONE;
        if (out.state != OV_NAV_NONE) {
            shown = out.state;
            publish(&out);
            continue;
        }
        float along = route_length_m() - remaining;
        if (s_gen != route_generation()) {
            s_gen = route_generation();
            shown = OV_NAV_SEARCH;   /* the turn of the old route is over */
            s_straight_m = -1000;
            passed = (step_t){ 0 };
            have = false;
            searched_to = -1;
        }
        if (have && have_then && along > over_m(&turn) && along <= over_m(&then)) {
            passed = turn;
            turn = then;   /* known already: no search, which would show it late */
            strcpy(name, then_name);
            have_then = then_searched = false;
        }
        if (have && (along > over_m(&turn) || turn.turn.at_m - along > LOOK_AHEAD_M + LOOK_SLACK_M)) {
            if (along > turn.end_m) passed = turn;
            have = false;
            searched_to = -1;
        }
        /* with nothing ahead, look again only after riding some way */
        if (!have && (searched_to < 0 || along > searched_from + 200 || along < searched_from - 50)) {
            if (shown != OV_NAV_TURN && shown != OV_NAV_NONE) {   /* the first search takes a while: no old message meanwhile */
                nav_t wait = { .state = OV_NAV_SEARCH };
                publish(&wait);
            }
            have = find(along + PASSED_M / 2, along + LOOK_AHEAD_M, NULL, along > passed.end_m ? &passed : NULL, &turn, name);
            have_then = then_searched = false;
            searched_from = along;
            searched_to = along + LOOK_AHEAD_M;
            if (have && route_remaining(&remaining, &off)) along = route_length_m() - remaining;   /* the search took a while */
        }
        if (have) {
            out.state = OV_NAV_TURN;
            out.dist_m = turn.turn.at_m > along ? turn.turn.at_m - along : 0;   /* 0 all the way through a roundabout */
            out.at_m = turn.turn.at_m;
            out.angle = turn.turn.angle;
            strcpy(out.name, name);
            if (have_then) {
                out.then_gap_m = fmaxf(then.turn.at_m - turn.end_m, 1);   /* two rings may touch */
                out.then_angle = then.turn.angle;
            }
        }
        shown = out.state;
        publish(&out);
        if (have && !then_searched) {   /* after publishing: the first turn does not wait for it */
            have_then = find(turn.end_m + PASSED_M * (turn.ring ? 0.5f : 1.5f), turn.end_m + THEN_M, &turn, NULL, &then, then_name) &&
                        then.turn.at_m - turn.end_m <= THEN_M;   /* the sharpest point may lie a little further than asked */
            then_searched = true;
        }
    }
}

#define ICON 48
#define CARD_W (LCD_H_RES - 8)
#define CARD_H 60   /* read from the saddle: size over what it covers */
#define CARD_BORDER 1   /* turn card: border and gap to the tile, so the tile radius follows R_PANEL */
#define CARD_GAP 5
#define BACK_BORDER 2   /* return card: thicker border, smaller gap */
#define BACK_GAP 3
#define ARROW_W 76   /* turn card in arrow mode: arrow, distance, bar stacked */
#define ARROW_H 86
#define THEN_W 54    /* room at the right end for the second turn */
#define THEN_TILE 30
#define THEN_ICON 26

static float seg_dist(float px, float py, float ax, float ay, float bx, float by)
{
    float dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
    float t = l2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / l2 : 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return hypotf(px - ax - t * dx, py - ay - t * dy);
}

/* White arrow, smoothed (4x4 samples per pixel): a stem that curves into the new direction, solid head. */
void ov_nav_arrow(lv_obj_t *canvas, uint32_t *pix, int side, float angle)
{
    const float k = side / 48.0f;   /* drawn on a 48 pixel grid, then scaled */
    float a = angle * (float)M_PI / 180.0f, ux = sinf(a), uy = -cosf(a);
    /* built around the corner at (0, 0), then centred on its own outline */
    const float pt[6][3] = { { 0, 17 * k, 3.5f * k }, { 0, 0, 3.5f * k }, { 22 * k * ux, 22 * k * uy, 0 },
                             { (9 * ux - 10 * uy) * k, (9 * uy + 10 * ux) * k, 0 }, { (9 * ux + 10 * uy) * k, (9 * uy - 10 * ux) * k, 0 }, { 0, 17 * k, 3.5f * k } };
    float x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    for (int i = 0; i < 6; i++) {
        x0 = fminf(x0, pt[i][0] - pt[i][2]); x1 = fmaxf(x1, pt[i][0] + pt[i][2]);
        y0 = fminf(y0, pt[i][1] - pt[i][2]); y1 = fmaxf(y1, pt[i][1] + pt[i][2]);
    }
    float cx = side / 2 - (x0 + x1) / 2, cy = side / 2 - (y0 + y1) / 2;
    float bx = cx + 9 * k * ux, by = cy + 9 * k * uy;              /* base of the head */
    float curve[9][2];                                     /* from the stem to the head, around the corner */
    for (int i = 0; i < 9; i++) {
        float t = i / 8.0f, s = 1 - t;
        curve[i][0] = s * s * cx + 2 * s * t * cx + t * t * bx;
        curve[i][1] = s * s * (cy + 11 * k) + 2 * s * t * cy + t * t * by;
    }
    float tx = cx + 22 * k * ux, ty = cy + 22 * k * uy;            /* tip */
    const float len = hypotf(tx - bx, ty - by), slope = 10 * k / len;
    for (int y = 0; y < side; y++) {
        for (int x = 0; x < side; x++) {
            /* from the middle of the pixel (its samples are less than 0.6 away): all inside or all outside needs no samples */
            float mx = x + 0.5f, my = y + 0.5f, d = seg_dist(mx, my, cx, cy + 17 * k, cx, cy + 11 * k);
            for (int i = 0; i < 8; i++) d = fminf(d, seg_dist(mx, my, curve[i][0], curve[i][1], curve[i + 1][0], curve[i + 1][1]));
            float al = (mx - bx) * ux + (my - by) * uy, ac = fabsf((mx - bx) * -uy + (my - by) * ux), edge = 0.6f * (1 + slope);
            bool in_head = al >= 0.6f && al <= len - 0.6f && ac <= slope * (len - al) - edge;
            bool near_head = al >= -0.6f && al <= len + 0.6f && ac <= slope * (len - al) + edge;
            if (in_head || d <= 3.5f * k - 0.6f || (!near_head && d > 3.5f * k + 0.6f)) {
                pix[y * side + x] = in_head || d <= 3.5f * k ? 0xffffffff : 0x00ffffff;
                continue;
            }
            int hit = 0;
            for (int s = 0; s < 16; s++) {
                float px = x + (s % 4 + 0.5f) / 4, py = y + (s / 4 + 0.5f) / 4;
                float along = (px - bx) * ux + (py - by) * uy, across = fabsf((px - bx) * -uy + (py - by) * ux);
                bool line = seg_dist(px, py, cx, cy + 17 * k, cx, cy + 11 * k) <= 3.5f * k;
                for (int i = 0; i < 8 && !line; i++)
                    line = seg_dist(px, py, curve[i][0], curve[i][1], curve[i + 1][0], curve[i + 1][1]) <= 3.5f * k;
                hit += line || (along >= 0 && along <= len && across <= 10 * k * (1 - along / len));
            }
            pix[y * side + x] = (uint32_t)(hit * 255 / 16) << 24 | 0xffffff;
        }
    }
    lv_canvas_set_buffer(canvas, pix, side, side, LV_COLOR_FORMAT_ARGB8888);
    lv_obj_invalidate(canvas);
}

static void arrow_into(lv_obj_t *canvas, uint32_t *pix, int *drawn, float angle)
{
    if ((int)angle == *drawn) return;
    *drawn = (int)angle;
    ov_nav_arrow(canvas, pix, ICON, angle);
}

/* Arrow pictures live in PSRAM (malloc > 64 B), taken on first use: 3 x 9 KB less internal .bss. NULL: no arrow. */
static uint32_t *pix_get(uint32_t **p)
{
    if (!*p) *p = malloc(sizeof(uint32_t) * ICON * ICON);
    return *p;
}

static void arrow(float angle)
{
    static uint32_t *pix;
    static int drawn = 1000;
    if (pix_get(&pix)) arrow_into(s_icon, pix, &drawn, angle);
}

static lv_obj_t *plain_box(lv_obj_t *parent, int w, int h, lv_color_t color, int radius)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, color, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

typedef struct { lv_obj_t *box, *tile, *icon, *dist, *name, *track, *bar; } card_t;

static void card_paint(const card_t *c);

/* One turn card inside `parent`, empty: card_layout fills it. */
static void card_make(card_t *c, lv_obj_t *parent)
{
    c->box = plain_box(parent, CARD_W, CARD_H, theme_colors()->panel, R_PANEL);
    lv_obj_set_style_border_width(c->box, CARD_BORDER, 0);
    c->tile = plain_box(c->box, ICON, ICON, lv_color_hex(OV_NAV_BLUE), R_PANEL - CARD_BORDER - CARD_GAP);   /* concentric with the card */
    c->icon = lv_canvas_create(c->tile);
    c->dist = lv_label_create(c->box);
    lv_obj_set_style_text_font(c->dist, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(c->dist, lv_color_white(), 0);
    c->name = lv_label_create(c->box);
    lv_label_set_long_mode(c->name, LV_LABEL_LONG_DOT);
    lv_obj_set_height(c->name, 17);
    lv_obj_set_style_text_font(c->name, &lv_font_montserrat_14, 0);
    c->track = plain_box(c->box, CARD_W - 72, 3, theme_colors()->line, 2);
    c->bar = plain_box(c->box, 0, 3, theme_colors()->accent, 2);
    card_paint(c);   /* border and text colours */
}

/* Colours follow the theme; card_make paints once, the callers repaint after a theme change. The border is the one strong edge
 * over the map: dark ink by day, the theme line by night. */
static void card_paint(const card_t *c)
{
    const theme_colors_t *t = theme_colors();
    lv_obj_set_style_bg_color(c->box, t->panel, 0);
    lv_obj_set_style_border_color(c->box, theme_current() == THEME_DARK ? t->line : t->fg, 0);
    lv_obj_set_style_text_color(c->dist, t->fg, 0);
    lv_obj_set_style_text_color(c->name, t->muted, 0);
    lv_obj_set_style_bg_color(c->track, t->line, 0);
    lv_obj_set_style_bg_color(c->bar, t->accent, 0);
}

/* Size and place the parts for a mode: the arrow only card is small (circle above, distance below, as the original
 * firmware), the other one is wide with the street name when there is one. `room`: left free at the right end. */
static void card_layout(const card_t *c, ov_nav_mode_t mode, float dist_m, const char *street, int width, int room)
{
    lv_label_set_text_fmt(c->dist, "%d %s", ((int)units_conv("m", dist_m) + 5) / 10 * 10, units_label("m"));
    if (mode == OV_NAV_ARROW) {
        lv_obj_set_size(c->box, ARROW_W + room, ARROW_H);
        lv_obj_set_pos(c->tile, (ARROW_W - 2 * CARD_BORDER - ICON) / 2, CARD_GAP);   /* centred */
        lv_obj_set_style_text_font(c->dist, &lv_font_montserrat_20, 0);
        lv_obj_set_width(c->dist, ARROW_W);
        lv_obj_set_style_text_align(c->dist, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(c->dist, 0, 54);
        lv_obj_set_width(c->track, 56);
        lv_obj_set_pos(c->track, 10, 78);   /* clear of the rounded bottom corners */
        lv_obj_set_pos(c->bar, 10, 78);
        lv_obj_set_width(c->bar, (int)(56 * dist_m / SHOW_M));
        lv_obj_add_flag(c->name, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    int tx = ICON + 16, tw = width - tx - 8 - room;
    lv_obj_set_size(c->box, width, CARD_H);
    lv_obj_set_pos(c->tile, CARD_GAP, CARD_GAP);
    lv_obj_set_style_text_font(c->dist, &lv_font_montserrat_28, 0);
    lv_obj_set_width(c->dist, LV_SIZE_CONTENT);
    lv_obj_set_style_text_align(c->dist, LV_TEXT_ALIGN_LEFT, 0);
    int bw = tw - 6;   /* the bar ends short of the right corner */
    lv_obj_set_width(c->track, bw);
    lv_obj_set_pos(c->track, tx, 52);
    lv_obj_set_pos(c->bar, tx, 52);
    lv_obj_set_width(c->bar, (int)(bw * dist_m / SHOW_M));
    lv_obj_set_pos(c->dist, tx, street ? 3 : 11);
    lv_obj_set_width(c->name, tw);
    lv_obj_set_pos(c->name, tx, 34);
    if (street) {
        lv_label_set_text(c->name, street);
        lv_obj_remove_flag(c->name, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(c->name, LV_OBJ_FLAG_HIDDEN);
    }
}

/* The card as the settings show it: the real parts, a left turn in 120 m (static, shared arrow). */
void ov_nav_preview(lv_obj_t *parent, ov_nav_mode_t mode, const char *street, int width)
{
    static uint32_t *pix;
    int drawn = 1000;   /* every card has its own canvas: always attach the picture */
    card_t c;
    card_make(&c, parent);
    card_paint(&c);
    if (pix_get(&pix)) arrow_into(c.icon, pix, &drawn, 270);
    card_layout(&c, mode, 120, street, width, 0);
}

static card_t s_card, s_back;
static ov_dismiss_t s_turn_dismiss;   /* the turn card closed by a tap */
static bool s_back_dismissed;         /* the rejoin card closed by a tap: until the way back is gone or found again */

/* a tap on a card closes it (the map below does not see the tap) */
static void card_clickable(lv_obj_t *box, lv_event_cb_t cb)
{
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box, cb, LV_EVENT_CLICKED, NULL);
}

static void turn_tap_cb(lv_event_t *e)
{
    (void)e;
    ov_dismiss_tap(&s_turn_dismiss);
    lv_obj_add_flag(s_card.box, LV_OBJ_FLAG_HIDDEN);
}

static void back_tap_cb(lv_event_t *e)
{
    (void)e;
    s_back_dismissed = true;
    lv_obj_add_flag(s_back.box, LV_OBJ_FLAG_HIDDEN);
}

/* "Torna alla traccia" (canvas FuoriPercorso): takes the place of the turn card while off the route. */

static bool back_card(void)
{
    static uint32_t *pix;
    static int drawn = 1000;
    static uint32_t no_fix_since;   /* lv_tick of the first call without a fresh fix, 0: have one */
    float left, angle, turn_m;
    char name[OV_TURN_NAME];
    gps_fix_t fix;
    gps_get(&fix);
    uint32_t now = lv_tick_get();
    if (fix.valid && (uint32_t)(esp_timer_get_time() / 1000) - fix.last_rx_ms < 3000) no_fix_since = 0;
    else if (!no_fix_since) no_fix_since = now | 1;
    bool stale = no_fix_since && now - no_fix_since >= GPS_STALE_MS;
    if (stale || !ov_back_info(&left, &angle, &turn_m, name)) {
        s_back_dismissed = false;   /* the way back is gone: the next one shows again */
        if (s_back.box) lv_obj_add_flag(s_back.box, LV_OBJ_FLAG_HIDDEN);
        return false;
    }
    if (!s_back.box) {
        card_make(&s_back, lv_layer_top());
        lv_obj_set_style_border_width(s_back.box, BACK_BORDER, 0);
        lv_obj_set_style_radius(s_back.tile, R_PANEL - BACK_BORDER - BACK_GAP, 0);
        lv_obj_set_style_bg_color(s_back.tile, theme_status(TS_AMBER), 0);
        lv_obj_set_style_image_recolor(s_back.icon, theme_status_fg(TS_AMBER), 0);
        lv_obj_set_style_image_recolor_opa(s_back.icon, LV_OPA_COVER, 0);
        lv_obj_add_flag(s_back.track, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_back.bar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(s_back.tile, BACK_GAP, BACK_GAP);   /* inside the thicker border */
        lv_obj_set_pos(s_back.dist, ICON + 14, 1);
        lv_obj_set_pos(s_back.name, ICON + 14, 33);
        lv_obj_set_width(s_back.name, CARD_W - ICON - 22);
        lv_obj_set_style_text_font(s_back.name, ui_font(&lv_font_montserrat_14), 0);   /* accents and the middle dot */
        card_clickable(s_back.box, back_tap_cb);
    }
    if (s_back_dismissed) {
        lv_obj_add_flag(s_back.box, LV_OBJ_FLAG_HIDDEN);
        return true;   /* the way back exists: the turn card stays out */
    }
    card_paint(&s_back);
    lv_obj_set_style_border_color(s_back.box, theme_status(TS_AMBER), 0);
    if (pix_get(&pix)) arrow_into(s_back.icon, pix, &drawn, 45 * roundf(angle / 45));
    int m = ((int)left + 5) / 10 * 10, t = ((int)turn_m + 5) / 10 * 10;
    /* the big number: to the next turn, or to the track when no turn is left */
    int big = turn_m >= 0 ? t : m;
    if (turn_m >= 0 && turn_m < 10) lv_label_set_text(s_back.dist, "Ora");
    else if (big < 1000) lv_label_set_text_fmt(s_back.dist, "%d %s", ((int)units_conv("m", big) + 5) / 10 * 10, units_label("m"));
    else {
        char far[16];
        units_far(far, sizeof far, big, 1);
        lv_label_set_text(s_back.dist, far);
    }
    char plain[OV_TURN_NAME] = "";
    if (name[0] && ov_nav_mode() != OV_NAV_ARROW) mapnames_fold(plain, name, sizeof plain);
    const char *line = plain[0] ? plain : turn_m >= 0 ? ov_turn_text(angle) : ov_back_behind() ? "Torna indietro" : "Segui la linea gialla";
    if (strcmp(lv_label_get_text(s_back.name), line)) lv_label_set_text(s_back.name, line);
    int strip = ui_strip_bottom();
    lv_obj_set_pos(s_back.box, 4, strip ? strip + 4 : 30);
    lv_obj_remove_flag(s_back.box, LV_OBJ_FLAG_HIDDEN);
    return true;
}

/* The second turn at the right end of the turn card: a smaller arrow, the metres between the two turns under it. */
static void then_show(float gap_m, float angle)
{
    static lv_obj_t *tile, *icon, *gap;
    static uint32_t *pix;   /* 2.7 KB in PSRAM, as the other arrows */
    static int drawn = 1000;
    if (gap_m <= 0) {
        if (!tile) return;
        lv_obj_add_flag(tile, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(gap, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (!tile) {
        tile = plain_box(s_card.box, THEN_TILE, THEN_TILE, lv_color_hex(OV_NAV_BLUE), R_TILE);
        icon = lv_canvas_create(tile);
        lv_obj_center(icon);
        gap = lv_label_create(s_card.box);
        lv_obj_set_style_text_font(gap, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_align(gap, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_width(gap, THEN_W);
    }
    if (!pix) pix = malloc(sizeof(uint32_t) * THEN_ICON * THEN_ICON);
    int a = 45 * (int)roundf(angle / 45);
    if (pix && a != drawn) {
        drawn = a;
        ov_nav_arrow(icon, pix, THEN_ICON, a);
    }
    bool small = ov_nav_mode() == OV_NAV_ARROW;
    int x = (small ? ARROW_W + THEN_W : CARD_W) - 2 * CARD_BORDER - THEN_W - 1;
    lv_obj_set_pos(tile, x + (THEN_W - THEN_TILE) / 2, small ? 14 : CARD_GAP);
    lv_obj_set_pos(gap, x, small ? 57 : 37);
    lv_obj_set_style_text_color(gap, theme_colors()->fg, 0);
    lv_label_set_text_fmt(gap, "+%d %s", ((int)units_conv("m", gap_m) + 5) / 10 * 10, units_label("m"));
    lv_obj_remove_flag(tile, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(gap, LV_OBJ_FLAG_HIDDEN);
}

float ov_nav_turn_m(void)
{
    portENTER_CRITICAL(&s_mux);
    float m = s_nav.state == OV_NAV_TURN ? s_nav.dist_m : -1;
    portEXIT_CRITICAL(&s_mux);
    return ov_nav_mode() == OV_NAV_OFF ? -1 : m;
}

static void ui_cb(lv_timer_t *t)
{
    static uint32_t brief_until;
    static ov_announce_t ann;
    portENTER_CRITICAL(&s_mux);
    nav_t n = s_nav;
    portEXIT_CRITICAL(&s_mux);
    bool ahead = n.state == OV_NAV_TURN && ov_nav_mode() != OV_NAV_OFF;   /* directions off: only the cell shows the turn */
    uint32_t now = lv_tick_get();
    bool close = ahead && n.dist_m <= SHOW_M && ride_mode() != RIDE_IDLE;   /* only during a ride */
    mapview_turn_zoom(ahead && n.dist_m <= ZOOM_M);
    if (ov_announce_step(&ann, close, n.at_m, n.dist_m, SOON_M, NEAR_M)) {
        brief_until = now + BRIEF_MS;
        if (!config_get()->turn_mute) ov_beep_alert(OV_TONE_START);   /* turn in sight, then at the turn */
    }
    bool back = back_card();
    bool away = ov_pages_active() || !ui_map_visible();   /* a menu, or a page without the map: the card shows 8 s, then stays from the turn point on (NEAR_M, SOON_M) */
    bool show = !back && close && (!away || ann.near || (int32_t)(brief_until - now) > 0);
    bool dismissed = ov_dismiss_step(&s_turn_dismiss, ahead && ride_mode() != RIDE_IDLE, n.at_m, n.dist_m, SHOW_M + 30.0f,
                                     ann.stay ? SHOW_M : NEAR_M);   /* announced once: closed, it does not come back at 50 m */
    show = show && !dismissed && !ui_turn_cell_visible();   /* the page has the turn in a cell of its own */
    mapview_compass_low(show || (back && !s_back_dismissed));
    if (!show) {
        if (s_box) lv_obj_add_flag(s_box, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (!s_box) {
        card_make(&s_card, lv_layer_top());
        s_box = s_card.box;
        s_icon = s_card.icon;
        card_clickable(s_box, turn_tap_cb);
    }
    lv_obj_remove_flag(s_box, LV_OBJ_FLAG_HIDDEN);
    int strip = ui_strip_bottom();
    lv_obj_set_pos(s_box, 4, strip ? strip + 4 : 30);   /* under the status bar, or under a warning strip */
    card_paint(&s_card);
    arrow(45 * roundf(n.angle / 45));   /* clean shapes: slight, right, sharp */
    char plain[OV_TURN_NAME];
    bool street = ov_nav_mode() == OV_NAV_STREET && n.name[0];
    if (street) {   /* a name we cannot write leaves the card without the street line */
        mapnames_fold(plain, n.name, sizeof plain);
        street = plain[0];
    }
    card_layout(&s_card, ov_nav_mode(), n.dist_m, street ? plain : NULL, CARD_W, n.then_gap_m > 0 ? THEN_W : 0);
    then_show(n.then_gap_m, n.then_angle);
}

void ov_nav_start(void)
{
    lv_timer_create(ui_cb, 500, NULL);
    ov_back_start();
    xTaskCreate(nav_task, "ov_nav", 6144, NULL, 2, NULL);
}
