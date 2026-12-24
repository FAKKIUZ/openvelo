/* openvelo: our area on the eMMC. Everything this firmware writes lives under OV_ROOT.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stddef.h>
#include <stdbool.h>
#include "sdcard.h"

#define OV_ROOT       SD_MOUNT_POINT "/openvelo"
#define OV_CONFIG_DIR OV_ROOT "/config"
#define OV_RIDES_DIR  OV_ROOT "/rides"
#define OV_ROUTES_DIR OV_ROOT "/routes"
#define OV_LOGS_DIR   OV_ROOT "/logs"
#define OV_CACHE_DIR  OV_ROOT "/cache"

/* True when the card is mounted and openvelo/LAYOUT is valid. Without them nothing is written;
 * they are made only by ov_store_create(), started by the owner (emmc-file-policy.md, section 2). */
bool ov_store_ready(void);
/* The one place openvelo/ and LAYOUT are made, and only after the owner confirms it on the screen (first start, or
 * Sistema > Prepara la memoria). A foreign "openvelo" entry without a valid LAYOUT is never adopted. */
typedef enum { OV_STORE_READY, OV_STORE_CREATED, OV_STORE_FOREIGN, OV_STORE_FAILED } ov_store_create_t;
ov_store_create_t ov_store_create(void);
/* True when ov_store_create() has a chance: the card is mounted and has no "openvelo" entry at all. */
bool ov_store_can_create(void);
/* mkdir of one of the directories above; false when the store is not ready or the directory cannot be made. */
bool ov_store_dir(const char *dir);

/* Two-slot state config/<name>-a.bin / -b.bin, see ov_slot.h. */
size_t ov_store_load(const char *name, void *data, size_t size);
/* The same. *failed: the store is not ready or a slot could not be read: there may be a newer state, do not save over it. */
size_t ov_store_load_checked(const char *name, void *data, size_t size, bool *failed);
bool ov_store_save(const char *name, const void *data, size_t len);
/* The same for what can be made again (a cache): its failure is not told to the rider. */
bool ov_store_save_cache(const char *name, const void *data, size_t len);
/* Has an ov_store_save() failed since the last call? The screen asks and tells the rider, whoever was saving. Not with
 * the store not ready: that is told at the start. */
bool ov_store_take_failed(void);
/* Deletes both slots of a state of ours (the owner deleted what it belongs to). Nothing else is touched. */
void ov_store_remove(const char *name);
