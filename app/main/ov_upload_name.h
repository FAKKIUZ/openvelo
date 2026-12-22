/* openvelo: file name for a route sent by the phone. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stddef.h>

/* `in` is the URL-encoded name the browser sent (may carry ".gpx"). `out` gets a safe base name without
 * extension: letters, digits, space, '-' and '_' only, at most `size`-1 characters, never empty
 * (`fallback` when no character is left). */
void ov_upload_name(const char *in, char *out, size_t size, const char *fallback);

#include <stdbool.h>

/* Folder under openvelo/maps/ for a map file sent by the phone: "europe/italy/lombardia" for lombardia.map and
 * lombardia.ovroads and lombardia.ovtowns, "europe/slovenia" for slovenia.map (small countries), "europe/italy" for comuni.ovtowns, "" (loose) for any other name. */
void ov_upload_map_dir(const char *name, char *out, size_t size);
/* Is a loose file with this name read before the one in its folder? Then an upload replaces it where it is. */
bool ov_upload_loose_first(const char *name);

/* A ride the phone may download: "<letters, digits, - _>.fit", nothing that could leave the folder. */
bool ov_ride_file_ok(const char *name);
/* "20261211-081500.fit" -> "11/12/2026 08:15"; another name is copied as it is. `name` must be ok. */
void ov_ride_label(const char *name, char *out, size_t size);
