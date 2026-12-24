/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ov_ancs.h"
#include <string.h>

#define CMD_NOTIF  0   /* Get Notification Attributes */
#define CMD_APP    1   /* Get App Attributes */
#define ATTR_APP   0
#define ATTR_TITLE 1
#define ATTR_MSG   3
#define ATTR_NAME  0   /* Display Name, of an app */

enum { N_FREE, N_WANTED, N_KNOWN, N_NONE };   /* N_NONE: the phone did not say it, not asked again */

/* What the command and its answer start with. Returns the length. */
static size_t put_head(const ov_ancs_t *a, uint8_t *p)
{
    if (a->asking) {
        size_t n = strlen(a->asking->id) + 1;
        p[0] = CMD_APP;
        memcpy(p + 1, a->asking->id, n);
        return n + 1;
    }
    p[0] = CMD_NOTIF;
    for (int i = 0; i < 4; i++) p[1 + i] = (uint8_t)(a->uid >> (8 * i));
    return 5;
}

static void rx_wipe(ov_ancs_t *a)
{
    memset(a->rx, 0, sizeof a->rx);
    a->rx_len = 0;
}

static void drop(ov_ancs_t *a)
{
    if (a->asking && a->asking->state == N_WANTED) a->asking->state = N_NONE;
    a->asking = NULL;
    a->busy = false;
    rx_wipe(a);
}

void ov_ancs_reset(ov_ancs_t *a)
{
    uint32_t tag = a->tag;
    ov_ancs_name_t *names = a->names;
    memset(a, 0, sizeof *a);
    a->tag = tag;
    a->names = names;
    if (names) memset(names, 0, OV_ANCS_NAMES * sizeof *names);
}

void ov_ancs_add(ov_ancs_t *a, uint32_t uid)
{
    for (unsigned i = 0; i < a->count; i++)
        if (a->wait[(a->head + i) % OV_ANCS_QUEUE] == uid) return;
    if (a->count == OV_ANCS_QUEUE) {
        a->head = (a->head + 1) % OV_ANCS_QUEUE;
        a->count--;
    }
    a->wait[(a->head + a->count) % OV_ANCS_QUEUE] = uid;
    a->count++;
}

/* The oldest name still to ask that fits in `max` */
static ov_ancs_name_t *name_wanted(ov_ancs_t *a, size_t max)
{
    for (unsigned i = 0; a->names && i < OV_ANCS_NAMES; i++) {
        ov_ancs_name_t *n = &a->names[(a->oldest + i) % OV_ANCS_NAMES];
        if (n->state == N_WANTED && strlen(n->id) + 3 <= max) return n;
    }
    return NULL;
}

size_t ov_ancs_next(ov_ancs_t *a, uint8_t cmd[OV_ANCS_CMD_MAX], size_t max)
{
    if (a->busy) return 0;
    if (a->count) {
        a->uid = a->wait[a->head];
        a->head = (a->head + 1) % OV_ANCS_QUEUE;
        a->count--;
    } else if (!(a->asking = name_wanted(a, max))) return 0;
    a->busy = true;
    a->written = a->answered = false;
    a->tag++;
    rx_wipe(a);
    size_t n = put_head(a, cmd);
    if (a->asking) {
        cmd[n++] = ATTR_NAME;
        return n;
    }
    cmd[n++] = ATTR_APP;
    cmd[n++] = ATTR_TITLE;
    cmd[n++] = OV_ANCS_MAX_TITLE & 0xff;
    cmd[n++] = OV_ANCS_MAX_TITLE >> 8;
    cmd[n++] = ATTR_MSG;
    cmd[n++] = OV_ANCS_MAX_MSG & 0xff;
    cmd[n++] = OV_ANCS_MAX_MSG >> 8;
    return n;
}

void ov_ancs_written(ov_ancs_t *a, uint32_t tag, bool ok)
{
    if (!a->busy || tag != a->tag) return;
    a->written = true;
    if (!ok || a->answered) drop(a);
}

void ov_ancs_timeout(ov_ancs_t *a)
{
    if (a->busy) drop(a);
}

/* The place of this app, a new one if it is not there yet. NULL: no names, or an id we cannot send back whole. */
static ov_ancs_name_t *name_of(ov_ancs_t *a, const char *id, size_t len)
{
    if (!a->names || !len || len >= OV_ANCS_ID_MAX || strlen(id) != len) return NULL;
    for (int i = 0; i < OV_ANCS_NAMES; i++)
        if (a->names[i].state != N_FREE && !strcmp(a->names[i].id, id)) return &a->names[i];
    ov_ancs_name_t *n = &a->names[a->oldest];
    a->oldest = (a->oldest + 1) % OV_ANCS_NAMES;
    memset(n, 0, sizeof *n);
    n->state = N_WANTED;
    memcpy(n->id, id, len + 1);
    return n;
}

/* One attribute; NULL: more bytes are needed. */
static const uint8_t *attr(const uint8_t *p, const uint8_t *end, uint8_t *id, size_t *len)
{
    if (end - p < 3) return NULL;
    *id = p[0];
    *len = (size_t)(p[1] | (p[2] << 8));
    return (size_t)(end - p - 3) < *len ? NULL : p + 3;
}

static void copy(char *dst, size_t cap, const uint8_t *p, size_t len)
{
    size_t m = len < cap - 1 ? len : cap - 1;
    memcpy(dst, p, m);
    dst[m] = 0;
}

/* OV_ANCS_NONE: more bytes are needed. `head` bytes come before the attributes. */
static ov_ancs_got_t parse(ov_ancs_t *a, size_t head, ov_ancs_msg_t *out)
{
    if (a->rx_len < head) return OV_ANCS_NONE;
    const uint8_t *p = a->rx + head, *end = a->rx + a->rx_len;
    uint8_t id;
    size_t len, app_len = 0;
    if (a->asking) {
        if (!(p = attr(p, end, &id, &len))) return OV_ANCS_NONE;
        copy(a->asking->name, sizeof a->asking->name, p, id == ATTR_NAME ? len : 0);
        a->asking->state = a->asking->name[0] ? N_KNOWN : N_NONE;
        memcpy(out->app, a->asking->id, sizeof out->app);
        memcpy(out->name, a->asking->name, sizeof out->name);
        return OV_ANCS_NAME;
    }
    for (int i = 0; i < 3; i++) {
        if (!(p = attr(p, end, &id, &len))) return OV_ANCS_NONE;
        if (id == ATTR_APP) { copy(out->app, sizeof out->app, p, len); app_len = len; }
        else if (id == ATTR_TITLE) copy(out->title, sizeof out->title, p, len);
        else if (id == ATTR_MSG) copy(out->msg, sizeof out->msg, p, len);
        p += len;
    }
    out->uid = a->uid;
    const ov_ancs_name_t *n = name_of(a, out->app, app_len);
    if (n) memcpy(out->name, n->name, sizeof out->name);
    return OV_ANCS_NOTIF;
}

ov_ancs_got_t ov_ancs_data(ov_ancs_t *a, const uint8_t *p, size_t len, ov_ancs_msg_t *out)
{
    if (!a->busy || a->answered) return OV_ANCS_NONE;
    if (len > sizeof a->rx - a->rx_len) {   /* longer than anything we asked for */
        drop(a);
        return OV_ANCS_NONE;
    }
    memcpy(a->rx + a->rx_len, p, len);
    a->rx_len = (uint16_t)(a->rx_len + len);
    uint8_t head[OV_ANCS_CMD_MAX];
    size_t n = put_head(a, head);
    if (memcmp(a->rx, head, a->rx_len < n ? a->rx_len : n)) {   /* the rest of a request we gave up on */
        rx_wipe(a);
        return OV_ANCS_NONE;
    }
    memset(out, 0, sizeof *out);
    ov_ancs_got_t got = parse(a, n, out);
    if (got == OV_ANCS_NONE) {
        memset(out, 0, sizeof *out);
        return got;
    }
    a->answered = true;
    if (a->written) drop(a);
    else rx_wipe(a);
    return got == OV_ANCS_NAME && !out->name[0] ? OV_ANCS_NONE : got;
}
