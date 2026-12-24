/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/l10n.c
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (Italian); see UPSTREAM.md. */
#include "l10n.h"
#include <stdatomic.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static atomic_int s_language = LANG_EN;
typedef struct { const char *en, *text; } l10n_row_t;
#define T(en, text) { en, text },
static const l10n_row_t k_ru[] = {
#include "l10n_ru.inc"
};
static const l10n_row_t k_it[] = {   /* openvelo */
#include "l10n_it.inc"
};
static const l10n_row_t k_es[] = {   /* openvelo */
#include "l10n_es.inc"
};
static const l10n_row_t k_fr[] = {   /* openvelo */
#include "l10n_fr.inc"
};
static const l10n_row_t k_de[] = {   /* openvelo */
#include "l10n_de.inc"
};
static const l10n_row_t k_cs[] = {   /* openvelo */
#include "l10n_cs.inc"
};
#undef T

/* openvelo: one table and one name per language; English is the key */
#define ROWS(t) { t, sizeof t / sizeof t[0] }
static const struct { const l10n_row_t *rows; size_t n; } k_table[LANG_COUNT] = { [LANG_RU] = ROWS(k_ru), [LANG_IT] = ROWS(k_it), [LANG_ES] = ROWS(k_es), [LANG_FR] = ROWS(k_fr), [LANG_DE] = ROWS(k_de), [LANG_CS] = ROWS(k_cs) };
static const char *const k_name[] = { [LANG_EN] = "English", [LANG_RU] = "Русский", [LANG_IT] = "Italiano", [LANG_ES] = "Español", [LANG_FR] = "Français", [LANG_DE] = "Deutsch", [LANG_CS] = "Čeština" };
_Static_assert(sizeof k_name / sizeof k_name[0] == LANG_COUNT, "a name for every language");

void l10n_set(language_t language)
{
    atomic_store(&s_language, language < LANG_COUNT && language >= LANG_EN ? language : LANG_EN);
}

language_t l10n_current(void) { return atomic_load(&s_language); }
const char *l10n_name(language_t language) { return k_name[language < LANG_COUNT && language >= LANG_EN ? language : LANG_EN]; }

const char *tr(const char *english)
{
    language_t lang = l10n_current();
    if (!english) return english;
    for (size_t i = 0; i < k_table[lang].n; i++) {
        if (!strcmp(english, k_table[lang].rows[i].en)) return k_table[lang].rows[i].text;
    }
    return english;
}

int l10n_format(char *out, size_t size, const char *format, ...)
{
    if (!out || !size) return 0;
    va_list ap;
    va_start(ap, format);
    int n = vsnprintf(out, size, tr(format), ap);
    va_end(ap);
    if (n < 0) { out[0] = 0; return 0; }
    if ((size_t)n < size) return n;
    size_t len = size - 1;
    /* If truncation cut a multibyte character, remove its incomplete tail. */
    size_t start = len;
    while (start && ((unsigned char)out[start - 1] & 0xc0) == 0x80) start--;
    if (start) {
        start--;
        unsigned char c = out[start];
        size_t width = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 1;
        if (len - start < width) len = start;
    }
    out[len] = 0;
    return (int)len;
}
