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

bool ov_form_get(const char *body, const char *key, char *out, size_t size)
{
    if (!size) return false;
    out[0] = 0;
    if (!body || !key || !*key) return false;
    size_t kl = strlen(key);
    const char *p = body;
    while (*p) {
        if (!strncmp(p, key, kl) && p[kl] == '=') { p += kl + 1; break; }
        p = strchr(p, '&');
        if (!p) return false;
        p++;
    }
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
