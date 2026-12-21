/* Host test of app/main/ov_notify_wire.c. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ov_notify_wire.h"

/* Builds an ADD record; returns its length. */
static size_t add(uint8_t *b, uint32_t id, uint8_t flags, const char *app, const char *title, const char *text)
{
    size_t p = 0;
    b[p++] = 1; b[p++] = 1;
    for (int i = 0; i < 4; i++) b[p++] = (uint8_t)(id >> (8 * i));
    b[p++] = flags;
    const char *s[3] = { app, title, text };
    for (int i = 0; i < 3; i++) { size_t n = strlen(s[i]); b[p++] = (uint8_t)n; memcpy(b + p, s[i], n); p += n; }
    return p;
}

static size_t hdr(uint8_t *b, uint8_t op, uint32_t id)
{
    uint8_t h[7] = { 1, op, (uint8_t)id, (uint8_t)(id >> 8), (uint8_t)(id >> 16), (uint8_t)(id >> 24), 0 };
    memcpy(b, h, 7);
    return 7;
}

static void ok_cases(void)
{
    uint8_t b[256]; ov_wire_msg_t m;
    size_t n = add(b, 0x01020304, 2, "wa", "Ada", "ciao \xE2\x80\x9C" "x\xE2\x80\x9D");
    assert(ov_notify_wire_parse(b, n, &m) && m.op == 1 && m.n.id == 0x01020304 && m.n.flags == 2);
    assert(!strcmp(m.n.app, "wa") && !strcmp(m.n.title, "Ada") && !strcmp(m.n.text, "ciao \"x\""));
    n = add(b, 5, 0xFF, "a", "", "solo testo");                     /* empty title is fine; unknown flag bits dropped */
    assert(ov_notify_wire_parse(b, n, &m) && !m.n.title[0] && m.n.flags == 3);
    n = add(b, 5, 0, "a", "t", "");
    assert(ov_notify_wire_parse(b, n, &m) && !m.n.text[0]);
    n = hdr(b, 2, 9);
    assert(ov_notify_wire_parse(b, n, &m) && m.op == 2 && m.n.id == 9);
    n = hdr(b, 3, 0);
    assert(ov_notify_wire_parse(b, n, &m) && m.op == 3);
}

static void bad_cases(void)
{
    uint8_t b[256], big[300]; ov_wire_msg_t m; size_t n;
    n = add(b, 1, 0, "a", "t", "x");
    assert(ov_notify_wire_parse(b, n, &m));
    for (size_t k = 0; k < n; k++) assert(!ov_notify_wire_parse(b, k, &m));      /* every truncation fails */
    b[n] = 0; assert(!ov_notify_wire_parse(b, n + 1, &m));                       /* extra byte */
    b[0] = 2; assert(!ov_notify_wire_parse(b, n, &m));                           /* version */
    b[0] = 1; b[1] = 0; assert(!ov_notify_wire_parse(b, n, &m));                 /* op 0 */
    b[1] = 4; assert(!ov_notify_wire_parse(b, n, &m));                           /* op 4 */
    n = hdr(b, 1, 1); assert(!ov_notify_wire_parse(b, n, &m));                   /* ADD without strings */
    n = hdr(b, 2, 1); b[n] = 0; assert(!ov_notify_wire_parse(b, n + 1, &m));     /* REMOVE with body */
    n = add(b, 1, 0, "a", "\xF0\x9F\x99\x88", "\xE2\x80\x8E");                   /* nothing readable after cleaning */
    assert(!ov_notify_wire_parse(b, n, &m) && !m.n.id && !m.n.title[0]);
    char s[200]; memset(s, 'a', sizeof s); s[199] = 0;
    s[121] = 0; n = add(b, 1, 0, "a", s, "x"); assert(!ov_notify_wire_parse(b, n, &m));   /* title 121 B */
    s[121] = 'a'; s[25] = 0; n = add(b, 1, 0, s, "t", "x"); assert(!ov_notify_wire_parse(b, n, &m));   /* app 25 B */
    s[25] = 'a'; s[151] = 0; n = add(b, 1, 0, "a", "t", s); assert(n > 185 || !ov_notify_wire_parse(b, n, &m));   /* text 151 B */
    memset(big, 0, sizeof big); big[0] = 1; big[1] = 1;
    assert(!ov_notify_wire_parse(big, 186, &m));                                 /* over max record */
    assert(!ov_notify_wire_parse(NULL, 10, &m));
}

static void limits(void)
{
    uint8_t b[256]; ov_wire_msg_t m;
    char t[121], x[151]; memset(t, 'T', 120); t[120] = 0; memset(x, 'x', 150); x[150] = 0;
    size_t n = add(b, 1, 0, "123456789012345678901234", "t", "x");                /* app 24 B: ok */
    assert(ov_notify_wire_parse(b, n, &m));
    n = add(b, 1, 0, "a", t, "x");
    assert(ov_notify_wire_parse(b, n, &m) && strlen(m.n.title) <= 43);          /* cut to 40 chars + "..." */
    n = add(b, 1, 0, "a", "t", x); assert(n <= 185);
    assert(ov_notify_wire_parse(b, n, &m) && strlen(m.n.text) <= 103);
}

static void apply_cases(void)
{
    uint8_t b[256]; ov_notify_t o; size_t n;
    ov_notify_clear();
    n = add(b, 1, 0, "wa", "A", "uno"); assert(ov_notify_wire_apply(b, n));
    n = add(b, 2, 0, "wa", "B", "due"); assert(ov_notify_wire_apply(b, n));
    assert(ov_notify_count() == 2);
    n = add(b, 1, 0, "wa", "A", "uno bis"); assert(ov_notify_wire_apply(b, n));  /* same id: replaced, not doubled */
    assert(ov_notify_count() == 2);
    n = hdr(b, 2, 2); assert(ov_notify_wire_apply(b, n));
    assert(ov_notify_count() == 1 && ov_notify_pop(&o) && o.id == 1 && !strcmp(o.text, "uno bis"));
    n = add(b, 3, 0, "wa", "C", "tre"); ov_notify_wire_apply(b, n);
    n = hdr(b, 3, 0); assert(ov_notify_wire_apply(b, n) && ov_notify_count() == 0);
    assert(!ov_notify_wire_apply(b, 3) && ov_notify_count() == 0);                /* malformed: nothing happens */
    uint8_t c[4]; ov_notify_wire_caps(c);
    assert(c[0] == 1 && c[1] == 40 && c[2] == 100 && c[3] == 185);
}

/* The device keeps 47 bytes of title and 111 of text: a longer one ends with "...". Without those dots it is the start of the input. */
static bool starts_input(const char *parsed, const char *input)
{
    size_t n = strlen(parsed);
    if (n >= 3 && !strcmp(parsed + n - 3, "...")) n -= 3;
    return strncmp(parsed, input, n) == 0;
}

/* samples/notify-records.txt: records the Android app (Kotlin Encoder) must produce; the device must accept every one.
 * Columns: id, flags, app, title, text (as Android gave them), record in hex. The parsed strings are the start of the inputs. */
static void golden(void)
{
    FILE *f = fopen("samples/notify-records.txt", "r");
    char line[1024];
    int n = 0;
    assert(f);
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        char *col[6];
        char *p = line;
        for (int i = 0; i < 6; i++) { col[i] = p; p = strchr(p, i < 5 ? '\t' : '\n'); assert(p); *p++ = 0; }
        uint8_t rec[256];
        size_t len = strlen(col[5]) / 2;
        assert(len <= sizeof rec);
        for (size_t i = 0; i < len; i++) { unsigned v; assert(sscanf(col[5] + 2 * i, "%2x", &v) == 1); rec[i] = (uint8_t)v; }
        ov_wire_msg_t m;
        if (!ov_notify_wire_parse(rec, len, &m)) { printf("FAIL: golden case %s rejected\n", col[0]); assert(0); }
        assert(m.op == OV_WIRE_OP_ADD && m.n.id == (uint32_t)strtoul(col[0], NULL, 10) && m.n.flags == (uint8_t)atoi(col[1]));
        assert(starts_input(m.n.title, col[3]) && starts_input(m.n.text, col[4]));
        n++;
    }
    fclose(f);
    assert(n >= 7);
}

static void fuzz(void)
{
    uint8_t b[OV_WIRE_MAX_RECORD + 8]; ov_wire_msg_t m;
    srand(12345);
    for (int it = 0; it < 200000; it++) {
        size_t n = (size_t)(rand() % (int)sizeof b);
        for (size_t i = 0; i < n; i++) b[i] = (uint8_t)rand();
        if (n > 2 && (it & 1)) { b[0] = 1; b[1] = (uint8_t)(1 + rand() % 3); }
        if (ov_notify_wire_parse(b, n, &m) && m.op == 1) { assert(strlen(m.n.title) < sizeof m.n.title && strlen(m.n.text) < sizeof m.n.text); }
    }
}

int main(void)
{
    ok_cases(); bad_cases(); limits(); apply_cases(); golden(); fuzz();
    puts("notify wire: ok");
    return 0;
}
