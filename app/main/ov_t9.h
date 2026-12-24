/* openvelo: multi-tap (T9 style) text entry, the logic of the on-screen keyboard. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "l10n.h"

#define OV_T9_MAX 64        /* longest text: a Wi-Fi password */
#define OV_T9_WAIT_MS 1000  /* a second tap on the same key within this time changes the last character */

enum { OV_T9_ABC_FIRST, OV_T9_LOWER, OV_T9_UPPER, OV_T9_DIGITS, OV_T9_MODES };

typedef struct {
    char text[OV_T9_MAX + 1];  /* UTF-8 */
    size_t max;                /* bytes, without the terminator */
    bool ascii;                /* no accented letters (Wi-Fi name and password) */
    uint8_t lang;              /* language_t: which accented letters */
    uint8_t mode;
    int8_t key;                /* key still cycling, -1 = none */
    uint8_t pos;
    uint32_t at;
} ov_t9_t;

void ov_t9_init(ov_t9_t *t, const char *text, size_t max, bool ascii, language_t lang, uint8_t mode);
void ov_t9_key(ov_t9_t *t, int key, uint32_t now_ms);   /* a tap on 0..9 */
void ov_t9_digit(ov_t9_t *t, int key);                  /* a long press: the digit itself */
void ov_t9_back(ov_t9_t *t);
void ov_t9_next_mode(ov_t9_t *t);
void ov_t9_commit(ov_t9_t *t);                          /* the last character is final */
bool ov_t9_pending(const ov_t9_t *t, uint32_t now_ms);
int  ov_t9_length(const ov_t9_t *t);                    /* characters, not bytes */
