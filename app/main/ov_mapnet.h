/* openvelo: what the "Gestisci mappe" screens need from the network: Wi-Fi, the lists of areas, one download at a time.
 * The work happens in the background; the screens poll ov_mapnet_state(). The simulator has its own fake version.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "ov_mapdl.h"
#include "ov_update.h"

typedef enum {
    OV_MAPNET_OFF,
    OV_MAPNET_CONNECTING,   /* Wi-Fi on, joining a saved network; for the update also looking up the release */
    OV_MAPNET_NO_WIFI,      /* no saved network answered */
    OV_MAPNET_LISTING,      /* reading the index or the catalog of a country */
    OV_MAPNET_READY,        /* index (and, after ov_mapnet_open, catalog) available */
    OV_MAPNET_DOWNLOADING,
    OV_MAPNET_DONE,         /* the area waits for the restart */
    OV_MAPNET_ERROR,        /* see ov_mapnet_error() */
} ov_mapnet_state_t;

void ov_mapnet_start(void);
/* The same, for Settings > System > "Aggiornamento": READY means the latest release has been looked up, and
 * ov_mapnet_update_newer() says whether it is one to offer. DONE means the image is on the card and verified. */
void ov_mapnet_update_start(void);
void ov_mapnet_update_get(void);
bool ov_mapnet_update_newer(void);
const ov_update_t *ov_mapnet_update(void);
/* After DONE: verifies the image again, closes the card and hands over to the flash writer. Does not return if the
 * installation starts (the device restarts). false: nothing was touched, the state is ERROR. */
bool ov_mapnet_update_install(void);
void ov_mapnet_stop(void);                  /* stops whatever runs and lets go of the Wi-Fi */
/* The task has not ended yet (after a stop it can take 20 s on a dead connection) and may hold a file open on the
 * card: no unmounting and no deleting of partial files until this is false. */
bool ov_mapnet_busy(void);
void ov_mapnet_open(int country);           /* index entry whose catalog is wanted */
void ov_mapnet_get(int area);               /* catalog entry to download */
void ov_mapnet_cancel(void);                /* stops the download; the partial file is kept */
ov_mapnet_state_t ov_mapnet_state(void);
ov_mapdl_err_t ov_mapnet_error(void);
const char *ov_mapnet_ssid(void);           /* "" until a network is joined */
const ov_mapdl_index_t *ov_mapnet_index(void);
const ov_mapdl_catalog_t *ov_mapnet_catalog(void);
void ov_mapnet_progress(uint32_t *done, uint32_t *total);
uint64_t ov_mapnet_free(void);              /* bytes free on the card */
void ov_mapnet_restart(void);               /* restart the device, so the new maps are used */
