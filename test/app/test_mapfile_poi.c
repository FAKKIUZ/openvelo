/* The name of a point of interest comes out of the POI block, and the records after it stay aligned.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "../../app/main/mapfile.c"

static char s_got[4][64];
static int s_n;
static void on_poi(int32_t lat, int32_t lon, const uint16_t *tags, int ntags, const char *name, void *ctx)
{
    (void)lat; (void)lon; (void)tags; (void)ntags; (void)ctx;
    snprintf(s_got[s_n++], 64, "%s", name);
}

int main(void)
{
    uint8_t d[512];
    unsigned n = 0;
    /* one record: dlat, dlon, layer + 1 tag, tag id, flags, then the strings */
#define HEAD(flags) do { d[n++] = 0; d[n++] = 0; d[n++] = 0x51; d[n++] = 0; d[n++] = (flags); } while (0)
#define STR(s, len) do { d[n++] = (len); memcpy(d + n, s, len); n += (len); } while (0)
    char lng[100];
    memset(lng, 'a', sizeof lng);
    HEAD(0x80); STR("Curno", 5);
    HEAD(0xC0); STR(lng, 100); STR("12", 2);
    HEAD(0x40); STR("7", 1);
    HEAD(0x80); STR("Mozzo", 5);
    char *tag = "place=village";
    mapfile_t mf = { .n_poi_tags = 1, .poi_tags = &tag, .poi = on_poi };
    rd_t r = { .fd = -1, .buf = d, .cap = sizeof d, .len = n };
    read_pois(&mf, &r, 4, 0, 0);
    assert(!r.err && s_n == 4 && r.pos == n);
    assert(!strcmp(s_got[0], "Curno"));
    assert(strlen(s_got[1]) == 63);
    assert(!strcmp(s_got[2], ""));
    assert(!strcmp(s_got[3], "Mozzo"));
    const char *own = "OpenVelo viaggio, OpenStreetMap contributors (ODbL)", *other = "Another map";
    assert(our_comment((const uint8_t *)own, (uint32_t)strlen(own)) && !our_comment((const uint8_t *)other, (uint32_t)strlen(other)));
    assert(!our_comment((const uint8_t *)own, 8) && !our_comment((const uint8_t *)own, 0));
    puts("test_mapfile_poi: ok");
    return 0;
}
