/* openvelo simulator: a pretend network for the "Gestisci mappe" screens. OV_SIM_MAPNET=none: no saved network answers;
 * =drop: the download fails halfway. OV_SIM_MAPNET=radio: the radio is taken. OV_SIM_MAPNET=card: the saved networks cannot be read. OV_SIM_MAPNET=latest: "Aggiornamento" finds nothing newer. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "ov_conn.h"
#include "ov_mapnet.h"

static ov_mapnet_state_t s_state;
static uint32_t s_since;
static bool s_for_update;
static ov_mapdl_index_t s_index;
static ov_mapdl_catalog_t s_cat;

static void enter(ov_mapnet_state_t st) { s_state = st; s_since = lv_tick_get(); }

void ov_mapnet_start(void)
{
    s_index.n = 1;
    strcpy(s_index.country[0].path, "europe/italy");
    static const struct { const char *name, *slug; uint32_t mb; } k[] = {
        { "Liguria", "liguria", 74 }, { "Lombardia", "lombardia", 205 }, { "Molise", "molise", 19 },
        { "Piemonte", "piemonte", 230 }, { "Veneto", "veneto", 190 },
    };
    s_cat.n_areas = sizeof k / sizeof k[0];
    for (int i = 0; i < s_cat.n_areas; i++) {
        ov_mapdl_area_t *a = &s_cat.area[i];
        memset(a, 0, sizeof *a);
        snprintf(a->name, sizeof a->name, "%s", k[i].name);
        snprintf(a->path, sizeof a->path, "europe/italy/%s", k[i].slug);
        a->n = 1;
        snprintf(a->file[0].name, sizeof a->file[0].name, "%s.map", k[i].slug);
        memset(a->file[0].sha256, 'a', 64);
        a->file[0].size = k[i].mb << 20;
    }
    s_for_update = false;
    enter(ov_conn_wifi(true, false) >= OV_CONN_LOW ? OV_MAPNET_LISTING : OV_MAPNET_CONNECTING);   /* command l */
}

void ov_mapnet_update_start(void) { s_for_update = true; enter(OV_MAPNET_CONNECTING); }
void ov_mapnet_update_get(void) { enter(OV_MAPNET_DOWNLOADING); }
bool ov_mapnet_update_newer(void)
{
    const char *mode = getenv("OV_SIM_MAPNET");
    return !mode || strcmp(mode, "latest");
}
const ov_update_t *ov_mapnet_update(void)
{
    static const ov_update_t u = {
        .version = "0.2.0",
        .file = { .size = 2202009 },
        .notes_it = "- Nomi dei paesi sulla mappa\n- Mappa pi\xC3\xB9 veloce da trascinare\n- Correzioni alle svolte",
        .notes_en = "- Town names on the map\n- Faster map dragging\n- Turn fixes",
    };
    return &u;
}
bool ov_mapnet_update_install(void) { fprintf(stderr, "sim: install\n"); return true; }
void ov_mapnet_stop(void) { enter(OV_MAPNET_OFF); }
void ov_mapnet_open(int country) { (void)country; enter(OV_MAPNET_LISTING); }
void ov_mapnet_get(int area) { (void)area; enter(OV_MAPNET_DOWNLOADING); }
void ov_mapnet_cancel(void) { enter(OV_MAPNET_READY); }

ov_mapnet_state_t ov_mapnet_state(void)
{
    uint32_t ms = lv_tick_elaps(s_since);
    const char *mode = getenv("OV_SIM_MAPNET");
    if (!mode) mode = "";
    if (s_state == OV_MAPNET_CONNECTING && ms > 1300 && !s_for_update && !mode[0]) { s_state = OV_MAPNET_LISTING; s_since += 1300; }   /* ready 2.5 s after the start, however late this is asked */
    else if (s_state == OV_MAPNET_CONNECTING && ms > 2500) enter(!strcmp(mode, "none") ? OV_MAPNET_NO_WIFI : !strcmp(mode, "radio") || !strcmp(mode, "card") ? OV_MAPNET_ERROR : OV_MAPNET_READY);
    else if (s_state == OV_MAPNET_LISTING && ms > 1200) enter(OV_MAPNET_READY);
    else if (s_state == OV_MAPNET_DOWNLOADING && ms > 6000 && !strcmp(mode, "drop")) enter(OV_MAPNET_ERROR);
    else if (s_state == OV_MAPNET_DOWNLOADING && ms > 12000) enter(OV_MAPNET_DONE);
    return s_state;
}

bool ov_mapnet_busy(void)
{
    const char *mode = getenv("OV_SIM_MAPNET");
    return mode && !strcmp(mode, "busy");
}

ov_mapdl_err_t ov_mapnet_error(void)
{
    const char *mode = getenv("OV_SIM_MAPNET");
    if (mode && !strcmp(mode, "card")) return OV_MAPDL_CARD;
    return mode && !strcmp(mode, "radio") ? OV_MAPDL_BUSY : OV_MAPDL_NET;
}
const char *ov_mapnet_ssid(void) { return "Casa"; }
const ov_mapdl_index_t *ov_mapnet_index(void) { return &s_index; }
const ov_mapdl_catalog_t *ov_mapnet_catalog(void) { return &s_cat; }

void ov_mapnet_progress(uint32_t *done, uint32_t *total)
{
    uint32_t ms = lv_tick_elaps(s_since);
    *total = 230u << 20;   /* the update screen only uses the ratio */
    *done = (uint32_t)((uint64_t)*total * (ms > 12000 ? 12000 : ms) / 12000);
}

uint64_t ov_mapnet_free(void) { return 6963ull << 20; }
void ov_mapnet_restart(void) { fprintf(stderr, "sim: restart\n"); }
