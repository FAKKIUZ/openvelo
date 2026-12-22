/* openvelo: see ov_totcache.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <string.h>
#include "ov_totcache.h"

#define MAGIC 0x3154564Fu   /* "OVT1" */

typedef struct { uint32_t magic, count; } head_t;

void ov_totcache_see(ov_totent_t *e, int *n, int max, const char *name, bool vendor, uint32_t size)
{
    if (strlen(name) >= OV_TOT_NAME) return;
    int i = 0;
    while (i < *n && (e[i].c.vendor != vendor || strcmp(e[i].c.name, name))) i++;
    if (i == *n) {
        if (*n == max) return;
        memset(&e[i], 0, sizeof e[i]);
        e[i].c.vendor = vendor;
        strcpy(e[i].c.name, name);
        (*n)++;
    }
    if (e[i].c.size != size) e[i].read = false;
    e[i].c.size = size;
    e[i].seen = true;
}

bool ov_totcache_sweep(ov_totent_t *e, int *n)
{
    bool gone = false;
    int kept = 0;
    for (int i = 0; i < *n; i++) {
        if (e[i].seen) e[kept++] = e[i];
        else gone |= e[i].c.ok;
    }
    *n = kept;
    return gone;
}

size_t ov_totcache_size(int n)
{
    return sizeof(head_t) + (size_t)n * sizeof(ov_totride_t);
}

size_t ov_totcache_encode(const ov_totride_t *r, int n, void *buf)
{
    head_t h = { MAGIC, 0 };
    uint8_t *p = (uint8_t *)buf + sizeof h;
    for (int i = 0; i < n; i++) {
        if (!r[i].ok) continue;
        memcpy(p, &r[i], sizeof r[i]);
        p += sizeof r[i];
        h.count++;
    }
    memcpy(buf, &h, sizeof h);
    return ov_totcache_size((int)h.count);
}

int ov_totcache_decode(const void *buf, size_t len, ov_totride_t *r, int max)
{
    head_t h;
    if (len < sizeof h) return 0;
    memcpy(&h, buf, sizeof h);
    if (h.magic != MAGIC || h.count > (uint32_t)max || len != ov_totcache_size((int)h.count)) return 0;
    const uint8_t *p = (const uint8_t *)buf + sizeof h;
    for (uint32_t i = 0; i < h.count; i++, p += sizeof r[0]) {
        memcpy(&r[i], p, sizeof r[0]);
        if (!memchr(r[i].name, 0, OV_TOT_NAME) || !isfinite(r[i].metres) || r[i].metres < 0 || r[i].ok != 1) return 0;
    }
    return (int)h.count;
}
