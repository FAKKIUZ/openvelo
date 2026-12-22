/* openvelo: reader of the original firmware's route files, see ov_vroute.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <string.h>
#include "ov_vroute.h"

#define HEAD_BYTES 128
#define MARK_AT    124

bool ov_vroute_is(const char *name)
{
    size_t l = strlen(name), d = sizeof OV_VROUTE_DIR;   /* the folder and its '/' */
    return l > d + 10 && !strncmp(name, OV_VROUTE_DIR "/route_", d + 6) && !strcmp(name + l - 4, ".bin");
}

static uint32_t u32(const uint8_t *p) { return p[0] | p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* drops a UTF-8 character the 32-byte field has cut in half */
static void trim_utf8(char *s)
{
    size_t n = strlen(s), i = n;
    while (i && ((uint8_t)s[i - 1] & 0xC0) == 0x80) i--;
    if (!i) { s[0] = 0; return; }
    uint8_t lead = (uint8_t)s[i - 1];
    size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
    if (n - (i - 1) < need) s[i - 1] = 0;
}

bool ov_vroute_head(FILE *f, ov_vroute_head_t *h)
{
    uint8_t b[HEAD_BYTES];
    if (fseek(f, 0, SEEK_SET) || fread(b, 1, sizeof b, f) != sizeof b) return false;
    if (memcmp(b + MARK_AT, "\xA5\x5A\x55\xAA", 4)) return false;
    h->created = u32(b);
    h->len_m = u32(b + 40);
    memcpy(h->name, b + 4, OV_VROUTE_NAME - 1);
    h->name[OV_VROUTE_NAME - 1] = 0;
    trim_utf8(h->name);
    return true;
}

/* ---- the little protobuf the blocks need ---- */

typedef struct { const uint8_t *p, *end; } pb_t;

static bool varint(pb_t *s, uint64_t *v)
{
    *v = 0;
    for (int shift = 0; shift < 64 && s->p < s->end; shift += 7) {
        uint8_t c = *s->p++;
        *v |= (uint64_t)(c & 0x7F) << shift;
        if (!(c & 0x80)) return true;
    }
    return false;
}

/* Next field: its number, and its value (varint / fixed) or its bytes (`sub`). */
static bool field(pb_t *s, unsigned *num, unsigned *type, uint64_t *v, pb_t *sub)
{
    uint64_t key, len;
    if (!varint(s, &key)) return false;
    *num = (unsigned)(key >> 3);
    *type = (unsigned)(key & 7);
    if (*type == 0) return varint(s, v);
    if (*type == 2) {
        if (!varint(s, &len) || len > (uint64_t)(s->end - s->p)) return false;
        *sub = (pb_t){ s->p, s->p + len };
        s->p += len;
        return true;
    }
    size_t n = *type == 5 ? 4 : *type == 1 ? 8 : 0;
    if (!n || n > (size_t)(s->end - s->p)) return false;
    s->p += n;
    return true;
}

static int32_t zigzag(uint64_t v) { return (int32_t)((uint32_t)(v >> 1) ^ (0u - (uint32_t)(v & 1))); }

static bool point(pb_t s, ov_vroute_pt_cb cb, void *ctx)
{
    double lat = 0, lon = 0;
    float ele = NAN;
    bool has_lat = false, has_lon = false;
    while (s.p < s.end) {
        unsigned num, type;
        uint64_t v;
        pb_t sub;
        if (!field(&s, &num, &type, &v, &sub)) return false;
        if (type != 0) continue;
        if (num == 1) { lat = zigzag(v) * (180.0 / 2147483648.0); has_lat = true; }
        else if (num == 2) { lon = zigzag(v) * (180.0 / 2147483648.0); has_lon = true; }
        else if (num == 3) ele = zigzag(v) / 10.0f;
    }
    if (has_lat && has_lon && lat > -85 && lat < 85) cb(lat, lon, ele, ctx);
    return true;
}

int ov_vroute_block(FILE *f, uint8_t *buf, size_t cap, ov_vroute_pt_cb cb, void *ctx)
{
    uint8_t l[4];
    if (fread(l, 1, 4, f) != 4) return -1;
    uint32_t len = u32(l);
    if (len == 0xFFFFFFFFu) return 0;
    if (!len || len > cap || fread(buf, 1, len, f) != len) return -1;
    pb_t s = { buf, buf + len };
    while (s.p < s.end) {
        unsigned num, type;
        uint64_t v;
        pb_t sub;
        if (!field(&s, &num, &type, &v, &sub)) return -1;
        if (num == 3 && type == 2 && !point(sub, cb, ctx)) return -1;
    }
    return 1;
}
