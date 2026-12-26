/* openvelo: the rider's activities. SPDX-License-Identifier: GPL-3.0-or-later
 * Up to OV_PROFILES_MAX, each of one of OV_TYPES types (road, gravel, MTB, trekking: icon, colour, routing
 * costs). The list is stored in the two-slot state "activities", the current one in "activity" (by id).
 * Each has its own data pages in openvelo/config/pages-<id> (ov_actpages.h). Without a stored list there is one
 * activity per type, with the pause and lap values the settings held before. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define OV_TYPES        4
#define OV_COLORS       8   /* card colours, the first OV_TYPES are the types' own */
#define OV_PROFILES_MAX 8
#define OV_PROFILE_NAME 24

typedef struct {
    char id[12];                  /* directory name, never reused */
    char name[OV_PROFILE_NAME];
    uint8_t type;                 /* 0 road, 1 gravel, 2 MTB, 3 trekking */
    uint8_t hidden;               /* not offered on Home */
    uint8_t icon;                 /* which of the OV_TYPES bike icons, chosen by the rider */
    uint8_t color;                /* 0 .. OV_COLORS-1, chosen by the rider */
    uint8_t pause_on, pause10;    /* automatic pause and its speed, km/h x 10 */
    uint16_t lap_m;               /* automatic lap, 0 = off */
    uint8_t bike;                 /* id of the bike used (ov_bikes), 0 = the first one */
} ov_profile_t;

const char *ov_type_name(int type);
int ov_profile_count(void);
int ov_profile_shown_count(void);
const ov_profile_t *ov_profile(int index);   /* NULL outside the list */
int ov_profile_current(void);                /* index; first call reads the stored choice */
void ov_profile_select(int index);           /* stores the choice when the card allows it */
int ov_profile_add(int type);                /* new index, -1 when the list is full */
bool ov_profile_remove(int index);           /* false when it is the only one */
void ov_profile_set_name(int index, const char *name);   /* NULL or "": the type's name again */
bool ov_profile_set_shown(int index, bool shown);        /* false: the last one on Home stays */
void ov_profile_set_bike(int index, int bike_id);
void ov_profile_set_type(int index, int type);          /* the kind of route the way back is worked out for */
void ov_profile_set_icon(int index, int icon);
void ov_profile_set_color(int index, int color);
void ov_profile_set_values(int index, bool pause_on, uint8_t pause10, uint16_t lap_m);
void ov_profile_keep(void);                  /* the store was just made: the list in memory becomes the stored one */
void ov_profile_reload(void);                /* after the settings were loaded */
