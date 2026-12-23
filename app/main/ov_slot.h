/* openvelo: two-slot storage for small critical state (emmc-file-policy.md, section 4.5).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stddef.h>
#include <stdbool.h>

#define OV_SLOT_MAX 512   /* largest payload */

/* Reads the valid slot with the highest sequence number into `data` (at most `size` bytes).
 * Returns the payload length, 0 if neither slot is usable. */
size_t ov_slot_load(const char *path_a, const char *path_b, void *data, size_t size);
/* The same. *failed: a file could not be read (no memory, card error), so there may be something newer than what is
 * returned. Files that are missing or damaged are not a failure: there is nothing to save in them. */
size_t ov_slot_load_checked(const char *path_a, const char *path_b, void *data, size_t size, bool *failed);

/* Replaces a text file we own (emmc-file-policy.md, section 4): writes <path>.new, reads it back, keeps the previous
 * file as <path>.old (only that older copy is removed), then renames the new one in. */
bool ov_file_replace(const char *path, const void *data, size_t len);
/* Reads a whole file of at most `size` bytes; 0 if missing, empty or larger. */
size_t ov_file_read(const char *path, void *data, size_t size);

/* Writes the payload to the other slot, then reads it back. The newest valid slot is never opened for writing.
 * false, and nothing is written, also when a slot could not be read: it may be the newest. */
bool ov_slot_save(const char *path_a, const char *path_b, const void *data, size_t len);
