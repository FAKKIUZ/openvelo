/* openvelo: Settings > System > "Aggiornamento": looks for a newer release over Wi-Fi and downloads it
 * (docs/adr/010-self-update.md). Included by ov_pages.c after ov_mappages.inc. SPDX-License-Identifier: GPL-3.0-or-later */

static struct {
    bool getting;                  /* "Scarica" was pressed: an error is one of the download */
    bool low;                      /* "Installa" was pressed with too little battery */
    bool installing;
    ov_mapnet_state_t shown;
    lv_obj_t *pct, *bar, *done;
} s_uf;

static void uflow_build(lv_obj_t *root, int arg);

static void uflow_cancel_ok(int unused)
{
    (void)unused;
    ov_mapnet_cancel();
    s_uf.getting = false;
    rebuild_top();
}

static void uflow_back_async(void *u)
{
    (void)u;
    if (s_dlg || s_uf.installing || !s_depth || s_st[s_depth - 1].build != uflow_build) return;
    if (ov_mapnet_state() == OV_MAPNET_DOWNLOADING)
        confirm("Fermare il download?", "Potrai riprenderlo dal punto in cui era.", "Ferma", true, uflow_cancel_ok, 0);
    else pop();
}
static void uflow_back_cb(lv_event_t *e) { (void)e; lv_async_call(uflow_back_async, NULL); }

static void uflow_get_async(void *u)
{
    (void)u;
    s_uf.getting = true;
    ov_mapnet_update_get();
    rebuild_top();
}
static void uflow_get_cb(lv_event_t *e) { (void)e; lv_async_call(uflow_get_async, NULL); }

static void uflow_retry_async(void *u)
{
    (void)u;
    s_uf.getting = false;
    ov_mapnet_stop();
    ov_mapnet_update_start();
    rebuild_top();
}
static void uflow_retry_cb(lv_event_t *e) { (void)e; lv_async_call(uflow_retry_async, NULL); }

/* from a timer, not from the button: "Installo..." has to be on the display before the interface stops */
static void uflow_install_go(lv_timer_t *t)
{
    (void)t;
    if (!ov_mapnet_update_install()) {
        s_uf.installing = false;
        rebuild_top();
    }
}

static void uflow_install_async(void *u)
{
    (void)u;
    if (s_uf.installing || !s_depth || s_st[s_depth - 1].build != uflow_build) return;
    if (ride_recording()) { ui_toast(ov_tr("Finisci prima la corsa")); return; }
    s_uf.low = !ui_power_ok_for_update();
    s_uf.installing = !s_uf.low;
    rebuild_top();
    if (s_uf.installing) lv_timer_set_repeat_count(lv_timer_create(uflow_install_go, 800, NULL), 1);
}
static void uflow_install_cb(lv_event_t *e) { (void)e; lv_async_call(uflow_install_async, NULL); }

static void uflow_progress(void)
{
    uint32_t done, total;
    ov_mapnet_progress(&done, &total);
    int pct = total ? (int)((uint64_t)done * 100 / total) : 0;
    double mb = ov_mapnet_update()->file.size / (double)(1 << 20);
    char t[48];
    lv_label_set_text_fmt(s_uf.pct, "%d%%", pct);
    lv_bar_set_value(s_uf.bar, pct, LV_ANIM_OFF);
    snprintf(t, sizeof t, ov_tr("%.1f di %.1f MB"), total ? mb * done / total : 0, mb);
    lv_label_set_text(s_uf.done, t);
}

static void uflow_news(lv_obj_t *root, const ov_update_t *u)
{
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H - PIN_H);
    char t[48], size[24];
    snprintf(t, sizeof t, ov_tr("Versione %s"), u->version);
    snprintf(size, sizeof size, "%.1f MB", u->file.size / (double)(1 << 20));
    val_row(list, t, NULL, size, NULL, NULL);
    lv_obj_t *card = plain(list);
    lv_obj_set_size(card, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_radius(card, R_ROW, 0);
    lv_obj_set_style_bg_color(card, theme_colors()->panel, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(card, PAD_H, 0);
    lv_obj_set_style_pad_ver(card, 10, 0);
    lv_obj_set_style_pad_row(card, GAP_S, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *h = lbl(card, &lv_font_montserrat_14, &theme_st_text);
    lv_label_set_text(h, "Cosa c'\xC3\xA8 di nuovo");
    lv_obj_t *n = lbl(card, &lv_font_montserrat_12, &theme_st_text);
    lv_obj_set_width(n, LV_PCT(100));
    lv_label_set_long_mode(n, LV_LABEL_LONG_WRAP);
    language_t lang = l10n_current();
    lv_label_set_text(n, lang == LANG_IT && u->notes_it[0] ? u->notes_it : lang == LANG_RU && u->notes_ru[0] ? u->notes_ru : u->notes_en);
    pinned_button(root, B_MAIN, NULL, "Scarica", uflow_get_cb, NULL);
}

static void uflow_build(lv_obj_t *root, int arg)
{
    (void)arg;
    ov_mapnet_state_t st = s_uf.shown = ov_mapnet_state();
    const ov_update_t *u = ov_mapnet_update();
    const theme_colors_t *c = theme_colors();
    char t[200];
    title_bar(root, "Aggiornamento");
    lv_obj_t *bar = lv_obj_get_child(root, 0);
    lv_obj_remove_event(bar, 0);   /* back asks first while a download runs */
    lv_obj_add_event_cb(bar, uflow_back_cb, LV_EVENT_CLICKED, NULL);

    if (s_uf.installing) {
        mflow_message(root, NULL, c->muted, "Installo...", "Non spegnere il dispositivo e non premere i tasti. Lo schermo pu\xC3\xB2 restare fermo per un minuto.");
    } else if (st == OV_MAPNET_DONE && s_uf.low) {
        mflow_message(root, &ov_icon_warn_32, c->muted, "Batteria scarica", "Per installare serve almeno il 40%. Collega il caricatore e riprova.");
        pinned_button(root, B_MAIN, NULL, "Installa", uflow_install_cb, NULL);
    } else if (st == OV_MAPNET_NO_WIFI) {
        mflow_message(root, &ov_icon_wifi_22, c->muted, "Nessuna rete",
                      "Non trovo una rete Wi-Fi salvata qui vicino. Aggiungine una, oppure avvicinati a una che conosci.");
        pinned_button(root, B_MAIN, NULL, "Reti Wi-Fi", mflow_nets_cb, NULL);
    } else if (st == OV_MAPNET_ERROR) {
        ov_mapdl_err_t e = ov_mapnet_error();
        if (e == OV_MAPDL_DISK) mflow_message(root, &ov_icon_warn_32, c->muted, "Non riesco a salvare", "Controlla che ci sia spazio disponibile.");
        else if (e == OV_MAPDL_BAD) mflow_message(root, &ov_icon_warn_32, c->muted, "File non valido", "L'aggiornamento non ha passato i controlli. Non \xC3\xA8 stato installato niente.");
        else if (e == OV_MAPDL_CARD) mflow_message(root, &ov_icon_warn_32, c->muted, storage_text(), ov_store_ready() ? "Riprova. Se succede ancora, riavvia il dispositivo." : NULL);
        else if (e == OV_MAPDL_BUSY) mflow_message(root, &ov_icon_wifi_22, c->muted, "Wi-Fi occupato, riprova tra poco", NULL);
        else mflow_message(root, &ov_icon_warn_32, c->muted, "Connessione persa",
                           s_uf.getting ? "Controlla il Wi-Fi e riprova. Il download riprende da dove era arrivato." : "Controlla il Wi-Fi e riprova.");
        pinned_button(root, B_MAIN, &ov_icon_refresh_22, "Riprova", uflow_retry_cb, NULL);
    } else if (st == OV_MAPNET_READY && !ov_mapnet_update_newer()) {
        mflow_message(root, &ov_icon_check_32, theme_status(TS_GREEN), "Hai l'ultima versione", esp_app_get_description()->version);
    } else if (st == OV_MAPNET_READY) {
        uflow_news(root, u);
    } else if (st == OV_MAPNET_DONE) {
        snprintf(t, sizeof t, ov_tr("Versione %s\nDura circa un minuto e il dispositivo si riavvia da solo. Non spegnerlo fino alla fine."), u->version);
        mflow_message(root, NULL, c->muted, "Pronto da installare", t);
        pinned_button(root, B_MAIN, NULL, "Installa", uflow_install_cb, NULL);
    } else if (st == OV_MAPNET_DOWNLOADING) {
        lv_obj_t *box = plain(root);
        lv_obj_set_pos(box, 0, TITLE_H);
        lv_obj_set_size(box, LCD_H_RES, PAGE_H - TITLE_H - PIN_H);
        lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(box, GAP_M, 0);
        lv_obj_t *n = lbl(box, &lv_font_montserrat_18, &theme_st_text);
        snprintf(t, sizeof t, ov_tr("Versione %s"), u->version);
        lv_label_set_text(n, t);
        s_uf.pct = lbl(box, &lv_font_montserrat_48, &theme_st_text);
        s_uf.bar = lv_bar_create(box);
        lv_obj_set_size(s_uf.bar, 200, 10);
        lv_obj_set_style_bg_color(s_uf.bar, c->line, 0);
        lv_obj_set_style_bg_opa(s_uf.bar, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(s_uf.bar, c->accent, LV_PART_INDICATOR);
        s_uf.done = lbl(box, &lv_font_montserrat_12, &theme_st_muted);
        uflow_progress();
        pinned_button(root, B_SOFT, NULL, "Annulla", uflow_back_cb, NULL);
    } else {
        mflow_message(root, &ov_icon_wifi_22, c->accent, "Cerco aggiornamenti", ov_mapnet_ssid());
        pinned_button(root, B_SOFT, NULL, "Annulla", uflow_back_cb, NULL);
    }
}

static void uflow_tick(void)
{
    if (s_dlg || s_uf.installing) return;
    ov_mapnet_state_t st = ov_mapnet_state();
    if (st != s_uf.shown) rebuild_top();
    else if (st == OV_MAPNET_DOWNLOADING) uflow_progress();
}

static void uflow_close(void)
{
    if (s_in_rebuild) return;
    ov_mapnet_stop();
}

static void uflow_open_async(void *u)
{
    (void)u;
    if (!wifi_gate()) return;
    memset(&s_uf, 0, sizeof s_uf);
    ov_mapnet_update_start();
    push(uflow_build, 0, uflow_tick, uflow_close);
}
static void uflow_open_cb(lv_event_t *e) { (void)e; lv_async_call(uflow_open_async, NULL); }

static void update_build(lv_obj_t *root, int arg)
{
    (void)arg;
    title_bar(root, "Aggiornamento");
    lv_obj_t *list = list_area(root, TITLE_H, PAGE_H - TITLE_H - PIN_H);
    val_row(list, "Versione installata", NULL, esp_app_get_description()->version, NULL, NULL);
    char v[OV_NEWVER_LEN];
    if (ov_newver_available(esp_app_get_description()->version, v)) val_row(list, "Nuova versione", NULL, v, NULL, NULL);
    note(list, "Serve una rete Wi-Fi salvata. Non si installa niente senza chiedertelo. Percorsi, corse e impostazioni restano nella memoria.");
    pinned_button(root, B_MAIN, NULL, "Cerca aggiornamenti", uflow_open_cb, NULL);
}
