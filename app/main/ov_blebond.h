/* SPDX-License-Identifier: GPL-3.0-or-later
 * BLE bond file (docs/NOTIFICHE.md, F1 step 2): packs the stored pairing keys into one small block and checks it
 * when read back. Pure C, no NimBLE and no file access: the caller keeps the two-slot file (ov_slot.h) under
 * openvelo/ble/. The block holds keys: never log it. */
#pragma once
#include <stddef.h>
#include <stdbool.h>

#define OV_BLEBOND_MAX 4   /* records per kind */

/* Writes a block into out. our/peer are arrays of n_our/n_peer records of rec_size bytes each.
 * Returns the block length, or 0 if it does not fit in cap or the counts/size are not valid. */
size_t ov_blebond_pack(void *out, size_t cap, size_t rec_size, const void *our, int n_our, const void *peer, int n_peer);

/* Reads a block made by ov_blebond_pack. Records are copied to our/peer (room for OV_BLEBOND_MAX each).
 * False, and nothing written to the counts, if the block is damaged, from another version or has another rec_size. */
bool ov_blebond_unpack(const void *in, size_t len, size_t rec_size, void *our, int *n_our, void *peer, int *n_peer);
