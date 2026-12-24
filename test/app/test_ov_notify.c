/* Host test of app/main/ov_notify.c. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ov_notify.h"

static void eq(const char *in, size_t chars, const char *want)
{
    char out[64];
    size_t n = ov_notify_clean(out, sizeof out, in, chars);
    if (strcmp(out, want) || n != strlen(want)) { printf("FAIL: \"%s\" -> \"%s\" (want \"%s\")\n", in, out, want); assert(0); }
}

static void clean_cases(void)
{
    eq("Ciao mondo", 40, "Ciao mondo");
    eq("  a \t b\n\nc  ", 40, "a b c");                         /* blanks collapse, ends trimmed */
    eq("Ada \xE2\x9D\xA4\xEF\xB8\x8F", 40, "Ada");              /* heart + variation selector: dropped, no trailing blank */
    eq("\xE2\x80\x8EMario", 40, "Mario");                      /* left-to-right mark */
    eq("Buon viaggio a tutti\xF0\x9F\x99\x88", 40, "Buon viaggio a tutti");   /* emoji outside the BMP */
    eq("l\xE2\x80\x99""ora \xE2\x80\x9Cx\xE2\x80\x9D", 40, "l'ora \"x\"");
    eq("a \xE2\x80\x93 b \xE2\x80\x94 c", 40, "a - b - c");
    eq("fine\xE2\x80\xA6", 40, "fine...");
    eq("10 \xE2\x82\xAC", 40, "10 EUR");
    eq("\xC3\xA8 pi\xC3\xB9 \xC3\xA0", 40, "\xC3\xA8 pi\xC3\xB9 \xC3\xA0");   /* Latin-1 stays */
    eq("P\xC5\x99\xC3\xADjezd \xC5\xBDi\xC5\xBEkov", 40, "P\xC5\x99\xC3\xADjezd \xC5\xBDi\xC5\xBEkov");   /* Czech stays */
    eq("\xC5\x81" "a", 40, "a");                                /* a letter next to them that the fonts lack */
    eq("\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82", 40, "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82");   /* Cyrillic stays */
    eq("\xE4\xBD\xA0\xE5\xA5\xBD ok", 40, "ok");                 /* CJK dropped */
    eq("a\x01\x1B[0mb", 40, "a[0mb");                            /* control bytes dropped */
    eq("a\xFF\xFE" "b", 40, "ab");                               /* invalid bytes */
    eq("a\xC0\x80" "b", 40, "ab");                               /* overlong NUL */
    eq("a\xED\xA0\x80" "b", 40, "ab");                           /* surrogate */
    eq("a\xE2\x82", 40, "a");                                    /* truncated sequence at the end */
    eq("", 40, "");
    eq("\xF0\x9F\x99\x88", 40, "");
    eq("a\xC2\xA0\xC2\xA0" "b", 40, "a b");                      /* no-break spaces */
}

static void cut_cases(void)
{
    char out[16];
    ov_notify_clean(out, sizeof out, "0123456789abcdefghij", 40);   /* bytes: cap 16 -> 12 + "..." */
    assert(!strcmp(out, "0123456789ab..."));
    ov_notify_clean(out, sizeof out, "0123456789", 8);              /* characters: 8 -> 5 + "..." */
    assert(!strcmp(out, "01234..."));
    ov_notify_clean(out, sizeof out, "0123456789", 10);             /* exact fit: not cut */
    assert(!strcmp(out, "0123456789"));
    /* never cut inside a character: 2-byte letters, cap 16 -> at most 12 bytes then "..." */
    ov_notify_clean(out, sizeof out, "\xC3\xA8\xC3\xA8\xC3\xA8\xC3\xA8\xC3\xA8\xC3\xA8\xC3\xA8\xC3\xA8", 40);
    assert(!strcmp(out, "\xC3\xA8\xC3\xA8\xC3\xA8\xC3\xA8\xC3\xA8\xC3\xA8..."));
    ov_notify_clean(out, sizeof out, "ab cd ef gh ij kl mn", 40);   /* no blank before "..." */
    assert(!strcmp(out, "ab cd ef gh..."));
    char tiny[4];
    assert(ov_notify_clean(tiny, sizeof tiny, "abcdef", 40) <= 3 && strlen(tiny) <= 3);
    char one[1] = { 'x' };
    assert(ov_notify_clean(one, 1, "abc", 40) == 0 && one[0] == 0);
    assert(ov_notify_clean(NULL, 5, "abc", 5) == 0);
    char big[2000], o2[ OV_NOTIFY_TEXT_MAX ];
    memset(big, 'a', sizeof big - 1); big[sizeof big - 1] = 0;      /* input far longer than the work buffer */
    ov_notify_clean(o2, sizeof o2, big, OV_NOTIFY_TEXT_CH);
    assert(strlen(o2) == OV_NOTIFY_TEXT_CH && !strcmp(o2 + 97, "..."));
}

static void ancs_cases(void)
{
    ov_notify_t n;
    assert(ov_notify_make(&n, 7, "com.apple.MobileSMS", "Ada \xE2\x9D\xA4\xEF\xB8\x8F", "ciao") && n.id == 7);
    assert(!strcmp(n.app, "com.apple.MobileSMS") && !strcmp(n.title, "Ada") && !strcmp(n.text, "ciao"));
    assert(!ov_notify_make(&n, 8, "x", "\xF0\x9F\x99\x88", NULL));     /* nothing readable: not shown */
    assert(ov_notify_make(&n, 9, NULL, NULL, "solo testo") && !n.title[0]);
    char t[200];
    memset(t, 'b', 150); t[150] = 0;
    assert(ov_notify_make(&n, 10, "a", t, t));
    assert(strlen(n.title) == OV_NOTIFY_TITLE_CH && strlen(n.text) == OV_NOTIFY_TEXT_CH);
}

static ov_notify_t mk(uint32_t id)
{
    ov_notify_t n;
    ov_notify_make(&n, id, "app", "t", "x");
    return n;
}

static void queue_cases(void)
{
    ov_notify_t n;
    ov_notify_clear();
    assert(!ov_notify_pop(&n) && ov_notify_count() == 0);
    for (uint32_t i = 1; i <= 3; i++) { n = mk(i); ov_notify_push(&n); }
    assert(ov_notify_count() == 3);
    assert(ov_notify_pop(&n) && n.id == 1);
    for (uint32_t i = 4; i <= 8; i++) { n = mk(i); ov_notify_push(&n); }   /* 2,3 + 4..8: capacity 4 keeps 5..8 */
    assert(ov_notify_count() == OV_NOTIFY_QUEUE);
    for (uint32_t want = 5; want <= 8; want++) assert(ov_notify_pop(&n) && n.id == want);
    assert(!ov_notify_pop(&n));
    n = mk(20); ov_notify_push(&n); ov_notify_push(&n);
    ov_notify_clear();
    assert(ov_notify_count() == 0 && !ov_notify_pop(NULL));
    /* a name that comes late: only to the entries of that app, wherever they are in the ring */
    n = mk(30); ov_notify_push(&n);
    n = mk(31); snprintf(n.app, sizeof n.app, "app2"); ov_notify_push(&n);
    n = mk(32); ov_notify_push(&n);
    ov_notify_set_name("app", "Calendario");
    ov_notify_set_name("none", "x");
    assert(ov_notify_pop(&n) && n.id == 30 && !strcmp(n.name, "Calendario") && !strcmp(n.app, "app"));
    assert(ov_notify_pop(&n) && n.id == 31 && !n.name[0]);
    assert(ov_notify_pop(&n) && n.id == 32 && !strcmp(n.name, "Calendario"));
    ov_notify_set_name("app", "x"); assert(ov_notify_count() == 0);
    ov_notify_push(NULL);
    assert(ov_notify_count() == 0);
}

int main(void)
{
    clean_cases();
    cut_cases();
    ancs_cases();
    queue_cases();
    puts("PASS: ov_notify (text clean, cut, ANCS fields, queue)");
    return 0;
}
