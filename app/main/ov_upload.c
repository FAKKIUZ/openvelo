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
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_random.h"
#include "l10n.h"
#include "ov_clock.h"
#include "ov_form.h"
#include "ov_recover.h"
#include "ov_store.h"
#include "ov_tr.h"
#include "ov_upload.h"
#include "ov_mapdl.h"
#include "ov_net.h"
#include "ov_upload_name.h"
#include "ov_wifi.h"
#include "ride.h"
#include "route.h"
#include "tracklog.h"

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

#include "ov_upload_page.inc"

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

/* what goes back to the phone: Italian with the device in Italian, else English. The line on the device screen
 * (message) is kept in Italian, the key that ov_pages.c translates with ov_tr. */
static const char *phone_text(const char *it, const char *en) { return l10n_current() == LANG_IT ? it : en; }

static esp_err_t answer(httpd_req_t *req, const char *it, const char *en)
{
    return httpd_resp_sendstr(req, phone_text(it, en));
}

static esp_err_t page_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_sendstr(req, phone_text(k_page_it, k_page_en));
}

static esp_err_t refuse(httpd_req_t *req, const char *status, const char *it, const char *en)
{
    message(it);
    httpd_resp_set_status(req, status);
    answer(req, it, en);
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
    if (!req->content_len || req->content_len > 1024)
        return refuse(req, "413 Too Large", "Testo troppo lungo", "Text too long");
    char body[1025];
    size_t got = 0;
    int timeouts = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, body + got, req->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 4) continue;
        if (n <= 0) return refuse(req, "400 Bad Request", "Invio non riuscito", "Sending failed");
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
        return answer(req, "Niente da salvare", "Nothing to save");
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
    return answer(req, "Nomi salvati sul dispositivo", "Names saved on the device");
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

/* phone keyboards add a space after a word they complete */
static void trim(char *s)
{
    size_t n = strlen(s), lead = strspn(s, " ");
    while (n > lead && s[n - 1] == ' ') n--;
    memmove(s, s + lead, n - lead);
    s[n - lead] = 0;
}

/* a router's name and password from the phone page, kept until the screen task takes them */
static esp_err_t wifi_post(httpd_req_t *req)
{
    if (!req->content_len || req->content_len > 512)
        return refuse(req, "413 Too Large", "Testo troppo lungo", "Text too long");
    char body[513];
    size_t got = 0;
    int timeouts = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, body + got, req->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 4) continue;
        if (n <= 0) return refuse(req, "400 Bad Request", "Invio non riuscito", "Sending failed");
        got += (size_t)n;
    }
    body[got] = 0;
    ov_upload_wifi_t w;
    memset(&w, 0, sizeof w);
    bool name_ok = ov_form_whole(body, "ssid", w.ssid, sizeof w.ssid);
    trim(w.ssid);
    bool pass_ok = ov_form_whole(body, "pass", w.pass, sizeof w.pass) && ov_wifi_pass_ok(w.pass);   /* empty = open network */
    memset(body, 0, sizeof body);
    if (name_ok && !w.ssid[0]) return answer(req, "Scrivi il nome della rete", "Enter the network name");
    if (!name_ok || !pass_ok) {
        memset(&w, 0, sizeof w);
        message("Rete non valida");
        return name_ok ? answer(req, "Password non valida: da 8 a 63 caratteri. Accenti e simboli speciali contano di pi\xC3\xB9.",
                                "Invalid password: 8 to 63 characters. Accents and special symbols count more.")
                       : answer(req, "Nome della rete non valido", "Invalid network name");
    }
    taskENTER_CRITICAL(&s_mux);
    s_wifi = w;
    s_wifi_new = true;
    taskEXIT_CRITICAL(&s_mux);
    message("Rete ricevuta");
    /* the screen task saves it, and says there if it could not (four networks already, no storage) */
    return answer(req, "Rete ricevuta: guarda il dispositivo", "Network received: look at the device");
}

static esp_err_t route_store(httpd_req_t *req, const char *query)
{
    if (!req->content_len || req->content_len > MAX_FILE)
        return refuse(req, "413 Too Large", "File troppo grande (max 4 MB)", "File too large (max 4 MB)");
    if (!ov_store_dir(OV_ROUTES_DIR))
        return refuse(req, "500 Internal Server Error",
                      "Memoria del dispositivo non scrivibile", "The device storage cannot be written");
    char sent[200] = "", stamp[16] = "", base[ROUTE_NAME_MAX - 8];
    httpd_query_key_value(query, "name", sent, sizeof sent);
    ov_upload_name(sent, base, sizeof base, phone_text("percorso", "route"));
    if (httpd_query_key_value(query, "t", stamp, sizeof stamp) == ESP_OK) ov_clock_from_phone(strtoul(stamp, NULL, 10));

    message("Ricevo il percorso...");
    char *buf = malloc(CHUNK + 1);
    bool ok = buf && receive(req, buf);
    free(buf);
    if (!ok) {
        unlink(PART_FILE);
        return refuse(req, "400 Bad Request", "Non e' un file GPX completo", "This is not a complete GPX file");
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
        return refuse(req, "500 Internal Server Error", "Salvataggio non riuscito", "Saving failed");
    }
    taskENTER_CRITICAL(&s_mux);
    snprintf(s_info.received, sizeof s_info.received, "%s", name);
    taskEXIT_CRITICAL(&s_mux);
    message("Percorso ricevuto");
    return answer(req, "Percorso ricevuto dal dispositivo", "Route received by the device");
}

/* the page sends several routes one after the other, each with its place: i=2&n=5 */
static esp_err_t upload_post(httpd_req_t *req)
{
    char query[288] = "", i[8] = "", n[8] = "", t[sizeof s_info.message];
    httpd_req_get_url_query_str(req, query, sizeof query);
    httpd_query_key_value(query, "i", i, sizeof i);
    httpd_query_key_value(query, "n", n, sizeof n);
    esp_err_t err = route_store(req, query);
    taskENTER_CRITICAL(&s_mux);
    ov_upload_count(&s_info, strtol(i, NULL, 10), strtol(n, NULL, 10), err == ESP_OK);
    int stored = s_info.stored, of = s_info.of;
    taskEXIT_CRITICAL(&s_mux);
    if (of > 1) {
        snprintf(t, sizeof t, ov_tr("Percorsi ricevuti: %d di %d"), stored, of);
        message(t);
    }
    return err;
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
    if (ride_mode() != RIDE_IDLE)   /* paused: a long write next to the open ride file */
        return refuse(req, "409 Conflict", "Finisci prima la corsa", "Finish the ride first");
    char query[128] = "", name[64] = "";
    httpd_req_get_url_query_str(req, query, sizeof query);
    httpd_query_key_value(query, "name", name, sizeof name);
    if (!map_name_ok(name))
        return refuse(req, "400 Bad Request",
                      "Nome non valido: serve .map, .ovroads o .ovtowns", "Invalid name: it must be .map, .ovroads or .ovtowns");
    if (!req->content_len) return refuse(req, "400 Bad Request", "File vuoto", "Empty file");
    if (!ov_store_dir(MAP_DIR))
        return refuse(req, "500 Internal Server Error",
                      "Memoria del dispositivo non scrivibile", "The device storage cannot be written");
    uint8_t *buf = heap_caps_malloc(MAP_CHUNK, MALLOC_CAP_SPIRAM);
    FILE *f = buf ? fopen(MAP_PART, "wb") : NULL;
    if (!f) {
        free(buf);
        return refuse(req, "500 Internal Server Error", "Memoria insufficiente", "Not enough memory");
    }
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
            char t[sizeof s_info.message];
            shown = done;
            snprintf(t, sizeof t, ov_tr("Ricevo la mappa: %u di %u MB"), (unsigned)(done >> 20), (unsigned)(req->content_len >> 20));
            message(t);
        }
    }
    free(buf);
    if (fclose(f) != 0) ok = false;
    char path[160];
    if (!ok || left || !map_dest(name, path, sizeof path) || !ov_mapdl_stage(MAP_PART, path)) {
        unlink(MAP_PART);
        return refuse(req, "400 Bad Request", "Mappa non ricevuta: riprova", "Map not received: try again");
    }
    message("Mappa ricevuta: riavvia il dispositivo");
    return answer(req, "Mappa ricevuta. Riavvia il dispositivo per usarla", "Map received. Restart the device to use it");
}

/* the rides on the card, newest first (the names are date and time) */
#define MAX_LISTED 200
#define NAME_LEN   44
static int newer_first(const void *a, const void *b) { return strcmp((const char *)b, (const char *)a); }

static esp_err_t rides_get(httpd_req_t *req)
{
    char (*names)[NAME_LEN] = malloc(MAX_LISTED * NAME_LEN);
    if (!names) return refuse(req, "500 Internal Server Error", "Memoria insufficiente", "Not enough memory");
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
        return refuse(req, "404 Not Found", "Corsa non trovata", "Ride not found");
    snprintf(path, sizeof path, TRACKLOG_DIR "/%s", name);
    FILE *f = ov_recover_is_open(path) ? NULL : fopen(path, "rb");
    char *buf = f ? malloc(CHUNK) : NULL;
    if (!buf) {
        if (f) fclose(f);
        return refuse(req, "404 Not Found", "Corsa non trovata", "Ride not found");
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
static void phone_event(bool joined)
{
    if (!joined) {
        taskENTER_CRITICAL(&s_mux);
        ov_upload_left(&s_info);
        taskEXIT_CRITICAL(&s_mux);
    }
    if (!s_leaving) message(joined ? "Dispositivo connesso" : "In attesa del telefono");
}

static bool on_page(void *arg) { (void)arg; return !s_stop; }

static void worker(void *arg)
{
    httpd_handle_t server = NULL;
    ov_upload_info_t info;
    ov_upload_info(&info);
#define TRY(expr) do { err = (expr); if (err != ESP_OK) goto done; } while (0)
    esp_err_t err = ov_net_ap_on(info.ssid, info.password, phone_event, on_page, NULL);
    if (err != ESP_OK) goto done;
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
        message(err == ESP_ERR_TIMEOUT ? "Wi-Fi occupato, riprova tra poco" : "Wi-Fi non disponibile");
    }
    if (server) httpd_stop(server);
    ov_net_end(OV_NET_PHONE);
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
    if (!ov_net_claim(OV_NET_PHONE)) {
        message("Wi-Fi occupato, riprova tra poco");
        return;
    }
    /* random once the radio is on; before that esp_random() is only pseudo random, enough for a short window */
    snprintf(s_info.password, sizeof s_info.password, "%08lu", (unsigned long)(esp_random() % 100000000u));
    snprintf(s_info.ssid, sizeof s_info.ssid, "OpenVelo");
    message("Accendo il Wi-Fi...");
    s_running = true;
    if (xTaskCreate(worker, "upload", 5120, NULL, 3, NULL) != pdPASS) {
        ov_net_end(OV_NET_PHONE);
        s_running = false;
        message("Memoria insufficiente");
    }
}

void ov_upload_stop(void)
{
    s_stop = true;
}
