/* openvelo: record sent by the Android app over BLE (docs/NOTIFICHE-ANDROID.md). Pure C, no ESP code: host-tested.
 * Nothing here stores or logs the text. Not thread-safe (same rule as ov_notify.h).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "ov_notify.h"

#define OV_WIRE_VER        1
#define OV_WIRE_MAX_RECORD 185
#define OV_WIRE_OP_ADD     1
#define OV_WIRE_OP_REMOVE  2
#define OV_WIRE_OP_CLEAR   3

typedef struct {
    uint8_t op;
    ov_notify_t n;      /* op ADD: filled and cleaned; REMOVE: only n.id; CLEAR: empty */
} ov_wire_msg_t;

/* Reads one record. False when it is malformed (wrong version or op, length past the end, extra bytes, strings too
 * long, header-only ADD) or when ADD leaves nothing readable after cleaning. `out` is wiped on failure. */
bool ov_notify_wire_parse(const uint8_t *buf, size_t len, ov_wire_msg_t *out);

/* Parse + act: ADD replaces any entry with the same id then pushes; REMOVE drops that id; CLEAR empties the queue.
 * True when the record was valid. */
bool ov_notify_wire_apply(const uint8_t *buf, size_t len);

/* The 4 bytes of the `caps` characteristic: ver, max title chars, max text chars, max record. */
void ov_notify_wire_caps(uint8_t out[4]);
