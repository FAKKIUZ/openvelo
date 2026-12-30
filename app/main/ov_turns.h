/* Turns of a track, checked against the roads of the map. SPDX-License-Identifier: GPL-3.0-or-later
 * Pure C. Bearings are degrees clockwise from north. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OV_TURN_NAME 48
#define OV_ARMS      8
#define OV_TURN_CLUSTER_M 30.0f   /* the sharpest point within this distance is the turn */

typedef struct {
    size_t index;           /* point of the track at the turn */
    float at_m;             /* metres from the start */
    float angle;            /* change of direction, + = right */
    float out;              /* bearing after the turn */
} ov_turn_t;

/* First change of direction of at least 45 degrees with at_m in [from_m, to_m].
 * x, y are Web Mercator pixels (y grows southwards), cum the metres from the start. */
bool ov_turn_next(const int32_t *x, const int32_t *y, const float *cum, size_t n,
                  float from_m, float to_m, ov_turn_t *turn);

/* The next corner by itself in (from_m, to_m]: a point of the track where the direction changes by at least 45 degrees over
 * OV_CORNER_M before and after it, the sharpest of those as close as that. Two corners that ov_turn_next takes for one
 * are told apart. *at_m = its metres; false: none. */
#define OV_CORNER_M 10.0f
bool ov_corner_next(const int32_t *x, const int32_t *y, const float *cum, size_t n, float from_m, float to_m, float *at_m);

/* `next`, found after `first`, is only the end of the same corner: a hairpin still bends the same way some metres on.
 * It ends in the direction in which `first` left. Two corners the opposite way, or a second one that turns the route
 * further, are two turns, however close. */
bool ov_turn_same(const ov_turn_t *first, const ov_turn_t *next);

/* The track `m` metres from the start, which need not be one of its points: position (px, py, in the same pixels),
 * and the change of direction and bearing there, as ov_turn_next would see them (index = the point before it).
 * False if m is outside the track. */
bool ov_turn_at(const int32_t *x, const int32_t *y, const float *cum, size_t n, float m, ov_turn_t *turn,
                float *px, float *py);

/* What a way is for a rider: a road, a path (track, cycle path...), or only for walkers. The lowest wins. */
typedef enum { OV_WAY_ROAD, OV_WAY_PATH, OV_WAY_FOOT } ov_way_t;

/* Directions in which roads leave the surroundings of a point: three or more
 * make a junction, two are only a bend. */
typedef struct {
    int n;
    float bearing[OV_ARMS];
    char name[OV_ARMS][OV_TURN_NAME];
    ov_way_t kind[OV_ARMS];  /* the best way in that direction */
} ov_arms_t;

/* From the tags of a way: its "highway=...", and whether bikes may ride there (ov_way_bikes() of any of its tags):
 * then a footway is a path. */
ov_way_t ov_way_kind(const char *highway, bool bikes);
bool ov_way_bikes(const char *tag);
/* One road, or path; points in metres east / north of the junction. name may be NULL. */
void ov_arms_way(ov_arms_t *a, const float *east, const float *north, size_t n, const char *name, ov_way_t kind);
/* The map cuts a road into pieces. ov_arms_way() takes only those that pass by the point: a road whose first piece ends
 * before the circle, and whose second begins too far away, would have no arm. So the pieces around the point are kept
 * aside, and ov_arms_join() follows such a road from piece to piece up to the circle; where it forks
 * a road comes before a path, then the straightest.
 * Start with n = n_pts = 0; pieces that do not fit are left out (then that arm may be missing, as without this). */
#define OV_WAYS    96
#define OV_WAY_PTS 512
typedef struct {
    int n, n_pts;
    struct { uint16_t first, n; bool near; ov_way_t kind; char name[OV_TURN_NAME]; } way[OV_WAYS];
    float east[OV_WAY_PTS], north[OV_WAY_PTS];
} ov_ways_t;
/* Same arguments as ov_arms_way(), for every way. */
void ov_ways_add(ov_ways_t *w, const float *east, const float *north, size_t n, const char *name, ov_way_t kind);
/* After all the ways. */
void ov_arms_join(ov_arms_t *a, const ov_ways_t *w);
bool ov_arms_junction(const ov_arms_t *a);
/* Announce "straight on" at a junction (three roads or more) when the road changes its name: `in` is the bearing
 * of arrival, `out` of departure. If a name is missing: only with four roads or more.
 * Paths count only for who rides on one. Never when the road of arrival or of departure is not seen there, or is only
 * for walkers (a pavement beside the road). */
bool ov_arms_straight(const ov_arms_t *a, float in, float out);
/* Name of the road leaving towards `out`, "" if none or unnamed. */
const char *ov_arms_name(const ov_arms_t *a, float out);

/* Roundabouts. The maps do not mark them: one is told by its shape, roads that follow an almost whole circle. A ring counts
 * only if the track goes through it (ov_ring_pass), which leaves out most round blocks of houses. */
#define OV_RING_MIN_M    5.0f
#define OV_RING_MAX_M    60.0f
#define OV_RING_NEAR_M   12.0f    /* the point is inside the ring or this close to it */
#define OV_RING_REACH_M  (2 * OV_RING_MAX_M + OV_RING_NEAR_M)   /* roads are needed this far from the point */
#define OV_ROADS    512
#define OV_ROAD_PTS 2048
typedef struct {
    int n, n_pts;
    float reach;                             /* roads are kept up to here */
    struct { uint16_t first, n; } road[OV_ROADS];
    float east[OV_ROAD_PTS], north[OV_ROAD_PTS];
} ov_roads_t;                                /* about 18 KB: PSRAM */
typedef struct { float east, north, r; } ov_ring_t;   /* metres from the point */
/* One way, in metres east / north of the point; only OV_WAY_ROAD is kept. Start with n = n_pts = 0. When
 * they do not fit, the farthest are left out: then only the large rings are not found, and their turns are told as
 * without this. */
void ov_roads_add(ov_roads_t *w, const float *east, const float *north, size_t n, ov_way_t kind);
/* The ring at the point; if there are more, the one the point is in, or the nearest. Of two, one inside the other, the
 * inner one: the outer is a block of houses around it. */
bool ov_ring_find(const ov_roads_t *w, ov_ring_t *ring);
/* The track through a ring as one turn: at_m = where it enters, angle = from the direction before the ring to the one
 * after it, whatever it does inside; *exit_m = where it leaves. `m` is the place on the track the ring was looked for,
 * px_m the pixels in one metre there, `w` the roads around it. False if the track only passes beside the ring, or starts
 * or ends in it. A rider who keeps wide and leaves at the first exit is told from a road beside the ring by the change
 * of direction, and because no other road is there. */
bool ov_ring_pass(const ov_roads_t *w, const int32_t *x, const int32_t *y, const float *cum, size_t n, float m,
                  const ov_ring_t *ring, float px_m, ov_turn_t *turn, float *exit_m);

/* Words for a turn of `angle` degrees (+ = right), rounded to 45: keep, turn, hairpin, turn around.
 * The texts are Italian keys of ov_tr.inc; they fit a 20 character line. */
const char *ov_turn_text(float angle);

/* When a turn is announced (a tone; away from the map also the card for some seconds): as it comes in sight, and again at
 * near_m. A turn that is already within soon_m when it becomes the next one is announced once, and its card stays. */
typedef struct { bool on, near, stay; float at_m; } ov_announce_t;
/* Call at every tick; `close`: a turn is in sight and a ride is on. Returns true when the turn is announced now. */
bool ov_announce_step(ov_announce_t *a, bool close, float at_m, float dist_m, float soon_m, float near_m);

/* A card closed by a tap stays hidden for that turn. It comes back when the turn is at near_m or less (if it was
 * closed further away), and is forgotten when there is no turn, the turn is beyond far_m, or another turn takes its
 * place: at_m (metres from the start of the route) changes, or the distance jumps up (the same turn, a lap later). */
typedef struct { bool hidden; float last_m, last_at_m; } ov_dismiss_t;
void ov_dismiss_tap(ov_dismiss_t *d);
/* Call at every tick; `active`: a turn is ahead and a ride is on. Returns true while the card must stay hidden. */
bool ov_dismiss_step(ov_dismiss_t *d, bool active, float at_m, float dist_m, float far_m, float near_m);
