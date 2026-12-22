/* openvelo: reader of the original firmware's route files, NAVIGATION/route_<n>.bin. SPDX-License-Identifier: GPL-3.0-or-later
 * Read only. Format: docs/hardware/vendor-route-format.md. No ESP or driver headers. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define OV_VROUTE_DIR   "NAVIGATION"     /* relative to the card */
#define OV_VROUTE_NAME  33               /* 32 bytes in the file and the final 0 */
#define OV_VROUTE_BLOCK (64 * 1024)      /* a longer block is taken as damage (largest seen: under 5 KB) */

typedef struct {
    uint32_t created;                    /* Unix seconds */
    uint32_t len_m;
    char name[OV_VROUTE_NAME];           /* UTF-8, never cut in the middle of a character; may be empty */
} ov_vroute_head_t;

/* true for a route name of this kind: "NAVIGATION/route_<...>.bin" */
bool ov_vroute_is(const char *name);

/* Reads the header from the start of `f` and leaves it on the first block. */
bool ov_vroute_head(FILE *f, ov_vroute_head_t *h);

/* `ele_m` is NAN when the point has none. */
typedef void (*ov_vroute_pt_cb)(double lat, double lon, float ele_m, void *ctx);

/* Reads one block and reports its points. 1: a block was read; 0: end of the track; -1: damaged or cut file. */
int ov_vroute_block(FILE *f, uint8_t *buf, size_t cap, ov_vroute_pt_cb cb, void *ctx);
