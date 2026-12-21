/* openvelo: Android notification record parser. SPDX-License-Identifier: GPL-3.0-or-later */
#include <string.h>
#include "ov_notify_wire.h"

#define HDR         7       /* ver, op, id (4), flags */
#define APP_BYTES   24
#define TITLE_BYTES 120
#define TEXT_BYTES  150

/* Reads a length-prefixed string at *pos into a NUL-terminated scratch. False on overrun or n > max. */
static bool read_str(const uint8_t *buf, size_t len, size_t *pos, size_t max, char *dst)
{
    if (*pos >= len) return false;
    size_t n = buf[(*pos)++];
    if (n > max || n > len - *pos) return false;
    memcpy(dst, buf + *pos, n);
    dst[n] = 0;
    *pos += n;
    return true;
}

bool ov_notify_wire_parse(const uint8_t *buf, size_t len, ov_wire_msg_t *out)
{
    char app[APP_BYTES + 1], title[TITLE_BYTES + 1], text[TEXT_BYTES + 1];
    bool ok = false;
    memset(out, 0, sizeof *out);
    if (!buf || len < HDR || len > OV_WIRE_MAX_RECORD || buf[0] != OV_WIRE_VER) return false;
    uint8_t op = buf[1];
    uint32_t id = (uint32_t)buf[2] | (uint32_t)buf[3] << 8 | (uint32_t)buf[4] << 16 | (uint32_t)buf[5] << 24;
    uint8_t flags = buf[6] & (OV_NOTIFY_F_CALL | OV_NOTIFY_F_SILENT);
    size_t pos = HDR;
    if (op == OV_WIRE_OP_REMOVE || op == OV_WIRE_OP_CLEAR) {
        if (len != HDR) return false;
        out->op = op;
        out->n.id = id;
        return true;
    }
    if (op != OV_WIRE_OP_ADD) return false;
    if (read_str(buf, len, &pos, APP_BYTES, app) && read_str(buf, len, &pos, TITLE_BYTES, title) &&
        read_str(buf, len, &pos, TEXT_BYTES, text) && pos == len &&
        ov_notify_make(&out->n, id, app, title, text)) {
        out->op = op;
        out->n.flags = flags;
        ok = true;
    }
    memset(app, 0, sizeof app); memset(title, 0, sizeof title); memset(text, 0, sizeof text);
    if (!ok) memset(out, 0, sizeof *out);
    return ok;
}

bool ov_notify_wire_apply(const uint8_t *buf, size_t len)
{
    ov_wire_msg_t m;
    if (!ov_notify_wire_parse(buf, len, &m)) return false;
    if (m.op == OV_WIRE_OP_ADD) { ov_notify_remove(m.n.id); ov_notify_push(&m.n); }
    else if (m.op == OV_WIRE_OP_REMOVE) ov_notify_remove(m.n.id);
    else ov_notify_clear();
    memset(&m, 0, sizeof m);
    return true;
}

void ov_notify_wire_caps(uint8_t out[4])
{
    out[0] = OV_WIRE_VER;
    out[1] = OV_NOTIFY_TITLE_CH;
    out[2] = OV_NOTIFY_TEXT_CH;
    out[3] = OV_WIRE_MAX_RECORD;
}
