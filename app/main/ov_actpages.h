/* openvelo: the data pages of each activity. SPDX-License-Identifier: GPL-3.0-or-later
 * Every activity keeps its own CFG_PAGES pages in the two-slot state "pages-<id>" (id = ov_profile_t.id, which is
 * never reused). The pages of the activity in use are also in app_cfg_t.page; see config.c. */
#pragma once
#include <stdbool.h>
#include "config.h"

/* the pages a new activity starts with */
void ov_actpages_factory(page_cfg_t out[CFG_PAGES]);
/* Saved pages made fit for this firmware: older formats are converted (ov_pagefmt_convert), a page that still is not
 * valid becomes the factory one, alone. Returns how many became factory pages. */
int ov_actpages_repair(page_cfg_t io[CFG_PAGES]);
/* false when nothing usable is stored for this activity (or the store is not ready): `out` is then untouched */
bool ov_actpages_load(const char *id, page_cfg_t out[CFG_PAGES]);
bool ov_actpages_save(const char *id, const page_cfg_t in[CFG_PAGES]);
/* the activity was deleted: its pages go too (only our own files in openvelo/config) */
void ov_actpages_remove(const char *id);
/* First start with per-activity pages: every activity (ids[0..n-1]) that has none starts with `pages`, then a marker is
 * kept so this runs once. Without a card nothing happens; when a save fails there is no marker and the next start
 * tries again. `pages` NULL (nothing to carry over): only the marker. */
void ov_actpages_migrate(const page_cfg_t *pages, const char *const *ids, int n);
