/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/fields.h
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (data fields, groups of the chooser); see UPSTREAM.md. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "stats.h"

/* Data fields: everything a page cell can show. Most are a statistic of a
 * measured parameter (current / min / max / avg of stats.h); a few are
 * "other" values (time of day, session time, ...). Field ids are stored in
 * the page configuration, so keep them stable. */

typedef uint8_t field_id_t;

enum {
    FIELD_NONE = 0,
    FIELD_TIME_OF_DAY,     /* nRF RTC (UTC + configured offset), GPS fallback */
    FIELD_SESSION_TIME,    /* since the last stats reset, minus pauses */
    FIELD_BATTERY_PCT,
    FIELD_SATS,            /* GPS satellites used / in view */
    FIELD_HEADING,         /* compass direction of travel from the GPS course */
    FIELD_SUNRISE,         /* today's sunrise / sunset at the last GPS position (sun.c) */
    FIELD_SUNSET,
    FIELD_STAT_BASE = 8,   /* FIELD_STAT(stat, agg), room for 14 stats */
    /* distance / laps (trip.c) */
    FIELD_DISTANCE = 64,
    FIELD_LAPS,
    FIELD_LAP_DIST,
    FIELD_LAP_TIME,
    FIELD_LAP_SPEED,
    FIELD_PRELAP_TIME,
    FIELD_PRELAP_DIST,
    FIELD_SUNSET_IN,       /* h:mm until today's sunset */
    FIELD_ROUTE_LEFT,      /* km along the loaded GPX route to its end (route.c) */
    /* health / training (health.c) */
    FIELD_CALORIES,        /* kcal burnt this ride */
    FIELD_KCAL_H,          /* kcal per hour over the session */
    FIELD_HR_ZONE,         /* heart rate zone 0..5 of the live HR */
    FIELD_HR_PCT_MAX,      /* live HR as % of max HR */
    FIELD_HR_PCT_LTHR,     /* live HR as % of LTHR */
    FIELD_ZONE_TIME,       /* time in the current HR zone */
    FIELD_PWR_ZONE,        /* power zone 0..7 of the live power */
    FIELD_PWR_PCT_FTP,     /* live power as % of FTP */
    FIELD_PWR_KG,          /* live power per kg body weight */
    /* electronic shifting (shifting.c) */
    FIELD_GEAR,            /* rear gear as "3/13" (current of total) */
    FIELD_GEAR_FRONT,      /* front gear as "1/2" */
    FIELD_GEAR_COMBO,      /* both as "2x11" (front x rear position) */
    FIELD_SHIFT_BATT,      /* shifting group battery: voltage, else its status */
    FIELD_MAP,             /* openvelo: not a value: the cell hosts the map (mapview.c), one per page */
    FIELD_GOAL,            /* openvelo: what is left of the goal (ov_goal.c) */
    FIELD_NEXT_POINT,      /* openvelo: next waypoint of the route, its name is the caption */
    /* openvelo: the climb ahead (ov_climb_info); "--" without one */
    FIELD_CLIMB_IN,        /* km to its foot, "--" once started */
    FIELD_CLIMB_LEFT,      /* km to its top */
    FIELD_CLIMB_UP,        /* metres still to climb */
    FIELD_CLIMB_GRADE,     /* gradient of the next 100 m, % */
    FIELD_CLIMB_AVG,       /* average gradient of the whole climb, % */
    FIELD_CLIMB_NUM,       /* "1/2" */
    FIELD_CLIMB_CAT,       /* "Cat. 4" .. "HC" */
    FIELD_CLIMB_PROFILE,   /* not a value: the cell draws the climb (header, profile, foot), see ov_ride_climbprof_create */
    FIELD_TOTAL_TIME,      /* openvelo: since the start of the ride, pauses included */
    FIELD_ASCENT,          /* openvelo: metres climbed since the start of the ride */
    FIELD_TIME_LEFT,       /* openvelo: h:mm to the end of the route at the average speed of the ride (ov_eta.c) */
    FIELD_ARRIVAL,         /* openvelo: the time of day at the end of the route */
    FIELD_ROUTE_PROFILE,   /* openvelo: not a value: the cell draws the whole route, see ov_ride_routeprof_create */
    FIELD_HR_ZONE_BAR,     /* openvelo: the cell draws the zones as a bar (ov_zonebar.c); as a text, the zone */
    FIELD_PWR_ZONE_BAR,
    FIELD_NEXT_TURN,       /* openvelo: not a value: the cell shows the next turn of the route (ov_turncell.c) */
    FIELD_PWR_3S,          /* openvelo: average power of the last 3, 10 and 30 seconds (ov_hist.c) */
    FIELD_PWR_10S,
    FIELD_PWR_30S,
    FIELD_HR_GRAPH,        /* openvelo: the cell draws the last 18 minutes (ov_graph.c); as a text, the live value */
    FIELD_PWR_GRAPH,
    FIELD_SPEED_GRAPH,
    FIELD_COUNT
};

typedef enum { AGG_CUR, AGG_MIN, AGG_MAX, AGG_AVG, AGG_COUNT } field_agg_t;

#define FIELD_STAT(stat, agg) ((field_id_t)(FIELD_STAT_BASE + (stat) * AGG_COUNT + (agg)))
#define FIELD_STAT_END        (FIELD_STAT_BASE + STAT_COUNT * AGG_COUNT)

void fields_init(void);
const char *field_name(field_id_t id);   /* "Avg Speed" */
const char *field_unit(field_id_t id);   /* "km/h", "" for none */
/* Current text of the field ("--" when unknown). */
void field_value(field_id_t id, char *buf, size_t n);
/* openvelo: a believable text in its place, for the editor of the data pages only: never in a ride. */
void field_example(field_id_t id, char *buf, size_t n);
#define FIELD_EXAMPLE_ZONE 3   /* the training zone of the examples */

/* Sunrise / sunset text as shown in a cell (also used by the idle screen). */
void field_fmt_sun(bool rise, char *buf, size_t n);

/* Data sources that are not statistics. */
void fields_set_battery_pct(uint8_t pct);

/* Chooser: every field is in one group. The items stay valid; a long group has a heading above some of its items. */
int field_group_count(void);
const char *field_group_name(int group);
int field_group_items(int group, const field_id_t **items);   /* how many */
const char *field_group_heading(int group, field_id_t id);    /* above this item, NULL for none */
