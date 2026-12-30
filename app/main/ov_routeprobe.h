/* Measures one search of the router (ov_router.c) on real roads. Development build only (-DOV_DEVCON, docs in
 * tools/perf/README.md); reads the .ovroads files, writes nothing. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "ov_router.h"

typedef struct {
    int result;                 /* points, or OV_ROUTER_*; NO_ROAD also when the destination has no road within 100 m */
    float len_m;
    uint32_t nodes;             /* nodes seen by the search */
    uint32_t reads, bytes;      /* tile reads of the search; a tile read again counts again */
    int64_t total_us, io_us;    /* the search: all of it, and the part spent in fseek and fread */
    int64_t open_us;            /* open the file and find the road of the destination; not in total_us */
    uint32_t psram_low;         /* lowest free PSRAM seen at a tile read; 0 on the PC */
} ov_routeprobe_t;

/* One search with a cold tile cache, from `from` to the road nearest to `to`. */
void ov_routeprobe_run(const char *path, ov_pt_t from, ov_pt_t to, int profile, ov_routeprobe_t *out);
void ov_routeprobe_print(FILE *f, const char *name, int profile, float straight_m, const ov_routeprobe_t *p);

/* The fixed searches of `route bench`, the same on the device and on the PC. */
typedef struct { const char *name; ov_pt_t from, to; } ov_routeprobe_case_t;
extern const ov_routeprobe_case_t ov_routeprobe_cases[];
extern const int ov_routeprobe_ncases;
float ov_routeprobe_straight(ov_pt_t a, ov_pt_t b);

#ifdef ESP_PLATFORM
/* The console command, args after the word `route`: "bench" or "<lat> <lon> <lat> <lon> [profile 0-3]".
 * Runs in a task of its own with the size and priority of ov_back; false: bad arguments, or one is running. */
bool ov_routeprobe_command(const char *args);
#endif
