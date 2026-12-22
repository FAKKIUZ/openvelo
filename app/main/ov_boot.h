/* openvelo: why the unit started, as the nRF says it at boot. SPDX-License-Identifier: GPL-3.0-or-later
 * No drivers here: main.c sends and draws, this decides (boot-test). */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define OV_BOOT_WAIT_MS   4000   /* from the first question: then the screen is lit without the reason */
#define OV_BOOT_AGAIN_MS  1000   /* between two power-on commands */

typedef struct { bool reason_seen; } ov_boot_t;

typedef enum {
    OV_BOOT_OTHER,    /* the answer to another command: says nothing about the start */
    OV_BOOT_REASON,   /* the reason arrived: the screen may light */
    OV_BOOT_CABLE,    /* first reason, and the cable started the unit: "In carica" */
} ov_boot_answer_t;

/* p: payload of a control frame from the nRF (group 0x02): p[2] = command id, 0 = power, p[5] = power-on reason.
 * idle: no ride is open, so "In carica" may cover the screen. */
ov_boot_answer_t ov_boot_answer(ov_boot_t *b, const uint8_t *p, bool idle);

/* Send the power-on command again? Until any answer, and after one only while the reason is still awaited. */
bool ov_boot_again(const ov_boot_t *b, bool alive, uint32_t since_asked_ms, uint32_t since_sent_ms);
