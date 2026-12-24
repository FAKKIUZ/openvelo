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
    puts("ok ov_form");
    return 0;
}
