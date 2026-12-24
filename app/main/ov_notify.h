/* openvelo: phone notifications, the part that does not depend on the radio (docs/NOTIFICHE.md, F1).
 * Cleans the text for the screen fonts and keeps a small queue in RAM. Nothing here writes a file: the text of a
 * notification is never stored. Not thread-safe: the caller serialises push/pop (BLE task, UI task).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#define OV_NOTIFY_APP_MAX   48    /* bytes, with the final NUL */
#define OV_NOTIFY_TITLE_MAX 48    /* the warning strip holds title[48] and sub[112] */
#define OV_NOTIFY_TEXT_MAX  112
#define OV_NOTIFY_TITLE_CH  40    /* characters shown */
#define OV_NOTIFY_TEXT_CH   100
#define OV_NOTIFY_QUEUE     4

typedef struct ov_notify_s {
    uint32_t id;
    char app[OV_NOTIFY_APP_MAX];     /* iPhone: the id of the app; Android: its name */
    char name[OV_NOTIFY_APP_MAX];    /* iPhone: the name of the app, cleaned; empty: not known (yet) */
    char title[OV_NOTIFY_TITLE_MAX];
    char text[OV_NOTIFY_TEXT_MAX];
    uint8_t flags;            /* OV_NOTIFY_F_*; 0 for ANCS */
} ov_notify_t;

#define OV_NOTIFY_F_CALL   0x01
#define OV_NOTIFY_F_SILENT 0x02   /* no beep (Android app asks for it) */

/* Turns UTF-8 `src` into text the fonts can draw: ASCII, Latin-1, Czech and basic Cyrillic stay; typographic quotes,
 * dashes, the ellipsis and the euro sign become ASCII; emoji, invisible and direction marks, control characters and
 * invalid bytes are dropped; runs of blanks become one space; no leading or trailing space. At most `max_chars`
 * characters and `cap`-1 bytes; a longer text is cut on a character boundary and ends with "...".
 * `dst` is always NUL-terminated when cap > 0. Returns the length in bytes. */
size_t ov_notify_clean(char *dst, size_t cap, const char *src, size_t max_chars);

/* Fills `n` from the three attributes (ANCS or the Android record; NULL = missing), cleaned. False when nothing readable is left. */
bool ov_notify_make(ov_notify_t *n, uint32_t id, const char *app, const char *title, const char *text);

/* Queue of OV_NOTIFY_QUEUE entries. A full queue drops the oldest entry. */
void ov_notify_push(const ov_notify_t *n);
/* Drops the entries with this id (an updated or withdrawn notification). Returns how many. */
unsigned ov_notify_remove(uint32_t id);
/* The name of an app came after its notifications: gives it to those still in the queue. Both texts cleaned. */
void ov_notify_set_name(const char *app, const char *name);
/* Oldest first; the slot is wiped. False when empty. */
bool ov_notify_pop(ov_notify_t *out);
unsigned ov_notify_count(void);
/* Wipes every entry. */
void ov_notify_clear(void);
