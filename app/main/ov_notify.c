/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ov_notify.h"
#include <string.h>

#define WORK 400   /* cleaned text before the cut; the input is cut at WORK bytes */

/* Strict UTF-8 decoder: returns the number of bytes used (>= 1); *cp = 0xFFFFFFFF for an invalid sequence. */
static size_t decode(const unsigned char *s, size_t n, uint32_t *cp)
{
    unsigned char c = s[0];
    *cp = 0xFFFFFFFFu;
    if (c < 0x80) { *cp = c; return 1; }
    size_t len = c >= 0xF0 && c <= 0xF4 ? 4 : c >= 0xE0 ? 3 : c >= 0xC2 ? 2 : 0;
    if (c > 0xF4 || !len || len > n) return 1;
    uint32_t v = c & (len == 2 ? 0x1F : len == 3 ? 0x0F : 0x07);
    for (size_t i = 1; i < len; i++) {
        if ((s[i] & 0xC0) != 0x80) return 1;
        v = (v << 6) | (s[i] & 0x3F);
    }
    if ((len == 3 && v < 0x800) || (len == 4 && v < 0x10000) || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) return 1;
    *cp = v;
    return len;
}

/* The Czech letters of the fonts above Latin-1 (EXTRA in tools/gen_latin_font.py). */
static bool czech(uint32_t cp)
{
    static const uint16_t k[] = { 0x10C, 0x10D, 0x10E, 0x10F, 0x11A, 0x11B, 0x147, 0x148, 0x158, 0x159, 0x160, 0x161,
                                  0x164, 0x165, 0x16E, 0x16F, 0x17D, 0x17E };
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++) if (k[i] == cp) return true;
    return false;
}

/* What a code point becomes: 0 drop, 1 keep as it is, 2 replace by *rep, 3 blank. */
static int rule(uint32_t cp, const char **rep)
{
    if (cp == 0xFFFFFFFFu) return 0;
    if (cp == '\t' || cp == '\n' || cp == '\r' || cp == 0x85 || cp == 0xA0 || cp == ' ') return 3;
    if (cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp < 0xA0)) return 0;
    if (cp < 0x7F) return 1;
    if (cp == 0xAD) return 0;
    if (cp <= 0xFF || czech(cp)) return 1;
    if (cp >= 0x0400 && cp <= 0x045F) return 1;                     /* the Cyrillic of the fonts */
    if ((cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 || cp == 0x2029 || cp == 0x202F || cp == 0x205F || cp == 0x3000) return 3;
    *rep = NULL;
    if ((cp >= 0x2010 && cp <= 0x2015) || cp == 0x2212) *rep = "-";
    else if (cp >= 0x2018 && cp <= 0x201B) *rep = "'";
    else if (cp >= 0x201C && cp <= 0x201F) *rep = "\"";
    else if (cp == 0x2022) *rep = "*";
    else if (cp == 0x2026) *rep = "...";
    else if (cp == 0x20AC) *rep = "EUR";
    return *rep ? 2 : 0;                                            /* emoji, marks, CJK, ...: dropped */
}

size_t ov_notify_clean(char *dst, size_t cap, const char *src, size_t max_chars)
{
    if (!dst || !cap) return 0;
    dst[0] = 0;
    if (!src) return 0;
    char work[WORK + 8];
    size_t w = 0, chars = 0, n = strnlen(src, WORK);
    bool pending = false, over = false, long_in = n == WORK && src[WORK];
    const unsigned char *s = (const unsigned char *)src;
    for (size_t i = 0; i < n && !over;) {
        uint32_t cp;
        size_t used = decode(s + i, n - i, &cp);
        const char *rep = NULL;
        int r = rule(cp, &rep);
        const char *out = NULL;
        size_t olen = 0, och = 0;
        char one[4];
        if (r == 3) pending = w > 0;
        else if (r == 1) {
            if (cp < 0x80) { one[0] = (char)cp; olen = 1; } else { memcpy(one, s + i, used); olen = used; }
            out = one; och = 1;
        } else if (r == 2) { out = rep; olen = och = strlen(rep); }
        if (out) {
            size_t need = olen + (pending ? 1 : 0);
            if (w + need > WORK) { over = true; break; }
            if (pending) { work[w++] = ' '; chars++; pending = false; }
            memcpy(work + w, out, olen);
            w += olen; chars += och;
        }
        i += used;
    }
    over = over || long_in;
    work[w] = 0;
    /* cut: characters and bytes, on a character boundary */
    size_t keep = w;
    if (over || chars > max_chars || w > cap - 1) {
        size_t lim_c = max_chars > 3 ? max_chars - 3 : 0, lim_b = cap > 4 ? cap - 4 : 0;
        size_t b = 0, c = 0;
        while (b < w) {
            size_t l = 1;
            while (b + l < w && ((unsigned char)work[b + l] & 0xC0) == 0x80) l++;
            if (c + 1 > lim_c || b + l > lim_b) break;
            b += l; c++;
        }
        while (b > 0 && work[b - 1] == ' ') b--;
        keep = b;
        memcpy(dst, work, keep);
        if (cap > keep + 3) { memcpy(dst + keep, "...", 3); keep += 3; }
        dst[keep] = 0;
        return keep;
    }
    memcpy(dst, work, keep);
    dst[keep] = 0;
    return keep;
}

bool ov_notify_make(ov_notify_t *n, uint32_t id, const char *app, const char *title, const char *text)
{
    memset(n, 0, sizeof *n);
    n->id = id;
    ov_notify_clean(n->app, sizeof n->app, app, sizeof n->app - 1);
    ov_notify_clean(n->title, sizeof n->title, title, OV_NOTIFY_TITLE_CH);
    ov_notify_clean(n->text, sizeof n->text, text, OV_NOTIFY_TEXT_CH);
    return n->title[0] || n->text[0];
}

static ov_notify_t s_q[OV_NOTIFY_QUEUE];
static unsigned s_head, s_count;

void ov_notify_push(const ov_notify_t *n)
{
    if (!n) return;
    if (s_count == OV_NOTIFY_QUEUE) {                 /* full: the oldest goes */
        memset(&s_q[s_head], 0, sizeof s_q[0]);
        s_head = (s_head + 1) % OV_NOTIFY_QUEUE;
        s_count--;
    }
    s_q[(s_head + s_count) % OV_NOTIFY_QUEUE] = *n;
    s_count++;
}

bool ov_notify_pop(ov_notify_t *out)
{
    if (!s_count) return false;
    if (out) *out = s_q[s_head];
    memset(&s_q[s_head], 0, sizeof s_q[0]);
    s_head = (s_head + 1) % OV_NOTIFY_QUEUE;
    s_count--;
    return true;
}

unsigned ov_notify_remove(uint32_t id)
{
    ov_notify_t keep[OV_NOTIFY_QUEUE];
    unsigned k = 0, gone = 0;
    for (unsigned i = 0; i < s_count; i++) {
        ov_notify_t *e = &s_q[(s_head + i) % OV_NOTIFY_QUEUE];
        if (e->id == id) gone++; else keep[k++] = *e;
    }
    if (!gone) return 0;
    memset(s_q, 0, sizeof s_q);
    memcpy(s_q, keep, k * sizeof keep[0]);
    memset(keep, 0, sizeof keep);
    s_head = 0;
    s_count = k;
    return gone;
}

unsigned ov_notify_count(void) { return s_count; }

void ov_notify_clear(void)
{
    memset(s_q, 0, sizeof s_q);
    s_head = s_count = 0;
}
