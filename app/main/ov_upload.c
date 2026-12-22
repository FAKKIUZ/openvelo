/* openvelo: see ov_upload.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_wifi.h"
#include "ov_clock.h"
#include "ov_form.h"
#include "ov_recover.h"
#include "ov_store.h"
#include "ov_upload.h"
#include "ov_mapdl.h"
#include "ov_upload_name.h"
#include "route.h"
#include "tracklog.h"
#include "wifi_aid.h"

#define MAX_FILE   (4u << 20)
#define CHUNK      2048
#define PART_FILE  OV_ROUTES_DIR "/upload.part"

static const char *TAG = "upload";
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static ov_upload_info_t s_info;
static volatile bool s_stop, s_running, s_leaving;
static ov_upload_profile_t s_profile;
static bool s_profile_new;
static ov_upload_wifi_t s_wifi;
static bool s_wifi_new;

static const char k_page[] =
    "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width'>"
    "<title>OpenVelo</title><body style='font:18px sans-serif;margin:24px'><h2>Le tue corse</h2>"
    "<p>Tocca una corsa per scaricare il file .fit.</p><div id=r>...</div><hr><h2>Invia un percorso</h2>"
    "<input type=file id=f accept='.gpx'><p><button id=b style='font:18px sans-serif;padding:10px 24px'>Invia</button>"
    "<p id=m></p><hr><h2>Invia una mappa</h2><p>File .map, .ovroads o .ovtowns. Riavvia il dispositivo dopo l'invio.</p>"
    "<input type=file id=g accept='.map,.ovroads,.ovtowns'><p><button id=h style='font:18px sans-serif;padding:10px 24px'>Invia la mappa</button>"
    "<p id=q></p><hr><h2>Nomi</h2><p>Lascia vuoto per non cambiare.</p>"
    "<p>Il tuo nome<br><input id=n maxlength=23 style='font:18px sans-serif;width:90%'></p>"
    "<div id=k></div><p><button id=c style='font:18px sans-serif;padding:10px 24px'>Salva i nomi</button><p id=o></p>"
    "<hr><h2>Rete Wi-Fi</h2><p>Per aggiornare ora e GPS da casa. Il dispositivo la ricorda.</p>"
    "<p>Nome della rete<br><input id=s maxlength=32 style='font:18px sans-serif;width:90%'></p>"
    "<p>Password<br><input id=w maxlength=64 style='font:18px sans-serif;width:90%'></p>"
    "<p><button id=d style='font:18px sans-serif;padding:10px 24px'>Salva la rete</button><p id=e></p>"
    "<script>function field(t,id){k.insertAdjacentHTML('beforeend','<p>'+t+'<br><input id='+id+' maxlength=23 style=\"font:18px sans-serif;width:90%\"></p>')}"
    "for(let i=0;i<6;i++)field('Bici '+(i+1),'b'+i);for(let i=0;i<8;i++)field('Attivit&agrave; '+(i+1),'a'+i);"
    "async function send(url,body,out){out.textContent='Invio...';try{const r=await fetch(url,{method:'POST',body});"
    "out.textContent=await r.text()}catch(x){out.textContent='Invio non riuscito'}}"
    "b.onclick=()=>{const x=f.files[0];if(!x){m.textContent='Scegli un file GPX';return}"
    "send('/upload?t='+Math.floor(Date.now()/1000)+'&name='+encodeURIComponent(x.name),x,m)};"
    "h.onclick=()=>{const x=g.files[0];if(!x){q.textContent='Scegli un file';return}"
    "send('/map?name='+encodeURIComponent(x.name),x,q)};"
    "c.onclick=()=>{const p=new URLSearchParams();if(n.value)p.set('name',n.value);"
    "for(const x of k.querySelectorAll('input'))if(x.value)p.set(x.id,x.value);send('/profile',p.toString(),o)};"
    "d.onclick=()=>{const p=new URLSearchParams();p.set('ssid',s.value);p.set('pass',w.value);send('/wifi',p.toString(),e)};"
    "fetch('/rides').then(x=>x.text()).then(t=>{r.innerHTML=t||'Nessuna corsa'}).catch(()=>{r.textContent='Elenco non disponibile'})</script>";

static void message(const char *text)
{
    taskENTER_CRITICAL(&s_mux);
    snprintf(s_info.message, sizeof s_info.message, "%s", text);
    taskEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG, "%s (internal RAM free %u, lowest %u)", text, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
}

void ov_upload_info(ov_upload_info_t *out)
{
    taskENTER_CRITICAL(&s_mux);
    *out = s_info;
    taskEXIT_CRITICAL(&s_mux);
}

static esp_err_t page_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_sendstr(req, k_page);
}

static esp_err_t refuse(httpd_req_t *req, const char *status, const char *text)
{
    message(text);
    httpd_resp_set_status(req, status);
    httpd_resp_sendstr(req, text);
    return ESP_FAIL;                /* closes the connection: the body may be half read */
}

/* body of the request -> PART_FILE; false when it is not a complete GPX */
static bool receive(httpd_req_t *req, char *buf)
{
    FILE *f = fopen(PART_FILE, "wb");
    if (!f) return false;
    size_t left = req->content_len, got = 0;
    bool ok = true, gpx = false;
    int timeouts = 0;
    while (ok && left && !s_stop) {
        int n = httpd_req_recv(req, buf, left < CHUNK ? left : CHUNK);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 4) continue;
        if (n <= 0) { ok = false; break; }
        buf[n] = 0;
        if (got < CHUNK && strstr(buf, "<gpx")) gpx = true;
        ok = fwrite(buf, 1, (size_t)n, f) == (size_t)n;
        left -= (size_t)n;
        got += (size_t)n;
    }
    if (fclose(f) != 0) ok = false;
    return ok && !left && gpx;
}

bool ov_upload_take_profile(ov_upload_profile_t *out)
{
    taskENTER_CRITICAL(&s_mux);
    bool is_new = s_profile_new;
    if (is_new) {
        *out = s_profile;
        s_profile_new = false;
    }
    taskEXIT_CRITICAL(&s_mux);
    return is_new;
}

/* names from the phone: a small URL-encoded form, kept until the screen task takes it */
static esp_err_t profile_post(httpd_req_t *req)
{
    if (!req->content_len || req->content_len > 1024) return refuse(req, "413 Too Large", "Testo troppo lungo");
    char body[1025];
    size_t got = 0;
    int timeouts = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, body + got, req->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 4) continue;
        if (n <= 0) return refuse(req, "400 Bad Request", "Invio non riuscito");
        got += (size_t)n;
    }
    body[got] = 0;
    ov_upload_profile_t p;
    memset(&p, 0, sizeof p);
    bool any = ov_form_get(body, "name", p.name, sizeof p.name);
    for (int i = 0; i < OV_UPLOAD_BIKES; i++) {
        char key[4] = { 'b', (char)('0' + i), 0 };
        if (ov_form_get(body, key, p.bike[i], sizeof p.bike[i])) any = true;
    }
    for (int i = 0; i < OV_UPLOAD_ACTS; i++) {
        char key[4] = { 'a', (char)('0' + i), 0 };
        if (ov_form_get(body, key, p.activity[i], sizeof p.activity[i])) any = true;
    }
    if (!any) {
        message("Nessun nome da salvare");
        return httpd_resp_sendstr(req, "Niente da salvare");
    }
    taskENTER_CRITICAL(&s_mux);
    /* a second send before the screen took the first one keeps both */
    if (s_profile_new) {
        if (!p.name[0]) memcpy(p.name, s_profile.name, sizeof p.name);
        for (int i = 0; i < OV_UPLOAD_BIKES; i++) if (!p.bike[i][0]) memcpy(p.bike[i], s_profile.bike[i], sizeof p.bike[i]);
        for (int i = 0; i < OV_UPLOAD_ACTS; i++) if (!p.activity[i][0]) memcpy(p.activity[i], s_profile.activity[i], sizeof p.activity[i]);
    }
    s_profile = p;
    s_profile_new = true;
    taskEXIT_CRITICAL(&s_mux);
    message("Nomi ricevuti");
    return httpd_resp_sendstr(req, "Nomi salvati sul dispositivo");
}

bool ov_upload_take_wifi(ov_upload_wifi_t *out)
{
    taskENTER_CRITICAL(&s_mux);
    bool is_new = s_wifi_new;
    if (is_new) {
        *out = s_wifi;
        s_wifi_new = false;
    }
    taskEXIT_CRITICAL(&s_mux);
    return is_new;
}

/* a router's name and password from the phone page, kept until the screen task takes them */
static esp_err_t wifi_post(httpd_req_t *req)
{
    if (!req->content_len || req->content_len > 512) return refuse(req, "413 Too Large", "Testo troppo lungo");
    char body[513];
    size_t got = 0;
    int timeouts = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, body + got, req->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 4) continue;
        if (n <= 0) return refuse(req, "400 Bad Request", "Invio non riuscito");
        got += (size_t)n;
    }
    body[got] = 0;
    ov_upload_wifi_t w;
    memset(&w, 0, sizeof w);
    if (!ov_form_get(body, "ssid", w.ssid, sizeof w.ssid)) return httpd_resp_sendstr(req, "Scrivi il nome della rete");
    ov_form_get(body, "pass", w.pass, sizeof w.pass);   /* empty = open network */
    taskENTER_CRITICAL(&s_mux);
    s_wifi = w;
    s_wifi_new = true;
    taskEXIT_CRITICAL(&s_mux);
    memset(body, 0, sizeof body);
    message("Rete ricevuta");
    return httpd_resp_sendstr(req, "Rete salvata sul dispositivo");
}

static esp_err_t upload_post(httpd_req_t *req)
{
    if (!req->content_len || req->content_len > MAX_FILE) return refuse(req, "413 Too Large", "File troppo grande (max 4 MB)");
    if (!ov_store_dir(OV_ROUTES_DIR)) return refuse(req, "500 Internal Server Error", "Memoria del dispositivo non scrivibile");
    char query[288] = "", sent[200] = "", stamp[16] = "", base[ROUTE_NAME_MAX - 8];
    httpd_req_get_url_query_str(req, query, sizeof query);
    httpd_query_key_value(query, "name", sent, sizeof sent);
    ov_upload_name(sent, base, sizeof base);
    if (httpd_query_key_value(query, "t", stamp, sizeof stamp) == ESP_OK) ov_clock_from_phone(strtoul(stamp, NULL, 10));

    message("Ricevo il percorso...");
    char *buf = malloc(CHUNK + 1);
    bool ok = buf && receive(req, buf);
    free(buf);
    if (!ok) {
        unlink(PART_FILE);
        return refuse(req, "400 Bad Request", "Non e' un file GPX completo");
    }
    /* never replace a route that is already there */
    char name[ROUTE_NAME_MAX], path[ROUTE_PATH_MAX];
    struct stat st;
    ok = false;
    for (int i = 1; i < 100 && !ok; i++) {
        if (i == 1) snprintf(name, sizeof name, "%s.gpx", base);
        else snprintf(name, sizeof name, "%s-%d.gpx", base, i);
        snprintf(path, sizeof path, ROUTE_DIR "/%s", name);
        ok = stat(path, &st) != 0 && rename(PART_FILE, path) == 0;
    }
    if (!ok) {
        unlink(PART_FILE);
        return refuse(req, "500 Internal Server Error", "Salvataggio non riuscito");
    }
    taskENTER_CRITICAL(&s_mux);
    snprintf(s_info.received, sizeof s_info.received, "%s", name);
    taskEXIT_CRITICAL(&s_mux);
    message("Percorso ricevuto");
    return httpd_resp_sendstr(req, "Percorso ricevuto dal dispositivo");
}

/* a map file for the card: openvelo/maps/<name>, only the three kinds the firmware reads */
#define MAP_DIR   OV_ROOT "/maps"
#define MAP_PART  MAP_DIR "/upload.part"
#define MAP_CHUNK 8192
static bool map_name_ok(const char *n)
{
    size_t len = strlen(n);
    if (len < 5 || len > 40) return false;
    for (size_t i = 0; i < len; i++) {
        char c = n[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')) return false;
    }
    if (n[0] == '.') return false;
    const char *dot = strrchr(n, '.');
    return dot && (!strcasecmp(dot, ".map") || !strcasecmp(dot, ".ovroads") || !strcasecmp(dot, ".ovtowns"));
}

/* Where `name` goes. A loose file with that name is replaced where it is, if loose files of that name are read first. */
static bool map_dest(const char *name, char *path, size_t size)
{
    char sub[64];
    struct stat st;
    snprintf(path, size, MAP_DIR "/%s", name);
    ov_upload_map_dir(name, sub, sizeof sub);
    if (!sub[0] || (ov_upload_loose_first(name) && stat(path, &st) == 0)) return true;
    for (char *p = sub;; p++) {   /* every level of the folder */
        if (*p && *p != '/') continue;
        char c = *p;
        *p = 0;
        snprintf(path, size, MAP_DIR "/%s", sub);
        if (!ov_store_dir(path)) return false;
        *p = c;
        if (!c) break;
    }
    snprintf(path, size, MAP_DIR "/%s/%s", sub, name);
    return true;
}

static esp_err_t map_post(httpd_req_t *req)
{
    char query[128] = "", name[64] = "";
    httpd_req_get_url_query_str(req, query, sizeof query);
    httpd_query_key_value(query, "name", name, sizeof name);
    if (!map_name_ok(name)) return refuse(req, "400 Bad Request", "Nome non valido: serve .map, .ovroads o .ovtowns");
    if (!req->content_len) return refuse(req, "400 Bad Request", "File vuoto");
    if (!ov_store_dir(MAP_DIR)) return refuse(req, "500 Internal Server Error", "Memoria del dispositivo non scrivibile");
    uint8_t *buf = heap_caps_malloc(MAP_CHUNK, MALLOC_CAP_SPIRAM);
    FILE *f = buf ? fopen(MAP_PART, "wb") : NULL;
    if (!f) { free(buf); return refuse(req, "500 Internal Server Error", "Memoria insufficiente"); }
    size_t left = req->content_len, done = 0, shown = 0;
    bool ok = true;
    int timeouts = 0;
    while (ok && left && !s_stop) {
        int n = httpd_req_recv(req, (char *)buf, left < MAP_CHUNK ? left : MAP_CHUNK);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 20) continue;
        if (n <= 0) { ok = false; break; }
        timeouts = 0;
        ok = fwrite(buf, 1, (size_t)n, f) == (size_t)n;
        left -= (size_t)n;
        done += (size_t)n;
        if (done - shown >= (1u << 20)) {
            char t[40];
            shown = done;
            snprintf(t, sizeof t, "Ricevo la mappa: %u di %u MB", (unsigned)(done >> 20), (unsigned)(req->content_len >> 20));
            message(t);
        }
    }
    free(buf);
    if (fclose(f) != 0) ok = false;
    char path[160];
    if (!ok || left || !map_dest(name, path, sizeof path) || !ov_mapdl_stage(MAP_PART, path)) {
        unlink(MAP_PART);
        return refuse(req, "400 Bad Request", "Mappa non ricevuta: riprova");
    }
    message("Mappa ricevuta: riavvia il dispositivo");
    return httpd_resp_sendstr(req, "Mappa ricevuta. Riavvia il dispositivo per usarla");
}

/* the rides on the card, newest first (the names are date and time) */
#define MAX_LISTED 200
#define NAME_LEN   44
static int newer_first(const void *a, const void *b) { return strcmp((const char *)b, (const char *)a); }

static esp_err_t rides_get(httpd_req_t *req)
{
    char (*names)[NAME_LEN] = malloc(MAX_LISTED * NAME_LEN);
    if (!names) return refuse(req, "500 Internal Server Error", "Memoria insufficiente");
    int n = 0;
    DIR *d = opendir(TRACKLOG_DIR);
    struct dirent *e;
    while (d && n < MAX_LISTED && (e = readdir(d)) != NULL)
        if (ov_ride_file_ok(e->d_name)) snprintf(names[n++], NAME_LEN, "%.43s", e->d_name);
    if (d) closedir(d);
    qsort(names, (size_t)n, NAME_LEN, newer_first);
    httpd_resp_set_type(req, "text/html");
    for (int i = 0; i < n; i++) {
        char path[128], label[48], row[256];
        struct stat st;
        snprintf(path, sizeof path, TRACKLOG_DIR "/%s", names[i]);
        if (stat(path, &st) != 0 || ov_recover_is_open(path)) continue;   /* the ride being written */
        ov_ride_label(names[i], label, sizeof label);
        snprintf(row, sizeof row, "<p><a href='/ride?f=%s' download='%s'>%s</a> &middot; %ld kB",
                 names[i], names[i], label, (long)((st.st_size + 1023) / 1024));
        if (httpd_resp_sendstr_chunk(req, row) != ESP_OK) break;
    }
    free(names);
    return httpd_resp_sendstr_chunk(req, NULL);
}

static esp_err_t ride_get(httpd_req_t *req)
{
    char query[96] = "", name[NAME_LEN] = "", path[128], disp[80];
    httpd_req_get_url_query_str(req, query, sizeof query);
    if (httpd_query_key_value(query, "f", name, sizeof name) != ESP_OK || !ov_ride_file_ok(name))
        return refuse(req, "404 Not Found", "Corsa non trovata");
    snprintf(path, sizeof path, TRACKLOG_DIR "/%s", name);
    FILE *f = ov_recover_is_open(path) ? NULL : fopen(path, "rb");
    char *buf = f ? malloc(CHUNK) : NULL;
    if (!buf) {
        if (f) fclose(f);
        return refuse(req, "404 Not Found", "Corsa non trovata");
    }
    snprintf(disp, sizeof disp, "attachment; filename=\"%s\"", name);
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Content-Disposition", disp);
    message("Invio una corsa...");
    esp_err_t err = ESP_OK;
    size_t got;
    while (err == ESP_OK && !s_stop && (got = fread(buf, 1, CHUNK, f)) > 0)
        err = httpd_resp_send_chunk(req, buf, (ssize_t)got);
    bool whole = err == ESP_OK && !s_stop && !ferror(f);
    fclose(f);
    free(buf);
    message(whole ? "Corsa inviata" : "Invio non riuscito");
    if (!whole) return ESP_FAIL;   /* no final chunk: the phone sees a broken download, not a short file */
    return httpd_resp_send_chunk(req, NULL, 0);
}

/* a phone joins or leaves the network: said on the screen */
static void ap_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base; (void)data;
    if (id == WIFI_EVENT_AP_STACONNECTED) message("Dispositivo connesso");
    else if (id == WIFI_EVENT_AP_STADISCONNECTED) message("In attesa del telefono");
}

static void worker(void *arg)
{
    bool own_loop = false, initialized = false, started = false;
    esp_netif_t *netif = NULL;
    httpd_handle_t server = NULL;
    esp_event_handler_instance_t ev_inst = NULL;
    esp_err_t err = esp_netif_init();
#define TRY(expr) do { err = (expr); if (err != ESP_OK) goto done; } while (0)
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) goto done;
    err = esp_event_loop_create_default();
    if (err == ESP_OK) own_loop = true;
    else if (err != ESP_ERR_INVALID_STATE) goto done;
    netif = esp_netif_create_default_wifi_ap();
    if (!netif) { err = ESP_ERR_NO_MEM; goto done; }
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    TRY(esp_wifi_init(&init));
    initialized = true;
    /* Wi-Fi driver must not modify the vendor's saved Wi-Fi settings. */
    TRY(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    TRY(esp_wifi_set_mode(WIFI_MODE_AP));
    wifi_config_t cfg = { 0 };
    ov_upload_info_t info;
    ov_upload_info(&info);
    memcpy(cfg.ap.ssid, info.ssid, strlen(info.ssid));
    memcpy(cfg.ap.password, info.password, strlen(info.password));
    cfg.ap.ssid_len = (uint8_t)strlen(info.ssid);
    cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    cfg.ap.max_connection = 1;
    cfg.ap.channel = 6;
    TRY(esp_wifi_set_config(WIFI_IF_AP, &cfg));
    TRY(esp_wifi_start());
    started = true;
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, ap_event, NULL, &ev_inst);
    httpd_config_t http = HTTPD_DEFAULT_CONFIG();
    http.stack_size = 6144;
    http.max_open_sockets = 3;     /* every socket costs internal RAM, which is what the radio runs out of */
    http.lru_purge_enable = true;
    TRY(httpd_start(&server, &http));
    static const httpd_uri_t get = { .uri = "/", .method = HTTP_GET, .handler = page_get };
    static const httpd_uri_t post = { .uri = "/upload", .method = HTTP_POST, .handler = upload_post };
    TRY(httpd_register_uri_handler(server, &get));
    static const httpd_uri_t wifi = { .uri = "/wifi", .method = HTTP_POST, .handler = wifi_post };
    static const httpd_uri_t prof = { .uri = "/profile", .method = HTTP_POST, .handler = profile_post };
    static const httpd_uri_t mapu = { .uri = "/map", .method = HTTP_POST, .handler = map_post };
    TRY(httpd_register_uri_handler(server, &post));
    TRY(httpd_register_uri_handler(server, &mapu));
    TRY(httpd_register_uri_handler(server, &prof));
    TRY(httpd_register_uri_handler(server, &wifi));
    static const httpd_uri_t list = { .uri = "/rides", .method = HTTP_GET, .handler = rides_get };
    static const httpd_uri_t ride = { .uri = "/ride", .method = HTTP_GET, .handler = ride_get };
    TRY(httpd_register_uri_handler(server, &list));
    TRY(httpd_register_uri_handler(server, &ride));
    taskENTER_CRITICAL(&s_mux);
    s_info.ready = true;
    taskEXIT_CRITICAL(&s_mux);
    message("In attesa del telefono");
    while (!s_stop) vTaskDelay(pdMS_TO_TICKS(200));
done:
    s_leaving = true;
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s", esp_err_to_name(err));
        message("Wi-Fi non disponibile");
    }
    if (ev_inst) esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, ev_inst);
    if (server) httpd_stop(server);
    if (started) esp_wifi_stop();
    if (initialized) esp_wifi_deinit();
    if (netif) esp_netif_destroy_default_wifi(netif);
    if (own_loop) esp_event_loop_delete_default();
    taskENTER_CRITICAL(&s_mux);
    s_info.ready = false;
    s_running = false;
    taskEXIT_CRITICAL(&s_mux);
    vTaskDelete(NULL);
#undef TRY
}

void ov_upload_start(void)
{
    if (s_running && s_leaving) {
        message("Wi-Fi occupato, esci e riprova");
        return;
    }
    s_stop = false;
    if (s_running) return;                 /* already up (or stop not yet seen): keep it */
    s_leaving = false;
    taskENTER_CRITICAL(&s_mux);
    memset(&s_info, 0, sizeof s_info);
    taskEXIT_CRITICAL(&s_mux);
    if (wifi_aid_busy()) {
        message("Wi-Fi occupato, riprova tra poco");
        return;
    }
    /* random once the radio is on; before that esp_random() is only pseudo random, enough for a short window */
    snprintf(s_info.password, sizeof s_info.password, "%08lu", (unsigned long)(esp_random() % 100000000u));
    snprintf(s_info.ssid, sizeof s_info.ssid, "OpenVelo");
    message("Accendo il Wi-Fi...");
    s_running = true;
    if (xTaskCreate(worker, "upload", 5120, NULL, 3, NULL) != pdPASS) {
        s_running = false;
        message("Memoria insufficiente");
    }
}

void ov_upload_stop(void)
{
    s_stop = true;
}
