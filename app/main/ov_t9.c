/* openvelo: see ov_t9.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <string.h>
#include "ov_t9.h"
#include "ov_czech.h"

/* the letters come first, then the digit, then the accented letters of the language (left out when ascii) */
static const char *const k_keys[10] = {
    " 0", ".,?!1'-_@#&()/:;+*=%$\"<>[]{}\\|^~`", "abc2", "def3", "ghi4", "jkl5", "mno6", "pqrs7", "tuv8", "wxyz9",
};
#define ITALIAN { [2] = "\xC3\xA0", [3] = "\xC3\xA8\xC3\xA9", [4] = "\xC3\xAC", [6] = "\xC3\xB2", [8] = "\xC3\xB9" }
static const char *const k_accents[LANG_COUNT][10] = {
    [LANG_EN] = ITALIAN, [LANG_RU] = ITALIAN, [LANG_IT] = ITALIAN,
    /* á é í ñó úü */
    [LANG_ES] = { [2] = "\xC3\xA1", [3] = "\xC3\xA9", [4] = "\xC3\xAD", [6] = "\xC3\xB1\xC3\xB3", [8] = "\xC3\xBA\xC3\xBC" },
    /* àâç éèêë îï ô ùûü */
    [LANG_FR] = { [2] = "\xC3\xA0\xC3\xA2\xC3\xA7", [3] = "\xC3\xA9\xC3\xA8\xC3\xAA\xC3\xAB", [4] = "\xC3\xAE\xC3\xAF", [6] = "\xC3\xB4", [8] = "\xC3\xB9\xC3\xBB\xC3\xBC" },
    /* ä ö ß ü */
    [LANG_DE] = { [2] = "\xC3\xA4", [6] = "\xC3\xB6", [7] = "\xC3\x9F", [8] = "\xC3\xBC" },
    /* áč ďéě í ňó řš ťúů ýž */
    [LANG_CS] = { [2] = "\xC3\xA1\xC4\x8D", [3] = "\xC4\x8F\xC3\xA9\xC4\x9B", [4] = "\xC3\xAD", [6] = "\xC5\x88\xC3\xB3", [7] = "\xC5\x99\xC5\xA1", [8] = "\xC5\xA5\xC3\xBA\xC5\xAF", [9] = "\xC3\xBD\xC5\xBE" },
};

static size_t char_len(const char *p) { return (unsigned char)p[0] >= 0xC0 ? 2 : 1; }

/* the start of the last character of the text */
static size_t last_at(const char *s)
{
    size_t n = strlen(s);
    while (n && ((unsigned char)s[--n] & 0xC0) == 0x80) {}
    return n;
}

static const char *accents(const ov_t9_t *t, int key)
{
    const char *p = t->ascii || t->lang >= LANG_COUNT ? NULL : k_accents[t->lang][key];
    return p ? p : "";
}

static int choices(const ov_t9_t *t, int key)
{
    int n = (int)strlen(k_keys[key]);
    for (const char *p = accents(t, key); *p; p += char_len(p)) n++;
    return n;
}

/* the capital of a letter of k_accents; \xC3\x9F (sharp s) has none */
static void capital(char *c)
{
    uint32_t cp = (uint32_t)((unsigned char)c[0] & 0x1F) << 6 | ((unsigned char)c[1] & 0x3F);
    if (ov_czech(cp)) cp--;
    else if (cp >= 0xE0 && cp <= 0xFE) cp -= 0x20;
    c[0] = (char)(0xC0 | cp >> 6);
    c[1] = (char)(0x80 | (cp & 0x3F));
}

/* writes choice `pos` of `key` at byte `at`, cased for the mode; false when it does not fit */
static bool put(ov_t9_t *t, size_t at, int key, int pos)
{
    int plain = (int)strlen(k_keys[key]);
    const char *p = pos < plain ? k_keys[key] + pos : accents(t, key);
    for (int i = plain; i < pos; i++) p += char_len(p);
    size_t l = char_len(p);
    if (at + l > t->max) return false;
    bool first = at == 0 || t->text[at - 1] == ' ';
    bool up = t->mode == OV_T9_UPPER || (t->mode == OV_T9_ABC_FIRST && first);
    memcpy(t->text + at, p, l);
    if (up && l == 1 && *p >= 'a' && *p <= 'z') t->text[at] = (char)(*p - 32);
    if (up && l == 2) capital(t->text + at);
    t->text[at + l] = 0;
    return true;
}

void ov_t9_init(ov_t9_t *t, const char *text, size_t max, bool ascii, language_t lang, uint8_t mode)
{
    memset(t, 0, sizeof *t);
    t->max = max > OV_T9_MAX ? OV_T9_MAX : max;
    t->ascii = ascii;
    t->lang = (uint8_t)lang;
    t->mode = mode < OV_T9_MODES ? mode : OV_T9_ABC_FIRST;
    t->key = -1;
    if (text) strncpy(t->text, text, t->max);
}

void ov_t9_commit(ov_t9_t *t) { t->key = -1; }

bool ov_t9_pending(const ov_t9_t *t, uint32_t now_ms) { return t->key >= 0 && now_ms - t->at < OV_T9_WAIT_MS; }

void ov_t9_digit(ov_t9_t *t, int key)
{
    if (key < 0 || key > 9) return;
    t->key = -1;
    size_t n = strlen(t->text);
    if (n + 1 > t->max) return;
    t->text[n] = (char)('0' + key);
    t->text[n + 1] = 0;
}

void ov_t9_key(ov_t9_t *t, int key, uint32_t now_ms)
{
    if (key < 0 || key > 9) return;
    if (t->mode == OV_T9_DIGITS) { ov_t9_digit(t, key); return; }
    if (t->key == key && ov_t9_pending(t, now_ms)) {
        int n = choices(t, key), pos = (t->pos + 1) % n;
        size_t at = last_at(t->text);
        char old[3] = "";
        strncpy(old, t->text + at, 2);
        if (put(t, at, key, pos)) t->pos = (uint8_t)pos;
        else { strcpy(t->text + at, old); t->pos = 0; put(t, at, key, 0); }   /* no room for an accent */
    } else {
        t->key = -1;
        if (!put(t, strlen(t->text), key, 0)) return;
        t->key = (int8_t)key;
        t->pos = 0;
    }
    t->at = now_ms;
}

void ov_t9_back(ov_t9_t *t)
{
    t->key = -1;
    t->text[last_at(t->text)] = 0;
}

void ov_t9_next_mode(ov_t9_t *t)
{
    t->key = -1;
    t->mode = (uint8_t)((t->mode + 1) % OV_T9_MODES);
}

int ov_t9_length(const ov_t9_t *t)
{
    int n = 0;
    for (const char *p = t->text; *p; p++) n += ((unsigned char)*p & 0xC0) != 0x80;
    return n;
}
