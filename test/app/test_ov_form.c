/* Host test of app/main/ov_form.c. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ov_form.h"

static const char *get(const char *body, const char *key, size_t size, bool *found)
{
    static char out[64];
    memset(out, 'x', sizeof out);
    *found = ov_form_get(body, key, out, size);
    return out;
}

static bool whole(const char *body, const char *key, size_t size, const char *want)
{
    char out[80];
    memset(out, 'x', sizeof out);
    bool ok = ov_form_whole(body, key, out, size);
    assert(!strcmp(out, ok ? want : ""));
    return ok;
}

/* a password that arrives as it was typed, or not at all */
static void whole_cases(void)
{
    assert(whole("ssid=Casa&pass=a%20b%2Bc%26d%3De", "pass", 65, "a b+c&d=e"));
    assert(whole("pass=+casa%20mia+", "pass", 65, " casa mia "));                    /* spaces at the ends */
    assert(whole("pass=10%E2%82%AC%C5%81%F0%9F%9A%B2", "pass", 65, "10€Ł🚲"));        /* what the fonts lack */
    assert(whole("pass=", "pass", 65, "") && whole("ssid=a", "pass", 65, "") && whole("", "pass", 65, ""));
    assert(!whole("pass=a%00bcdefgh", "pass", 65, "") && !whole("pass=a%0Ab", "pass", 65, "") && !whole("pass=a%7Fb", "pass", 65, ""));
    assert(!whole("pass=%C2%85", "pass", 65, ""));                                   /* a control character in two bytes */
    assert(!whole("pass=abc%C3", "pass", 65, "") && !whole("pass=%E2%82&x=1", "pass", 65, "") && !whole("pass=%C3a", "pass", 65, "") && !whole("pass=%A9", "pass", 65, ""));
    char body[256] = "pass=", text[200];
    for (int n = 60; n < 190; n++) {                                                 /* never cut */
        memset(text, 'p', sizeof text);
        text[n] = 0;
        strcpy(body + 5, text);
        assert(whole(body, "pass", 65, text) == (n <= 64));
    }
    assert(whole("ssid=%C3%A8%C3%A8", "ssid", 5, "èè") && !whole("ssid=%C3%A8%C3%A8a", "ssid", 5, ""));   /* bytes, not letters */
}

int main(void)
{
    bool f;
    assert(strcmp(get("name=Mario+Rossi&b0=Gravel", "name", 32, &f), "Mario Rossi") == 0 && f);
    assert(strcmp(get("name=Mario+Rossi&b0=Gravel", "b0", 32, &f), "Gravel") == 0 && f);
    assert(strcmp(get("name=a&b0=Gravel", "b1", 32, &f), "") == 0 && !f);
    assert(strcmp(get("xname=a&name=b", "name", 32, &f), "b") == 0 && f);          /* key must match whole */
    assert(strcmp(get("name=Ren%C3%A9", "name", 32, &f), "Ren\xC3\xA9") == 0 && f); /* Latin-1 letter kept */
    assert(strcmp(get("name=Ji%C5%99%C3%AD+%C4%8Capek", "name", 32, &f), "Jiří Čapek") == 0 && f);        /* Czech too */
    assert(strcmp(get("name=%C5%81ukasz%C4", "name", 32, &f), "ukasz") == 0 && f);                       /* not in the font, broken */
    assert(strcmp(get("name=%E4%B8%AD%20a", "name", 32, &f), "a") == 0 && f);        /* other scripts dropped */
    assert(strcmp(get("name=a%00b%0Ac", "name", 32, &f), "abc") == 0 && f);          /* controls dropped */
    assert(strcmp(get("name=%C3", "name", 32, &f), "") == 0 && !f);                   /* broken UTF-8 */
    assert(strcmp(get("name=++a+b++", "name", 32, &f), "a b") == 0 && f);            /* trimmed */
    assert(strcmp(get("name=%20%20", "name", 32, &f), "") == 0 && !f);
    assert(strcmp(get("name=abcdef", "name", 4, &f), "abc") == 0 && f);              /* cut to size */
    assert(strcmp(get("name=ab%C3%A8", "name", 4, &f), "ab") == 0 && f);             /* never half a character */
    assert(strcmp(get("name=", "name", 32, &f), "") == 0 && !f);
    assert(strcmp(get("", "name", 32, &f), "") == 0 && !f);
    assert(strcmp(get("name=a%zz", "name", 32, &f), "a%zz") == 0 && f);
    whole_cases();
    puts("ok ov_form");
    return 0;
}
