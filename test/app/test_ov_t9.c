/* openvelo: multi-tap text entry. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ov_t9.h"

/* writes choice `n` (1 = first) of a key in an empty text */
static const char *nth(ov_t9_t *t, language_t lang, uint8_t mode, bool ascii, int key, int n)
{
    ov_t9_init(t, "", 23, ascii, lang, mode);
    for (int i = 0; i < n; i++) ov_t9_key(t, key, (uint32_t)i * 10);
    return t->text;
}

/* what a key gives after its digit, small and capital, then its first letter again */
static void accents(language_t lang, int key, const char *small, const char *capital)
{
    ov_t9_t t;
    int plain = key == 7 || key == 9 ? 5 : 4, n = 0;
    for (; small[n * 2]; n++) {
        char s[3] = { small[n * 2], small[n * 2 + 1] }, c[3] = { capital[n * 2], capital[n * 2 + 1] };
        assert(!strcmp(nth(&t, lang, OV_T9_LOWER, false, key, plain + 1 + n), s));
        assert(!strcmp(nth(&t, lang, OV_T9_UPPER, false, key, plain + 1 + n), c));
        assert(!strcmp(nth(&t, lang, OV_T9_ABC_FIRST, false, key, plain + 1 + n), c));
        assert(ov_t9_length(&t) == 1);
        ov_t9_back(&t);
        assert(!t.text[0]);
    }
    char first[2] = { "  adgjmptw"[key], 0 };
    assert(!strcmp(nth(&t, lang, OV_T9_LOWER, false, key, plain + 1 + n), first));
    assert(!strcmp(nth(&t, lang, OV_T9_LOWER, true, key, plain + 1), first));   /* ascii: none in any language */
}

static void languages(void)
{
    static const language_t same[] = { LANG_IT, LANG_EN, LANG_RU };
    for (int i = 0; i < 3; i++) {
        accents(same[i], 2, "à", "À"); accents(same[i], 3, "èé", "ÈÉ"); accents(same[i], 4, "ì", "Ì"); accents(same[i], 5, "", "");
        accents(same[i], 6, "ò", "Ò"); accents(same[i], 7, "", ""); accents(same[i], 8, "ù", "Ù"); accents(same[i], 9, "", "");
    }
    accents(LANG_ES, 2, "á", "Á"); accents(LANG_ES, 3, "é", "É"); accents(LANG_ES, 4, "í", "Í"); accents(LANG_ES, 6, "ñó", "ÑÓ");
    accents(LANG_ES, 8, "úü", "ÚÜ");
    accents(LANG_FR, 2, "àâç", "ÀÂÇ"); accents(LANG_FR, 3, "éèêë", "ÉÈÊË"); accents(LANG_FR, 4, "îï", "ÎÏ"); accents(LANG_FR, 6, "ô", "Ô");
    accents(LANG_FR, 8, "ùûü", "ÙÛÜ");
    accents(LANG_DE, 2, "ä", "Ä"); accents(LANG_DE, 6, "ö", "Ö"); accents(LANG_DE, 7, "ß", "ß"); accents(LANG_DE, 8, "ü", "Ü");
    accents(LANG_CS, 2, "áč", "ÁČ"); accents(LANG_CS, 3, "ďéě", "ĎÉĚ"); accents(LANG_CS, 4, "í", "Í"); accents(LANG_CS, 5, "", "");
    accents(LANG_CS, 6, "ňó", "ŇÓ"); accents(LANG_CS, 7, "řš", "ŘŠ"); accents(LANG_CS, 8, "ťúů", "ŤÚŮ"); accents(LANG_CS, 9, "ýž", "ÝŽ");
    for (int l = 0; l < LANG_COUNT; l++) {   /* a new language must choose its letters */
        ov_t9_t t;
        assert(strlen(nth(&t, (language_t)l, OV_T9_LOWER, false, 8, 5)) == 2);
    }
}

int main(void)
{
    ov_t9_t t;
    ov_t9_init(&t, "", 23, false, LANG_IT, OV_T9_ABC_FIRST);
    ov_t9_key(&t, 6, 0);                                   /* M */
    ov_t9_key(&t, 2, 100);                                 /* a */
    ov_t9_key(&t, 7, 200); ov_t9_key(&t, 7, 300); ov_t9_key(&t, 7, 400);   /* r */
    assert(!strcmp(t.text, "Mar"));
    ov_t9_key(&t, 0, 500); ov_t9_key(&t, 2, 600);          /* capital again after a space */
    assert(!strcmp(t.text, "Mar A"));

    /* the same key after the wait writes a new character */
    ov_t9_init(&t, "", 23, false, LANG_IT, OV_T9_LOWER);
    ov_t9_key(&t, 2, 0); ov_t9_key(&t, 2, 5000);
    assert(!strcmp(t.text, "aa"));

    /* accented letters, in both cases, removed as one character */
    ov_t9_init(&t, "", 23, false, LANG_IT, OV_T9_UPPER);
    for (int i = 0; i < 5; i++) ov_t9_key(&t, 2, i * 10);
    assert(!strcmp(t.text, "\xC3\x80") && ov_t9_length(&t) == 1);
    ov_t9_back(&t);
    assert(!t.text[0]);
    ov_t9_back(&t);
    assert(!t.text[0]);

    /* ascii: no accents, the cycle goes back to the first letter */
    ov_t9_init(&t, "", 63, true, LANG_IT, OV_T9_LOWER);
    for (int i = 0; i < 5; i++) ov_t9_key(&t, 2, i * 10);
    assert(!strcmp(t.text, "a"));

    /* digits mode and long press */
    ov_t9_init(&t, "x", 63, true, LANG_IT, OV_T9_DIGITS);
    ov_t9_key(&t, 2, 0); ov_t9_key(&t, 2, 10);
    ov_t9_digit(&t, 7);
    assert(!strcmp(t.text, "x227"));

    /* the limit is in bytes and never cuts a character */
    ov_t9_init(&t, "ab", 3, false, LANG_IT, OV_T9_LOWER);
    for (int i = 0; i < 5; i++) ov_t9_key(&t, 2, i * 10);   /* the accent does not fit */
    assert(!strcmp(t.text, "aba"));
    ov_t9_key(&t, 3, 9000);
    assert(!strcmp(t.text, "aba"));

    languages();
    ov_t9_next_mode(&t);
    assert(t.mode == OV_T9_UPPER && !ov_t9_pending(&t, 0));
    puts("PASS: multi-tap keyboard");
    return 0;
}
