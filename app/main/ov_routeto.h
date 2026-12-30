/* Best way from one point to another on the road graph of an .ovroads file (tools/gen_roads.py).
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Pure C. The answer is always the cheapest route, never an approximation: when the memory is not enough it says so. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "ov_router.h"          /* ov_pt_t and the first three results */

#define OV_ROUTETO_NO_DEST -4   /* no road within 100 m of the destination, or only roads apart from the others */
#define OV_ROUTETO_TOO_FAR -5   /* the memory allowed is not enough */
#define OV_ROUTETO_STOPPED -6   /* tick() said stop */

typedef struct {
    uint32_t budget;            /* bytes the search may hold; 0: OV_ROUTETO_BUDGET */
    bool (*tick)(void *ctx, uint32_t nodes);    /* often, nodes visited so far: progress and yield; false stops. May be NULL */
    void *ctx;
    bool plain;                 /* tests: search without the straight line to the destination (Dijkstra) */
} ov_routeto_opt_t;

#define OV_ROUTETO_BUDGET (5u * 1024 * 1024)

typedef struct {
    ov_pt_t *pt;                /* the line, from `from` to the road next to `to`; free() it */
    int n;
    float len_m, cost;          /* cost: metres times the factor of each road for the profile */
    uint32_t nodes, tiles, reads, bytes, peak;      /* visited, tiles seen, reads and bytes of the file, most memory held */
} ov_routeto_t;

/* profile: 0 road, 1 gravel, 2 mtb, 3 trekking. Returns the number of points (>= 2) or a negative result;
 * the counts are filled in either way, pt only with a route. opt may be NULL. */
int ov_routeto(const char *path, ov_pt_t from, ov_pt_t to, int profile, const ov_routeto_opt_t *opt, ov_routeto_t *out);
