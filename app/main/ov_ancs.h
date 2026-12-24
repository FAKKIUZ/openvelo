/* openvelo: requests to the iPhone notification service (ANCS), the part that does not depend on the radio
 * (docs/NOTIFICHE.md). Pure C, no ESP code: host-tested.
 * The answers come in pieces on one channel and nothing in a piece says which request it belongs to, so there is one
 * request at a time; the others wait. A notification carries only the id of its app ("com.apple.mobilecal"): the name
 * ("Calendario", in the language of the phone) is asked once for each app, after the notifications. Nothing here logs or stores the text. Not thread-safe: one task uses it.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#define OV_ANCS_QUEUE     8     /* notifications waiting to be asked; a full queue drops the oldest */
#define OV_ANCS_MAX_TITLE 40    /* bytes asked to the phone */
#define OV_ANCS_MAX_MSG   100
#define OV_ANCS_RX_MAX    320   /* header, app id of 155 bytes, title and text */
#define OV_ANCS_ID_MAX    156   /* bytes of an app id, with the final NUL */
#define OV_ANCS_NAME_MAX  48    /* bytes of an app name, with the final NUL; a longer one is cut */
#define OV_ANCS_NAMES     16    /* apps remembered; a new one takes the place of the oldest */
#define OV_ANCS_CMD_MAX   (OV_ANCS_ID_MAX + 2)

typedef struct {
    uint8_t state;              /* 0 = free */
    char id[OV_ANCS_ID_MAX];
    char name[OV_ANCS_NAME_MAX];
} ov_ancs_name_t;

/* All zero is a valid empty state: with no `names` the names are not asked. */
typedef struct {
    uint32_t wait[OV_ANCS_QUEUE];
    unsigned head, count;
    bool busy;                  /* a request is out */
    bool written, answered;     /* the phone took the request; its answer is complete. Both: the request is over */
    uint32_t uid;               /* of the request that is out */
    ov_ancs_name_t *names;      /* OV_ANCS_NAMES places, zeroed, given by the caller */
    ov_ancs_name_t *asking;     /* the request that is out is for this name; NULL: for the notification `uid` */
    unsigned oldest;            /* next place to use in `names` */
    uint32_t tag;               /* number of that request, never used twice: an old write result is recognised */
    uint16_t rx_len;
    uint8_t rx[OV_ANCS_RX_MAX];
} ov_ancs_t;

typedef struct {
    uint32_t uid;
    char app[OV_ANCS_ID_MAX];   /* the id */
    char name[OV_ANCS_NAME_MAX];   /* as the phone sent it, not cleaned; empty: not known (yet) */
    char title[OV_ANCS_MAX_TITLE + 8];
    char msg[OV_ANCS_MAX_MSG + 8];
} ov_ancs_msg_t;

typedef enum {
    OV_ANCS_NONE,               /* nothing complete */
    OV_ANCS_NOTIF,              /* a notification: all the fields */
    OV_ANCS_NAME,               /* the name of an app, for notifications already given: only app and name */
} ov_ancs_got_t;

/* Forgets the requests and the names, wipes the answer (the phone left: the next one may speak another language). */
void ov_ancs_reset(ov_ancs_t *a);
/* A new notification to ask about. Already waiting: nothing changes. */
void ov_ancs_add(ov_ancs_t *a, uint32_t uid);
/* The next command for the Control Point; its tag is a->tag. Returns the length, 0 when there is nothing to send now.
 * `max`: longest write the link takes; the radio would cut a longer one, so that name waits. */
size_t ov_ancs_next(ov_ancs_t *a, uint8_t cmd[OV_ANCS_CMD_MAX], size_t max);
/* Result of the write of request `tag`. ok = false: there will be no answer (the notification is gone). */
void ov_ancs_written(ov_ancs_t *a, uint32_t tag, bool ok);
/* One piece from the Data Source. When the answer is complete `out` is filled, the caller wipes it. A piece that is
 * not of the request that is out is dropped. */
ov_ancs_got_t ov_ancs_data(ov_ancs_t *a, const uint8_t *p, size_t len, ov_ancs_msg_t *out);
/* The phone did not finish in time: the request is dropped. A name is not asked again until the phone comes back. */
void ov_ancs_timeout(ov_ancs_t *a);
