/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdint.h>
#include <string.h>
#include "ov_blebond.h"

#define MAGIC 0x4442564Fu   /* "OVBD" */
#define VER   1

typedef struct {
    uint32_t magic;
    uint16_t ver, rec_size;
    uint8_t n_our, n_peer;
    uint16_t zero;
} head_t;

size_t ov_blebond_pack(void *out, size_t cap, size_t rec_size, const void *our, int n_our, const void *peer, int n_peer)
{
    if (!out || rec_size == 0 || rec_size > 0xFFFF) return 0;
    if (n_our < 0 || n_our > OV_BLEBOND_MAX || n_peer < 0 || n_peer > OV_BLEBOND_MAX) return 0;
    if ((n_our && !our) || (n_peer && !peer)) return 0;
    size_t total = sizeof(head_t) + rec_size * (size_t)(n_our + n_peer);
    if (total > cap) return 0;
    head_t h = { MAGIC, VER, (uint16_t)rec_size, (uint8_t)n_our, (uint8_t)n_peer, 0 };
    uint8_t *p = out;
    memcpy(p, &h, sizeof h);
    p += sizeof h;
    if (n_our) { memcpy(p, our, rec_size * (size_t)n_our); p += rec_size * (size_t)n_our; }
    if (n_peer) memcpy(p, peer, rec_size * (size_t)n_peer);
    return total;
}

bool ov_blebond_unpack(const void *in, size_t len, size_t rec_size, void *our, int *n_our, void *peer, int *n_peer)
{
    if (!in || !our || !n_our || !peer || !n_peer || len < sizeof(head_t)) return false;
    head_t h;
    memcpy(&h, in, sizeof h);
    if (h.magic != MAGIC || h.ver != VER || h.rec_size != rec_size) return false;
    if (h.n_our > OV_BLEBOND_MAX || h.n_peer > OV_BLEBOND_MAX) return false;
    if (len != sizeof h + rec_size * (size_t)(h.n_our + h.n_peer)) return false;
    const uint8_t *p = (const uint8_t *)in + sizeof h;
    memcpy(our, p, rec_size * h.n_our);
    memcpy(peer, p + rec_size * h.n_our, rec_size * h.n_peer);
    *n_our = h.n_our;
    *n_peer = h.n_peer;
    return true;
}
