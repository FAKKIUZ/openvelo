/* openvelo: the Home totals of the rides already read, kept in a file so that a start does not read every ride again.
 * The file can always be made again from the rides. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OV_TOT_NAME 24

typedef struct {
    char name[OV_TOT_NAME];
    uint32_t size;      /* a changed size means the ride is read again */
    float metres;
    uint32_t ms;
    uint8_t vendor;     /* the maker's FITS/FIT folder */
    uint8_t ok;         /* read without errors: only these are kept */
} ov_totride_t;

/* A ride of the list in memory. */
typedef struct {
    ov_totride_t c;
    bool seen, read;    /* seen: found in its folder by the current look; read: c holds its figures */
} ov_totent_t;

/* A ride file found on the card: added to the list if new, to be read again if its size changed. A name that does not
 * fit, or a ride past `max`, is left out. Clear every `seen` before the look. */
void ov_totcache_see(ov_totent_t *e, int *n, int max, const char *name, bool vendor, uint32_t size);
/* After the look: drops the rides not seen. True if a ride with figures in the file is gone. */
bool ov_totcache_sweep(ov_totent_t *e, int *n);

/* Bytes needed for `n` rides. */
size_t ov_totcache_size(int n);
/* Writes the rides with `ok` set into `buf` (ov_totcache_size(n) bytes) and returns the length. */
size_t ov_totcache_encode(const ov_totride_t *r, int n, void *buf);
/* Reads at most `max` rides; returns how many, 0 if the data is not a whole, sound file. */
int ov_totcache_decode(const void *buf, size_t len, ov_totride_t *r, int max);
