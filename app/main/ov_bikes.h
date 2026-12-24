/* openvelo: the rider's bikes (name, weight, wheel). SPDX-License-Identifier: GPL-3.0-or-later
 * Stored with ov_store ("bikes", two slots, only when the store is ready). Which bike is in use is a property of
 * the activity (ov_profile_t.bike holds the bike's id). Without a stored list there is one default bike. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define OV_BIKES_MAX 6
#define OV_BIKE_NAME 24

typedef struct {
    char name[OV_BIKE_NAME];
    uint8_t id;        /* 1..255, what an activity refers to */
    uint8_t unused;
    uint32_t reserved; /* held the starting km; kept so saved lists stay readable */
    uint16_t wheel_mm; /* wheel circumference, for the speed sensor */
    uint16_t kg10;     /* weight, 0.1 kg */
} ov_bike_t;

void ov_bikes_keep(void);                 /* the store was just made: the list in memory becomes the stored one */
int ov_bikes_count(void);
const ov_bike_t *ov_bike(int i);          /* NULL outside the list */
int ov_bikes_find(int id);                /* index of the bike with this id, the first one when none has it */
/* Adds "Bici 2", "Bici 3", ... as a draft: in the list (always last) but not saved until ov_bikes_commit().
 * Returns its index, or -1 when the list is full or the store is not ready. A new add drops an older draft. */
int ov_bikes_add(void);
bool ov_bikes_is_draft(int i);
bool ov_bikes_commit(void);               /* keep the draft and save the list; false (still a draft) when the save failed; no draft: true */
void ov_bikes_discard(void);              /* drop the draft; no draft: nothing */
void ov_bikes_set_size(int i, int wheel_mm, int kg10);   /* both clamped */
void ov_bikes_set_name(int i, const char *name);   /* the caller cuts it on a character boundary; NULL or "" ignored */
bool ov_bikes_remove(int i);              /* false when it is the only bike */
