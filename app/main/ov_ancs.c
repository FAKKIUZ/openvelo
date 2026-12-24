/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ov_ancs.h"
#include <string.h>

#define CMD_NOTIF  0   /* Get Notification Attributes */
#define ATTR_APP   0
#define ATTR_TITLE 1
#define ATTR_MSG   3
#define HEAD       5   /* command, uid */

static void put_uid(uint8_t *p, uint32_t uid)
{
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(uid >> (8 * i));
}

static void rx_wipe(ov_ancs_t *a)
{
    memset(a->rx, 0, sizeof a->rx);
    a->rx_len = 0;
}

static void drop(ov_ancs_t *a)
{
    a->busy = false;
    rx_wipe(a);
}

void ov_ancs_reset(ov_ancs_t *a)
{
    uint32_t tag = a->tag;
    memset(a, 0, sizeof *a);
    a->tag = tag;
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

size_t ov_ancs_next(ov_ancs_t *a, uint8_t cmd[OV_ANCS_CMD_MAX])
{
    if (a->busy || !a->count) return 0;
    a->uid = a->wait[a->head];
    a->head = (a->head + 1) % OV_ANCS_QUEUE;
    a->count--;
    a->busy = true;
    a->written = a->answered = false;
    a->tag++;
    rx_wipe(a);
    size_t n = 0;
    cmd[n++] = CMD_NOTIF;
    put_uid(cmd + n, a->uid);
    n += 4;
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

/* False: more bytes are needed. */
static bool parse(const ov_ancs_t *a, ov_ancs_msg_t *out)
{
    memset(out, 0, sizeof *out);
    if (a->rx_len < HEAD) return false;
    const uint8_t *p = a->rx + HEAD, *end = a->rx + a->rx_len;
    for (int i = 0; i < 3; i++) {
        if (end - p < 3) return false;
        uint8_t id = p[0];
        size_t len = (size_t)(p[1] | (p[2] << 8));
        p += 3;
        if ((size_t)(end - p) < len) return false;
        char *dst = id == ATTR_APP ? out->app : id == ATTR_TITLE ? out->title : id == ATTR_MSG ? out->msg : NULL;
        size_t cap = id == ATTR_APP ? sizeof out->app : id == ATTR_TITLE ? sizeof out->title : sizeof out->msg;
        if (dst) {
            size_t m = len < cap - 1 ? len : cap - 1;
            memcpy(dst, p, m);
            dst[m] = 0;
        }
        p += len;
    }
    out->uid = a->uid;
    return true;
}

bool ov_ancs_data(ov_ancs_t *a, const uint8_t *p, size_t len, ov_ancs_msg_t *out)
{
    if (!a->busy || a->answered) return false;
    if (len > sizeof a->rx - a->rx_len) {   /* longer than anything we asked for */
        drop(a);
        return false;
    }
    memcpy(a->rx + a->rx_len, p, len);
    a->rx_len = (uint16_t)(a->rx_len + len);
    uint8_t head[HEAD] = { CMD_NOTIF };
    put_uid(head + 1, a->uid);
    if (memcmp(a->rx, head, a->rx_len < HEAD ? a->rx_len : HEAD)) {   /* the rest of a request we gave up on */
        rx_wipe(a);
        return false;
    }
    if (!parse(a, out)) {
        memset(out, 0, sizeof *out);
        return false;
    }
    a->answered = true;
    if (a->written) drop(a);
    else rx_wipe(a);
    return true;
}
