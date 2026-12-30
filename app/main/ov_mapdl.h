/* openvelo: downloadable maps. Catalog, resumable download of one file, installation at the next start. No ESP code here:
 * the network is a callback (ov_mapdl_esp.c on the device). Format: docs/architecture/map-distribution.md
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OV_MAPDL_AREAS 64   /* regions and small countries in one catalog */
#define OV_MAPDL_FILES 3

typedef struct {
    char name[64];
    char sha256[65];
    uint32_t size;
} ov_mapdl_file_t;

typedef struct {
    char name[40];          /* as shown to the rider */
    char path[72];          /* folder under openvelo/maps/ */
    int n;
    ov_mapdl_file_t file[OV_MAPDL_FILES];
} ov_mapdl_area_t;

typedef struct {
    char date[11];
    char base[128];
    int n_areas, n_shared;
    ov_mapdl_area_t area[OV_MAPDL_AREAS];
    ov_mapdl_area_t shared[8];          /* files that come with every area below their folder */
} ov_mapdl_catalog_t;

/* false: not JSON, another version, or any name, path, size, hash or address that is not acceptable. */
bool ov_mapdl_parse(const char *json, size_t len, ov_mapdl_catalog_t *out);

/* index.json: where the catalog of each country is. */
#define OV_MAPDL_COUNTRIES 160   /* all the countries with a catalog; ~33 KB of PSRAM */
typedef struct {
    char path[48];          /* "europe/italy" */
    char catalog[160];
} ov_mapdl_country_t;
typedef struct {
    int n;
    ov_mapdl_country_t country[OV_MAPDL_COUNTRIES];
} ov_mapdl_index_t;
#define OV_MAPDL_INDEX_URL "https://github.com/FAKKIUZ/openvelo-maps/releases/download/index/index.json"
bool ov_mapdl_parse_index(const char *json, size_t len, ov_mapdl_index_t *out);

/* Is this area installed from a catalog, in a version other than the one of `a`? (Files copied by hand have no hash: no.) */
bool ov_mapdl_outdated(const char *root, const ov_mapdl_area_t *a);
/* The rider deletes the map `map_path` (".../lombardia.map") with its roads and towns. The files may be open, so they are
 * only marked: ov_mapdl_apply removes them at the next start. false: not a .map, or a mark could not be written. */
bool ov_mapdl_remove(const char *map_path);
bool ov_mapdl_removed(const char *path);   /* marked for deletion */
/* Deletes what interrupted downloads left of the map `map_path` (".../molise.map", which need not exist) and of its
 * roads and towns. Not while a download may hold one of them open. */
void ov_mapdl_discard(const char *map_path);
/* Is this file name (no folder) a partial download, "<name>.<8 hex digits>.part"? The phone upload has its own .part. */
bool ov_mapdl_is_part(const char *name);

typedef enum { OV_MAPDL_OK, OV_MAPDL_NET, OV_MAPDL_DISK, OV_MAPDL_BAD, OV_MAPDL_STOPPED,
               OV_MAPDL_BUSY /* the radio is taken by another function */,
               OV_MAPDL_CARD /* the saved networks cannot be read */ } ov_mapdl_err_t;

/* where the time of one downloaded file went, in ms */
typedef struct {
    uint32_t connect;       /* until the first byte of the file: connections, certificates, redirect */
    uint32_t body;          /* the transfer, `write` included */
    uint32_t write;         /* of it, writing to the card */
    uint32_t check;         /* reading it back for the sha256 */
    uint32_t bytes;         /* received now: less than the file if it was continued */
} ov_mapdl_times_t;

typedef struct {
    /* GET url starting at byte `from`. Calls begin(arg, partial) once before the body (partial: the server honoured
     * `from`; false: the body is the whole file), then data() for each piece. Both return false to abort.
     * Returns true if the whole body arrived. */
    bool (*get)(void *ctx, const char *url, uint32_t from,
                bool (*begin)(void *arg, bool partial), bool (*data)(void *arg, const void *p, size_t n), void *arg);
    /* may be NULL; false stops. Bytes of the whole area (the files that are missing), also called while the sha256 of
     * a file is checked and once more just before the files are put in place. */
    bool (*progress)(void *ctx, uint32_t done, uint32_t total);
    /* may be NULL; after each file that arrived whole and was checked, right or wrong */
    void (*times)(void *ctx, const char *name, const ov_mapdl_times_t *t);
    void *ctx;
} ov_mapdl_net_t;

/* Is this file already installed, or downloaded and waiting for the restart? */
bool ov_mapdl_have(const char *root, const char *path, const ov_mapdl_file_t *f);
/* Bytes of this area still to be downloaded: what is not installed, less what interrupted downloads already brought. */
uint32_t ov_mapdl_remaining(const char *root, const ov_mapdl_area_t *a);
/* Downloads what is missing of one area (and nothing else) into root/path/ as "<name>.new", only after every file has
 * the right sha256. A dropped connection leaves a partial file that the next call continues. */
ov_mapdl_err_t ov_mapdl_fetch(const char *root, const char *base, const ov_mapdl_area_t *a, const ov_mapdl_net_t *net);
/* Puts a complete file `part` at `dest`. A file already at `dest` may be open (FatFS would free it under its reader), so
 * then `part` waits as "<dest>.new" for ov_mapdl_apply at the next start. */
bool ov_mapdl_stage(const char *part, const char *dest);
/* At start, before any map is opened: puts every "<name>.new" in place of "<name>". Returns how many. */
int ov_mapdl_apply(const char *root);
