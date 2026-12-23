/* openvelo: two-slot storage, plain C (also built by the host tests). SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include "ov_slot.h"

#define MAGIC 0x31534C4Fu   /* "OLS1" */

typedef struct {
    uint32_t magic, seq, len, crc;   /* crc over seq, len and payload */
    uint8_t data[OV_SLOT_MAX];
} slot_t;
#define HDR offsetof(slot_t, data)

static uint32_t crc32_add(uint32_t crc, const void *p, size_t n)
{
    const uint8_t *b = p;
    crc = ~crc;
    while (n--) {
        crc ^= *b++;
        for (int i = 0; i < 8; i++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return ~crc;
}

static uint32_t slot_crc(const slot_t *s)
{
    uint32_t crc = crc32_add(0, &s->seq, sizeof s->seq);
    crc = crc32_add(crc, &s->len, sizeof s->len);
    return crc32_add(crc, s->data, s->len);
}

/* *failed is set, never cleared, when the file could not be read; missing or damaged is not that */
static bool read_slot(const char *path, slot_t *s, bool *failed)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        if (errno != ENOENT) *failed = true;
        return false;
    }
    size_t n = fread(s, 1, sizeof *s, f);
    if (ferror(f)) *failed = true;
    fclose(f);
    return n >= HDR && s->magic == MAGIC && s->len > 0 && s->len <= OV_SLOT_MAX && n == HDR + s->len
           && s->crc == slot_crc(s);
}

/* 0 or 1 = newest valid slot (left in *s), -1 = none */
static int newest(const char *path_a, const char *path_b, slot_t *s, bool *failed)
{
    slot_t other;
    bool a = read_slot(path_a, s, failed), b = read_slot(path_b, &other, failed);
    if (b && (!a || (int32_t)(other.seq - s->seq) > 0)) {
        *s = other;
        return 1;
    }
    return a ? 0 : -1;
}

size_t ov_slot_load_checked(const char *path_a, const char *path_b, void *data, size_t size, bool *failed)
{
    slot_t s;
    *failed = false;
    if (newest(path_a, path_b, &s, failed) < 0 || s.len > size) return 0;
    memcpy(data, s.data, s.len);
    return s.len;
}

size_t ov_slot_load(const char *path_a, const char *path_b, void *data, size_t size)
{
    bool failed;
    return ov_slot_load_checked(path_a, path_b, data, size, &failed);
}

bool ov_slot_save(const char *path_a, const char *path_b, const void *data, size_t len)
{
    if (!len || len > OV_SLOT_MAX) return false;
    slot_t s;
    bool failed = false;
    int cur = newest(path_a, path_b, &s, &failed);
    if (failed) return false;
    const char *path = cur == 0 ? path_b : path_a;
    s.seq = cur < 0 ? 1 : s.seq + 1;
    s.magic = MAGIC;
    s.len = (uint32_t)len;
    memcpy(s.data, data, len);
    s.crc = slot_crc(&s);
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(&s, 1, HDR + len, f) == HDR + len;
    if (fflush(f) != 0 || fsync(fileno(f)) != 0) ok = false;
    if (fclose(f) != 0) ok = false;
    slot_t back;
    return ok && read_slot(path, &back, &failed) && back.seq == s.seq;
}

size_t ov_file_read(const char *path, void *data, size_t size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(data, 1, size, f);
    bool whole = fgetc(f) == EOF && !ferror(f);
    fclose(f);
    return whole ? n : 0;
}

static bool same_content(const char *path, const char *data, size_t len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char buf[128];
    size_t at = 0, n;
    bool same = true;
    while (same && (n = fread(buf, 1, sizeof buf, f)) > 0) {
        same = at + n <= len && !memcmp(buf, data + at, n);
        at += n;
    }
    fclose(f);
    return same && at == len;
}

bool ov_file_replace(const char *path, const void *data, size_t len)
{
    char tmp[160], old[160];
    if (snprintf(tmp, sizeof tmp, "%s.new", path) >= (int)sizeof tmp) return false;
    snprintf(old, sizeof old, "%s.old", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, len, f) == len;
    if (fflush(f) != 0 || fsync(fileno(f)) != 0) ok = false;
    if (fclose(f) != 0) ok = false;
    if (!ok || !same_content(tmp, data, len)) return false;
    FILE *cur = fopen(path, "rb");
    if (cur) {
        fclose(cur);
        remove(old);                                   /* FatFS does not rename over a file */
        if (rename(path, old) != 0) return false;
    }
    return rename(tmp, path) == 0;
}
