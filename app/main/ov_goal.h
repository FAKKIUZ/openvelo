/* openvelo: one simple goal for the ride (distance, time or heart rate zone).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef enum { GOAL_NONE, GOAL_KM, GOAL_TIME, GOAL_ZONE } ov_goal_t;

int  ov_goal_pct(void);                        /* 0..100 of a distance or time goal, -1 otherwise */
void ov_goal_label(char *buf, size_t n);       /* what was asked: "60 km", "1:30 h", "Zona 2", "" */
void ov_goal_value(char *buf, size_t n);       /* data cell: what is left, or "zone now/wanted" */
/* once a second: true when there is something to tell the rider */
bool ov_goal_event(bool riding, bool idle, char *title, size_t nt, char *sub, size_t ns);
/* the last event told was the goal reached (100%), not half way or a zone drift */
bool ov_goal_last_done(void);
