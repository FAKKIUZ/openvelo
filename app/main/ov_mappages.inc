/* openvelo: Settings > Map > "Gestisci mappe": the maps on the card and the download of new areas over Wi-Fi.
 * Included by ov_pages.c (it uses its page stack and widgets). SPDX-License-Identifier: GPL-3.0-or-later */

#define MAPS_ROOT OV_ROOT "/maps"
#define MAP_RATE  207000u   /* bytes per second measured on the device, only for the "circa N minuti" */

typedef struct {
    char path[OV_MAPFILE_PATH];   /* of the .map, also while it still waits as .map.new */
    char name[40];                /* from the catalog when there is one, else from the file name */
    uint32_t kb;
    bool outdated;
    bool partial;                 /* only the leftovers of an interrupted download */
    bool unused;                  /* another map with the same file name is the one that is opened */
} mapitem_t;

static mapitem_t *s_mitems;
static int s_mitems_n;

static const char *base_of(const char *path)
{
    const char *s = strrchr(path, '/');
    return s ? s + 1 : path;
}

/* "nord-est" -> "Nord est" */
static void slug_name(char *out, size_t n, const char *slug, size_t len)
{
    if (len >= n) len = n - 1;
    for (size_t i = 0; i < len; i++) out[i] = slug[i] == '-' || slug[i] == '_' ? ' ' : slug[i];
    out[len] = 0;
    if (out[0] >= 'a' && out[0] <= 'z') out[0] -= 32;
}

static const char *place_name(const char *slug, size_t len, char *buf, size_t n)
{
    static const char *const known[][2] = {
        { "africa", "Africa" }, { "asia", "Asia" }, { "europe", "Europa" }, { "north-america", "Nord America" },
        { "central-america", "America centrale" }, { "south-america", "Sud America" }, { "australia-oceania", "Oceania" },
        { "oceania", "Oceania" }, { "mainland", "Terraferma" }, { "caribbean", "Caraibi" },
        { "italy", "Italia" },
    };
    for (size_t i = 0; i < sizeof known / sizeof known[0]; i++)
        if (strlen(known[i][0]) == len && !memcmp(known[i][0], slug, len)) return ov_tr(known[i][1]);
    slug_name(buf, n, slug, len);
    return buf;
}

static void size_text(char *out, size_t n, uint64_t bytes)
{
    if (bytes >= 1000ull << 20) snprintf(out, n, "%.1f GB", bytes / (double)(1ull << 30));
    else snprintf(out, n, "%u MB", (unsigned)((bytes + (1 << 19)) >> 20));
}

static uint32_t kb_of(const char *path)
{
    char p[OV_MAPFILE_PATH + 8];
    struct stat st;
    snprintf(p, sizeof p, "%s.new", path);
    if (stat(p, &st) == 0 || stat(path, &st) == 0) return (uint32_t)(st.st_size / 1024);
    return 0;
}

/* the catalog kept from the last visit to this country says whether the area has a newer version */
static bool map_outdated(const char *map_path, ov_mapdl_catalog_t *cat, char *loaded, char *name, size_t name_size)
{
    size_t root = strlen(MAPS_ROOT) + 1;
    const char *last = strrchr(map_path, '/');
    if (strlen(map_path) <= root || last < map_path + root) return false;
    char area[OV_MAPFILE_PATH], file[OV_MAPFILE_PATH + 16];
    snprintf(area, sizeof area, "%.*s", (int)(last - map_path - root), map_path + root);
    char *cut = strrchr(area, '/');
    if (!cut) return false;
    snprintf(file, sizeof file, MAPS_ROOT "/%.*s/catalog.json", (int)(cut - area), area);
    if (strcmp(file, loaded)) {
        snprintf(loaded, OV_MAPFILE_PATH + 16, "%s", file);
        cat->n_areas = 0;
        FILE *f = fopen(file, "rb");
        if (f) {
            enum { MAX = 65536 };
            char *json = malloc(MAX);
            size_t len = json ? fread(json, 1, MAX, f) : 0;
            if (!json || !len || len == MAX || !ov_mapdl_parse(json, len, cat)) cat->n_areas = 0;
            free(json);
            fclose(f);
        }
    }
    for (int i = 0; i < cat->n_areas; i++)
        if (!strcmp(cat->area[i].path, area)) {
            snprintf(name, name_size, "%s", cat->area[i].name);
            return ov_mapdl_outdated(MAPS_ROOT, &cat->area[i]);
        }
    return false;
}

static void mitems_scan(void)
{
    s_mitems_n = 0;
    if (!s_mitems) s_mitems = malloc(sizeof *s_mitems * OV_MAPFILE_MAX);
    char (*paths)[OV_MAPFILE_PATH] = malloc(sizeof *paths * OV_MAPFILE_MAX);
    char (*used)[OV_MAPFILE_PATH] = malloc(sizeof *used * OV_MAPFILE_MAX);
    ov_mapdl_catalog_t *cat = calloc(1, sizeof *cat);
    char loaded[OV_MAPFILE_PATH + 16] = "";
    if (s_mitems && paths && used && cat) {
        int n_used = ov_mapfiles_list(MAPS_ROOT, ".map", used, OV_MAPFILE_MAX);
        for (int pass = 0; pass < 2; pass++) {
            int n = ov_mapfiles_list_all(MAPS_ROOT, pass ? ".new" : ".map", paths, OV_MAPFILE_MAX);
            for (int i = 0; i < n && s_mitems_n < OV_MAPFILE_MAX; i++) {
                char *p = paths[i];
                size_t len = strlen(p);
                if (pass) {   /* downloaded, waiting for the restart: "<name>.map.new" with no <name>.map yet */
                    if (len < 9 || strcasecmp(p + len - 8, ".map.new")) continue;
                    p[len - 4] = 0;
                    bool seen = false;
                    for (int k = 0; k < s_mitems_n && !seen; k++) seen = !strcmp(s_mitems[k].path, p);
                    if (seen) continue;
                }
                if (ov_mapdl_removed(p)) continue;
                mapitem_t *m = &s_mitems[s_mitems_n++];
                snprintf(m->path, sizeof m->path, "%s", p);
                size_t stem = strlen(p) - 3;
                char side[OV_MAPFILE_PATH + 8];
                m->kb = kb_of(p);
                snprintf(side, sizeof side, "%.*sovroads", (int)stem, p);
                m->kb += kb_of(side);
                snprintf(side, sizeof side, "%.*sovtowns", (int)stem, p);
                m->kb += kb_of(side);
                m->partial = false;
                m->unused = false;
                if (!pass) {
                    int k = 0;
                    while (k < n_used && strcmp(used[k], p)) k++;
                    m->unused = k == n_used;
                }
                slug_name(m->name, sizeof m->name, base_of(p), strlen(base_of(p)) - 4);
                m->outdated = map_outdated(p, cat, loaded, m->name, sizeof m->name);
            }
        }
        /* downloads that stopped before there was any map: a row, so they can be continued or deleted */
        int n = ov_mapfiles_list_all(MAPS_ROOT, ".part", paths, OV_MAPFILE_MAX);
        for (int i = 0; i < n; i++) {
            char map[OV_MAPFILE_PATH];
            const char *file = base_of(paths[i]);
            struct stat st;
            if (!ov_mapdl_is_part(file)) continue;
            if (snprintf(map, sizeof map, "%.*s%.*s.map", (int)(file - paths[i]), paths[i],
                         (int)strcspn(file, "."), file) >= (int)sizeof map || stat(paths[i], &st) != 0) continue;
            int k = 0;
            while (k < s_mitems_n && strcmp(s_mitems[k].path, map)) k++;
            if (k < s_mitems_n) {
                if (s_mitems[k].partial) s_mitems[k].kb += (uint32_t)(st.st_size / 1024);
                continue;
            }
            if (s_mitems_n == OV_MAPFILE_MAX) break;
            mapitem_t *m = &s_mitems[s_mitems_n++];
            snprintf(m->path, sizeof m->path, "%s", map);
            m->kb = (uint32_t)(st.st_size / 1024);
            m->outdated = false;
            m->partial = true;
            m->unused = false;
            slug_name(m->name, sizeof m->name, base_of(map), strlen(base_of(map)) - 4);
            map_outdated(map, cat, loaded, m->name, sizeof m->name);
        }
    }
    free(cat);
    free(used);
    free(paths);
}

/* ---- the download: one page, several steps ---- */

static struct {
    int step, country, area;
    char cont[24];
    char want[72];                 /* area asked for from the list ("Aggiornamento disponibile") */
    ov_mapnet_state_t shown;
    lv_obj_t *pct, *bar, *done, *eta;
} s_mf;

static void mflow_build(lv_obj_t *root, int arg);
static void mflow_tick(void);

static void mflow_cancel_ok(int unused)
{
    (void)unused;
    ov_mapnet_cancel();
    s_mf.step = MF_REG;
    rebuild_top();
}

static void mflow_back(void)
{
    if (s_dlg) return;
    ov_mapnet_state_t st = ov_mapnet_state();
    int to = ov_mapflow_back(s_mf.step, st);
    if (to == MF_BACK_ASK) {
        confirm("Fermare il download?", "Potrai riprenderlo dal punto in cui era.", "Ferma", true, mflow_cancel_ok, 0);
        return;
    }
    if (to == MF_BACK_EXIT) { pop(); return; }
    if (st == OV_MAPNET_ERROR) ov_mapnet_cancel();   /* the error belongs to the step that is being left */
    s_mf.want[0] = 0;
    s_mf.step = to;
    rebuild_top();
}

static void mflow_back_async(void *u)
{
    (void)u;
    if (s_depth && s_st[s_depth - 1].build == mflow_build) mflow_back();
}
static void mflow_back_cb(lv_event_t *e) { (void)e; lv_async_call(mflow_back_async, NULL); }

static void mflow_close(void)
{
    if (s_in_rebuild) return;
    /* the back arrow asks first: still downloading here means something else closed the pages
     * (not the ride key: ov_pages_key() refuses it) */
    if (ov_mapnet_state() == OV_MAPNET_DOWNLOADING) ui_toast(ov_tr("Download fermato. Lo riprendi da Gestisci mappe."));
    ov_mapnet_stop();
    lv_async_call(refresh_async, NULL);
}

static void mflow_open(const char *want)
{
    if (!wifi_gate()) return;
    memset(&s_mf, 0, sizeof s_mf);
    if (want) snprintf(s_mf.want, sizeof s_mf.want, "%s", want);
    ov_mapnet_start();
    push(mflow_build, 0, mflow_tick, mflow_close);
}

static void mflow_cont_async(void *u)
{
    const ov_mapdl_index_t *ix = ov_mapnet_index();
    const char *p = ix->country[(intptr_t)u].path;
    snprintf(s_mf.cont, sizeof s_mf.cont, "%.*s", (int)strcspn(p, "/"), p);
    s_mf.step = MF_STATE;
    rebuild_top();
}
static void mflow_cont_cb(lv_event_t *e) { lv_async_call(mflow_cont_async, lv_event_get_user_data(e)); }

static void mflow_state_async(void *u)
{
    s_mf.country = (int)(intptr_t)u;
    s_mf.step = MF_REG;
    ov_mapnet_open(s_mf.country);
    rebuild_top();
}
static void mflow_state_cb(lv_event_t *e) { lv_async_call(mflow_state_async, lv_event_get_user_data(e)); }

static void mflow_area_async(void *u)
{
    s_mf.area = (int)(intptr_t)u;
    s_mf.step = MF_CONFIRM;
    rebuild_top();
}
static void mflow_area_cb(lv_event_t *e) { lv_async_call(mflow_area_async, lv_event_get_user_data(e)); }

static void mflow_get_async(void *u)
{
    (void)u;
    ov_mapnet_get(s_mf.area);
    s_mf.step = MF_DL;
    rebuild_top();
}
static void mflow_get_cb(lv_event_t *e) { (void)e; lv_async_call(mflow_get_async, NULL); }

static void mflow_retry_async(void *u)
{
    (void)u;
    if (s_mf.step == MF_DL) ov_mapnet_get(s_mf.area);
    else { ov_mapnet_stop(); ov_mapnet_start(); s_mf.step = MF_NET; }
    rebuild_top();
}
static void mflow_retry_cb(lv_event_t *e) { (void)e; lv_async_call(mflow_retry_async, NULL); }

static void mflow_nets_async(void *u)
{
    (void)u;
    pop();
    wifi_nets_async(NULL);
}
static void mflow_nets_cb(lv_event_t *e) { (void)e; lv_async_call(mflow_nets_async, NULL); }
static void mflow_restart_cb(lv_event_t *e) { (void)e; ov_mapnet_restart(); }

/* icon or nothing, a title and a line or two, in the middle of the page */
static void mflow_message(lv_obj_t *root, const lv_image_dsc_t *ic, lv_color_t c, const char *title, const char *text)
{
    lv_obj_t *b = plain(root);
    lv_obj_set_pos(b, 0, TITLE_H);
    lv_obj_set_size(b, LCD_H_RES, PAGE_H - TITLE_H - PIN_H);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(b, 18, 0);
    lv_obj_set_style_pad_row(b, GAP_M, 0);
    if (ic) img(b, ic, c);
    lv_obj_t *t = lbl(b, &lv_font_montserrat_18, &theme_st_text);
    lv_obj_set_width(t, LV_PCT(100));
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(t, title);
    if (text && text[0]) {
        lv_obj_t *m = lbl(b, &lv_font_montserrat_12, &theme_st_muted);
        lv_obj_set_width(m, LV_PCT(100));
        lv_obj_set_style_text_align(m, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_text(m, text);
    }
}

static uint64_t area_missing(const ov_mapdl_area_t *a)
{
    uint64_t n = 0;
    for (int i = 0; i < a->n; i++)
        if (!ov_mapdl_have(MAPS_ROOT, a->path, &a->file[i])) n += a->file[i].size;
    return n;
}

static void mflow_progress(void)
{
    uint32_t done, total;
    ov_mapnet_progress(&done, &total);
    int pct = total ? (int)((uint64_t)done * 100 / total) : 0;
    char t[48];
    lv_label_set_text_fmt(s_mf.pct, "%d%%", pct);
    lv_bar_set_value(s_mf.bar, pct, LV_ANIM_OFF);
    snprintf(t, sizeof t, ov_tr("%u di %u MB"), (unsigned)(done >> 20), (unsigned)(total >> 20));
    lv_label_set_text(s_mf.done, t);
    snprintf(t, sizeof t, ov_tr("circa %u min"), (unsigned)((total - done) / (MAP_RATE * 60) + 1));
    lv_label_set_text(s_mf.eta, t);
}

static void mflow_list_build(lv_obj_t *root)
{
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H);
    const ov_mapdl_index_t *ix = ov_mapnet_index();
    char buf[48], sub[40];
    if (s_mf.step == MF_CONT) {
        for (int i = 0; i < ix->n; i++) {
            const char *p = ix->country[i].path;
            size_t len = strcspn(p, "/");
            int before = 0, same = 0;
            for (int k = 0; k < ix->n; k++) {
                const char *q = ix->country[k].path;
                if (strcspn(q, "/") != len || memcmp(q, p, len)) continue;
                same++;
                if (k < i) before++;
            }
            if (before) continue;
            snprintf(sub, sizeof sub, ov_tr(same == 1 ? "%d stato" : "%d stati"), same);
            val_row(list, place_name(p, len, buf, sizeof buf), sub, "", mflow_cont_cb, (void *)(intptr_t)i);
        }
    } else if (s_mf.step == MF_STATE) {
        size_t len = strlen(s_mf.cont);
        for (int i = 0; i < ix->n; i++) {
            const char *p = ix->country[i].path;
            if (strncmp(p, s_mf.cont, len) || p[len] != '/') continue;
            val_row(list, place_name(p + len + 1, strlen(p + len + 1), buf, sizeof buf), NULL, "", mflow_state_cb, (void *)(intptr_t)i);
        }
    } else {
        const ov_mapdl_catalog_t *cat = ov_mapnet_catalog();
        for (int i = 0; i < cat->n_areas; i++) {
            const ov_mapdl_area_t *a = &cat->area[i];
            uint64_t missing = area_missing(a);
            if (!missing) {
                lv_obj_t *r = val_row(list, a->name, "Installata", "", NULL, NULL);
                lv_obj_t *col = lv_obj_get_child(r, 0);
                lv_obj_set_style_text_color(lv_obj_get_child(col, 1), theme_status(TS_GREEN), 0);
                continue;
            }
            bool update = ov_mapdl_outdated(MAPS_ROOT, a);
            size_text(sub, sizeof sub, missing);
            lv_obj_t *r = val_row(list, a->name, update ? "Aggiornamento disponibile" : sub, "", mflow_area_cb, (void *)(intptr_t)i);
            if (update) lv_obj_set_style_text_color(lv_obj_get_child(lv_obj_get_child(r, 0), 1), theme_colors()->accent, 0);
        }
    }
}

static void mflow_build(lv_obj_t *root, int arg)
{
    (void)arg;
    ov_mapnet_state_t st = s_mf.shown = ov_mapnet_state();
    const ov_mapdl_catalog_t *cat = ov_mapnet_catalog();
    char buf[48], t[160], a[24], b[24];
    const char *title = "Aggiungi mappa";
    if (s_mf.step == MF_STATE) title = place_name(s_mf.cont, strlen(s_mf.cont), buf, sizeof buf);
    if (s_mf.step == MF_REG) {
        const char *p = ov_mapnet_index()->country[s_mf.country].path, *leaf = base_of(p);
        title = place_name(leaf, strlen(leaf), buf, sizeof buf);
    }
    if (s_mf.step >= MF_CONFIRM) title = "Scarica mappa";
    title_bar(root, title);
    lv_obj_t *bar = lv_obj_get_child(root, 0);
    lv_obj_remove_event(bar, 0);   /* back is one step, not the whole page */
    lv_obj_add_event_cb(bar, mflow_back_cb, LV_EVENT_CLICKED, NULL);

    const theme_colors_t *c = theme_colors();
    if (st == OV_MAPNET_NO_WIFI) {
        mflow_message(root, &ov_icon_wifi_22, c->muted, "Nessuna rete",
                      "Non trovo una rete Wi-Fi salvata qui vicino. Aggiungine una, oppure avvicinati a una che conosci.");
        pinned_button(root, B_MAIN, NULL, "Reti Wi-Fi", mflow_nets_cb, NULL);
    } else if (st == OV_MAPNET_ERROR) {
        ov_mapdl_err_t e = ov_mapnet_error();
        if (e == OV_MAPDL_DISK) mflow_message(root, &ov_icon_warn_32, c->muted, "Non riesco a salvare", "Controlla che ci sia spazio disponibile.");
        else if (e == OV_MAPDL_BAD) mflow_message(root, &ov_icon_warn_32, c->muted, "File non valido", "Quello che ho scaricato non va bene. Riprova.");
        else if (e == OV_MAPDL_CARD) mflow_message(root, &ov_icon_warn_32, c->muted, storage_text(), ov_store_ready() ? "Riprova. Se succede ancora, riavvia il dispositivo." : NULL);
        else if (e == OV_MAPDL_BUSY) mflow_message(root, &ov_icon_wifi_22, c->muted, "Wi-Fi occupato, riprova tra poco", NULL);
        else mflow_message(root, &ov_icon_warn_32, c->muted, "Connessione persa", "Controlla il Wi-Fi e riprova. Il download riprende da dove era arrivato.");
        pinned_button(root, B_MAIN, &ov_icon_refresh_22, "Riprova", mflow_retry_cb, NULL);
    } else if (s_mf.step == MF_NET) {
        const char *ssid = ov_mapnet_ssid();
        if (st == OV_MAPNET_LISTING) mflow_message(root, NULL, c->muted, "Carico l'elenco...", NULL);
        else {
            if (ssid[0]) snprintf(t, sizeof t, ov_tr("%s\npoi scarico l'elenco delle mappe"), ssid);
            else t[0] = 0;
            mflow_message(root, &ov_icon_wifi_22, c->accent, "Collego il Wi-Fi", t);
        }
        pinned_button(root, B_SOFT, NULL, "Annulla", mflow_back_cb, NULL);
    } else if (s_mf.step == MF_REG && st == OV_MAPNET_LISTING) {
        mflow_message(root, NULL, c->muted, "Carico l'elenco...", NULL);
    } else if (s_mf.step <= MF_REG) {
        mflow_list_build(root);
    } else if (s_mf.step == MF_CONFIRM) {
        const ov_mapdl_area_t *ar = &cat->area[s_mf.area];
        uint64_t need = ov_mapdl_remaining(MAPS_ROOT, ar), space = ov_mapnet_free();
        size_text(a, sizeof a, need);
        size_text(b, sizeof b, space);
        if (need + (16u << 20) > space) {
            snprintf(t, sizeof t, ov_tr("%s\nLiberi: %s\nNon c'\xC3\xA8 abbastanza spazio."), a, b);
            mflow_message(root, NULL, c->muted, ar->name, t);
        } else {
            unsigned min = (unsigned)(need / (MAP_RATE * 60) + 1);
            snprintf(t, sizeof t, ov_tr(min == 1 ? "%s\ncirca %u minuto\nLiberi: %s\nAssicurati di tenere il dispositivo in carica."
                                                : "%s\ncirca %u minuti\nLiberi: %s\nAssicurati di tenere il dispositivo in carica."), a, min, b);
            mflow_message(root, NULL, c->muted, ar->name, t);
            pinned_button(root, B_MAIN, NULL, "Scarica", mflow_get_cb, NULL);
        }
    } else if (st == OV_MAPNET_DONE) {
        snprintf(t, sizeof t, ov_tr("%s \xC3\xA8 pronta"), cat->area[s_mf.area].name);
        mflow_message(root, &ov_icon_check_32, theme_status(TS_GREEN), t, "La vedi sulla mappa dopo il riavvio.");
        pinned_button(root, B_MAIN, NULL, "Riavvia ora", mflow_restart_cb, NULL);
    } else {
        lv_obj_t *box = plain(root);
        lv_obj_set_pos(box, 0, TITLE_H);
        lv_obj_set_size(box, LCD_H_RES, PAGE_H - TITLE_H - PIN_H);
        lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(box, GAP_M, 0);
        lv_obj_t *n = lbl(box, &lv_font_montserrat_18, &theme_st_text);
        lv_label_set_text(n, cat->area[s_mf.area].name);
        s_mf.pct = lbl(box, &lv_font_montserrat_48, &theme_st_text);
        s_mf.bar = lv_bar_create(box);
        lv_obj_set_size(s_mf.bar, 200, 10);
        lv_obj_set_style_bg_color(s_mf.bar, c->line, 0);
        lv_obj_set_style_bg_opa(s_mf.bar, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(s_mf.bar, c->accent, LV_PART_INDICATOR);
        s_mf.done = lbl(box, &lv_font_montserrat_14, &theme_st_text);
        s_mf.eta = lbl(box, &lv_font_montserrat_12, &theme_st_muted);
        mflow_progress();
        pinned_button(root, B_SOFT, NULL, "Annulla", mflow_back_cb, NULL);
    }
}

static void mflow_tick(void)
{
    if (s_dlg) return;
    ov_mapnet_state_t st = ov_mapnet_state();
    if (st == OV_MAPNET_READY && s_mf.step == MF_NET) {
        s_mf.step = MF_CONT;
        const ov_mapdl_index_t *ix = ov_mapnet_index();
        const char *cut = strrchr(s_mf.want, '/');
        for (int i = 0; cut && i < ix->n; i++)
            if (strlen(ix->country[i].path) == (size_t)(cut - s_mf.want) && !strncmp(ix->country[i].path, s_mf.want, cut - s_mf.want)) {
                snprintf(s_mf.cont, sizeof s_mf.cont, "%.*s", (int)strcspn(s_mf.want, "/"), s_mf.want);
                s_mf.country = i;
                s_mf.step = MF_REG;
                ov_mapnet_open(i);
                break;
            }
        rebuild_top();
    } else if (st == OV_MAPNET_READY && s_mf.step == MF_REG && s_mf.want[0]) {
        const ov_mapdl_catalog_t *cat = ov_mapnet_catalog();
        for (int i = 0; i < cat->n_areas; i++)
            if (!strcmp(cat->area[i].path, s_mf.want)) {
                s_mf.area = i;
                s_mf.step = MF_CONFIRM;
            }
        s_mf.want[0] = 0;
        rebuild_top();
    } else if (st != s_mf.shown) {
        rebuild_top();
    } else if (st == OV_MAPNET_DOWNLOADING && s_mf.step == MF_DL) {
        mflow_progress();
    }
}

/* ---- the list of what is on the card ---- */

static void maps_add_async(void *u) { (void)u; mflow_open(NULL); }
static void maps_add_cb(lv_event_t *e) { (void)e; lv_async_call(maps_add_async, NULL); }

static void map_item_tap_async(void *u)
{
    int i = (int)(intptr_t)u;
    if (i >= s_mitems_n || !(s_mitems[i].outdated || s_mitems[i].partial)) return;
    char area[72];
    const char *from = s_mitems[i].path + strlen(MAPS_ROOT) + 1, *to = strrchr(from, '/');
    if (!to || to - from >= (int)sizeof area) return;
    snprintf(area, sizeof area, "%.*s", (int)(to - from), from);
    mflow_open(area);
}
static void map_item_tap(int i) { lv_async_call(map_item_tap_async, (void *)(intptr_t)i); }

static void map_item_del_ok(int i)
{
    if (i >= s_mitems_n) return;
    if (ov_mapnet_busy()) { ui_toast(ov_tr("Il download si sta fermando. Riprova tra poco.")); return; }
    if (s_mitems[i].partial) ov_mapdl_discard(s_mitems[i].path);
    else if (!ov_mapdl_remove(s_mitems[i].path)) ui_toast(ov_tr("Non riesco a eliminarla"));
    rebuild_top();
}
static void map_item_del_async(void *u)
{
    int i = (int)(intptr_t)u;
    if (i >= s_mitems_n) return;
    if (s_mitems[i].partial) confirm("Eliminare il download?", "Quello che era gi\xC3\xA0 arrivato viene cancellato.", "Elimina", true, map_item_del_ok, i);
    else confirm("Eliminare la mappa?", "Lo spazio in memoria si libera al prossimo riavvio.", "Elimina", true, map_item_del_ok, i);
}
static void map_item_del(int i) { lv_async_call(map_item_del_async, (void *)(intptr_t)i); }

static void maps_build(lv_obj_t *root, int arg)
{
    (void)arg;
    s_ud_n = 0;
    title_bar(root, "Gestisci mappe");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H - PIN_H);
    pinned_button(root, B_MAIN, &ov_icon_plus_22, "Aggiungi", maps_add_cb, NULL);
    mitems_scan();
    uint64_t used = 0;
    lv_obj_t *first = NULL;
    for (int i = 0; i < s_mitems_n; i++) {
        mapitem_t *m = &s_mitems[i];
        char sub[96], size[24];
        const char *file = base_of(m->path);
        bool here = false;
        for (int k = 0, n = m->unused ? 0 : mapview_map_count(); k < n && !here; k++) {
            char open[64];
            uint32_t kb;
            bool h;
            if (!mapview_map_info(k, open, sizeof open, &kb, &h)) break;
            here = h && !strcasecmp(open, file);
        }
        size_text(size, sizeof size, (uint64_t)m->kb * 1024);
        if (m->partial) snprintf(sub, sizeof sub, "%s \xC2\xB7 %s", ov_tr("Download interrotto"), size);
        else if (m->unused) snprintf(sub, sizeof sub, "%s \xC2\xB7 %s", size, ov_tr("Non usata"));
        else if (m->outdated) snprintf(sub, sizeof sub, "%s", "Aggiornamento disponibile");
        else snprintf(sub, sizeof sub, here ? "%s \xC2\xB7 %s" : "%s", size, ov_tr("Sei qui"));
        used += (uint64_t)m->kb * 1024;
        lv_obj_t *scr;
        lv_obj_t *card = swipe_row(list, 54, map_item_tap, map_item_del, i, &scr);
        img(card, &ov_icon_map_17, theme_colors()->muted);
        lv_obj_t *sl = card_text(card, m->name, sub, NULL);
        if (m->outdated) lv_obj_set_style_text_color(sl, theme_colors()->accent, 0);
        if (!first) first = scr;
    }
    if (!s_mitems_n) note(list, "Nessuna mappa disponibile");
    char a[24], b[24], t[64];
    uint64_t space = ov_mapnet_free();
    size_text(a, sizeof a, used);
    size_text(b, sizeof b, space);
    lv_obj_t *bar = lv_bar_create(list);
    lv_obj_set_size(bar, LV_PCT(100), 6);
    lv_obj_set_style_margin_top(bar, 8, 0);
    lv_obj_set_style_bg_color(bar, theme_colors()->line, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bar, theme_colors()->accent, LV_PART_INDICATOR);
    lv_bar_set_value(bar, used + space ? (int)(used * 100 / (used + space)) : 0, LV_ANIM_OFF);
    snprintf(t, sizeof t, ov_tr("Occupato %s  \xC2\xB7  Liberi %s"), a, b);
    note(list, t);
    info(root, "Scorri una mappa verso sinistra per eliminarla. Puoi anche inviare i file dal telefono (Ricevi dal telefono) o copiarli in openvelo/maps dal computer.");
    if (first) hint_start(first);
}
