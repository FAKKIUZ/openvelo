/* openvelo: see ov_form.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <string.h>
#include "ov_form.h"
#include "ov_czech.h"

static int hex(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* the value of the field that starts at `p`, decoded into raw bytes (at most `size`-1) */
static size_t decode(const char *p, char *raw, size_t size)
{
    size_t n = 0;
    while (*p && *p != '&' && n + 1 < size) {
        if (*p == '+') { raw[n++] = ' '; p++; }
        else if (*p == '%' && hex(p[1]) >= 0 && hex(p[2]) >= 0) { raw[n++] = (char)(hex(p[1]) * 16 + hex(p[2])); p += 3; }
        else raw[n++] = *p++;
    }
    raw[n] = 0;
    return n;
}

/* where the value of `key` starts; NULL: no such field */
static const char *find(const char *body, const char *key)
{
    if (!body || !key || !*key) return NULL;
    size_t kl = strlen(key);
    for (const char *p = body; *p; p++) {
        if (!strncmp(p, key, kl) && p[kl] == '=') return p + kl + 1;
        p = strchr(p, '&');
        if (!p) break;
    }
    return NULL;
}

/* bytes of the character at `p`; 0: a control character or not UTF-8. The text ends with a 0, that fits nowhere inside. */
static size_t whole_char(const unsigned char *p)
{
    if (p[0] >= 0x20 && p[0] < 0x7F) return 1;
    size_t len = p[0] >= 0xC2 && p[0] <= 0xDF ? 2 : p[0] >= 0xE0 && p[0] <= 0xEF ? 3 : p[0] >= 0xF0 && p[0] <= 0xF4 ? 4 : 0;
    for (size_t i = 1; i < len; i++) if ((p[i] & 0xC0) != 0x80) return 0;
    if (p[0] == 0xC2 && p[1] < 0xA0) return 0;                       /* control characters too */
    return len;
}

bool ov_form_whole(const char *body, const char *key, char *out, size_t size)
{
    if (!size) return false;
    out[0] = 0;
    const char *p = find(body, key);
    if (!p) return true;
    char raw[96];
    size_t n = decode(p, raw, sizeof raw), i = 0;
    bool ok = n < size && n + 1 < sizeof raw;
    while (ok && i < n) {
        size_t len = whole_char((const unsigned char *)raw + i);
        ok = len != 0;
        i += len;
    }
    if (ok) memcpy(out, raw, n + 1);
    memset(raw, 0, sizeof raw);
    return ok;
}

bool ov_form_get(const char *body, const char *key, char *out, size_t size)
{
    if (!size) return false;
    out[0] = 0;
    const char *p = find(body, key);
    if (!p) return false;
    char raw[96];
    size_t n = decode(p, raw, sizeof raw);
    size_t o = 0;
    for (size_t i = 0; i < n;) {
        unsigned char c = (unsigned char)raw[i];
        size_t len = 0;
        if (c >= 0x20 && c < 0x7F) len = 1;
        else if (c == 0xC2 && i + 1 < n && (unsigned char)raw[i + 1] >= 0xA1 && (unsigned char)raw[i + 1] <= 0xBF) len = 2;
        else if (c == 0xC3 && i + 1 < n && (unsigned char)raw[i + 1] >= 0x80 && (unsigned char)raw[i + 1] <= 0xBF) len = 2;
        else if ((c == 0xC4 || c == 0xC5) && i + 1 < n && ((unsigned char)raw[i + 1] & 0xC0) == 0x80 &&
                 ov_czech((uint32_t)(c & 0x1F) << 6 | ((unsigned char)raw[i + 1] & 0x3F))) len = 2;
        if (!len) { i++; continue; }   /* anything else is dropped: control bytes, other scripts, broken UTF-8 */
        if (o + len + 1 > size) break;
        memcpy(out + o, raw + i, len);
        o += len;
        i += len;
    }
    out[o] = 0;
    while (o && out[o - 1] == ' ') out[--o] = 0;
    size_t lead = 0;
    while (out[lead] == ' ') lead++;
    if (lead) memmove(out, out + lead, o - lead + 1);
    return out[0] != 0;
}
