/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/agnss.c
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (cache in openvelo/cache, saved before the receiver is asked, can be stopped); see UPSTREAM.md. */
#include "agnss.h"
#include "epo.h"
#include "gps.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <errno.h>
#include <stdatomic.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "agnss";
/* Host and path recovered from the C606 vendor app; no account token needed. */
#define AGNSS_URL "https://rfs-fitness.rfsvr.net/indoor/v1/app/config/loda_agnss/download"
#include "ov_store.h"

#define CACHE OV_CACHE_DIR "/agnss.bin"
#define CACHE_TMP OV_CACHE_DIR "/agnss.download"
#define CACHE_OLD OV_CACHE_DIR "/agnss.previous"
#define MAX_ARCHIVE (256 * 1024)
#define CLOCK_SET 1704067200   /* 2024: any date before it is a clock never set */

/* the card is of one at a time: who reads or writes the copy, or who unmounts it */
static atomic_bool s_card;
void agnss_card_close(void) { while (atomic_exchange(&s_card, true)) vTaskDelay(pdMS_TO_TICKS(10)); }
void agnss_card_open(void) { atomic_store(&s_card, false); }

typedef bool (*keep_t)(void *arg);
static bool stopped(keep_t keep, void *arg) { return keep && !keep(arg); }

static esp_err_t send_set(const uint8_t *data, unsigned *accepted, keep_t keep, void *arg)
{
    for (unsigned sv = 0; sv < EPO_GPS_RECORDS; sv++) {
        if (stopped(keep, arg)) return ESP_ERR_NOT_FINISHED;
        esp_err_t err = gps_assist_epo(data + sv * EPO_RECORD_SIZE);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Receiver stopped at GPS EPO %u/32: %s", *accepted, esp_err_to_name(err));
            return err;
        }
        (*accepted)++;
    }
    return ESP_OK;
}

/* the block of `utc` out of the archive, checked; on ESP_OK free(*set) */
static esp_err_t select_set(const uint8_t *archive, size_t size, uint32_t utc, uint8_t **set, uint32_t *expires)
{
    *expires = 0;
    if (utc < CLOCK_SET) return ESP_ERR_INVALID_ARG;
    *set = malloc(EPO_GPS_SET_SIZE);
    if (!*set) return ESP_ERR_NO_MEM;
    int valid = epo_select_gps(archive, size, utc, *set, expires);
    if (valid == 1) {
        ESP_LOGI(TAG, "GPS Host EPO valid until Unix UTC %lu", (unsigned long)*expires);
        return ESP_OK;
    }
    ESP_LOGW(TAG, "EPO archive %s", valid == 0 ? "outside validity interval" : "malformed");
    free(*set);
    return valid == 0 ? ESP_ERR_NOT_FOUND : ESP_ERR_INVALID_CRC;
}

static esp_err_t send_to_gps(const uint8_t *set, uint32_t utc, unsigned *accepted, keep_t keep, void *arg)
{
    if (stopped(keep, arg)) return ESP_ERR_NOT_FINISHED;
    esp_err_t err = gps_assist_utc(utc);
    return err == ESP_OK ? send_set(set, accepted, keep, arg) : err;
}

static size_t read_copy(uint8_t *data)
{
    FILE *f = fopen(CACHE, "rb");
    if (!f) f = fopen(CACHE_OLD, "rb"); /* interrupted FAT rename */
    if (!f) return 0;
    size_t n = fread(data, 1, MAX_ARCHIVE, f);
    bool ok = !ferror(f) && feof(f);
    fclose(f);
    return ok ? n : 0;
}

static bool save_copy(const uint8_t *data, size_t n)
{
    if (!ov_store_dir(OV_CACHE_DIR)) { ESP_LOGW(TAG, "no openvelo/ folder: EPO not cached"); return false; }
    FILE *f = fopen(CACHE_TMP, "wb");
    if (!f) { ESP_LOGW(TAG, "Could not open EPO cache"); return false; }
    bool ok = fwrite(data, 1, n, f) == n;
    if (fclose(f) != 0) ok = false;
    if (ok) {
        /* FatFS does not replace an existing destination in rename(). */
        remove(CACHE_OLD);
        if (rename(CACHE, CACHE_OLD) != 0 && errno != ENOENT) ok = false;
        if (ok && rename(CACHE_TMP, CACHE) != 0) {
            rename(CACHE_OLD, CACHE);
            ok = false;
        }
    }
    if (ok) { remove(CACHE_OLD); ESP_LOGI(TAG, "Cached %u bytes", (unsigned)n); }
    else { remove(CACHE_TMP); ESP_LOGW(TAG, "Could not save EPO cache"); }
    return ok;
}

/* unmounted: as without a copy */
static size_t read_cache(uint8_t *data)
{
    if (atomic_exchange(&s_card, true)) return 0;
    size_t n = read_copy(data);
    agnss_card_open();
    return n;
}

static bool save_cache(const uint8_t *data, size_t n)
{
    if (atomic_exchange(&s_card, true)) return false;
    bool ok = save_copy(data, n);
    agnss_card_open();
    return ok;
}

bool agnss_copy_age(uint32_t *age_s)
{
    struct stat st;
    time_t now = time(NULL);
    if (now < CLOCK_SET || atomic_exchange(&s_card, true)) return false;
    bool ok = stat(CACHE, &st) == 0;
    agnss_card_open();
    if (!ok || st.st_mtime > now) return false;   /* written with a clock that was ahead: its age is not known */
    *age_s = (uint32_t)(now - st.st_mtime);
    return true;
}

static esp_err_t download(uint8_t *data, size_t *size, unsigned timeout_ms, keep_t keep, void *arg)
{
    ESP_LOGI(TAG, "TLS memory: internal free=%u largest=%u, PSRAM free=%u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    esp_http_client_config_t cfg = {
        .url = AGNSS_URL,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = (int)timeout_ms,
        .buffer_size = 1024,
        .buffer_size_tx = 512,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return ESP_ERR_NO_MEM;
    esp_err_t err = esp_http_client_open(client, 0);
    *size = 0;
    if (err == ESP_OK) {
        int64_t length = esp_http_client_fetch_headers(client);
        if (esp_http_client_get_status_code(client) != 200 || length > MAX_ARCHIVE) err = ESP_FAIL;
    }
    int64_t deadline = esp_timer_get_time() + 60000000;
    while (err == ESP_OK) {
        if (stopped(keep, arg)) { err = ESP_ERR_NOT_FINISHED; break; }
        if (*size == MAX_ARCHIVE || esp_timer_get_time() > deadline) { err = ESP_ERR_INVALID_SIZE; break; }
        int n = esp_http_client_read(client, (char *)data + *size, MAX_ARCHIVE - *size);
        if (n < 0) { err = ESP_FAIL; break; }
        if (n == 0) {
            if (!esp_http_client_is_complete_data_received(client)) err = ESP_FAIL;
            break;
        }
        *size += n;
    }
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return err;
}

esp_err_t agnss_update(unsigned *accepted, uint32_t *expires)
{
    *accepted = 0; *expires = 0;
    uint8_t *archive = heap_caps_malloc(MAX_ARCHIVE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!archive) return ESP_ERR_NO_MEM;
    size_t size = 0;
    esp_err_t err = download(archive, &size, 15000, NULL, NULL);
    bool fresh = err == ESP_OK;
    if (!fresh) {
        ESP_LOGW(TAG, "Download failed (%s); checking cache", esp_err_to_name(err));
        size = read_cache(archive);
    }
    time_t utc = time(NULL);
    if (size && utc >= CLOCK_SET && utc <= UINT32_MAX) {
        uint8_t *set;
        err = select_set(archive, size, (uint32_t)utc, &set, expires);
        if (err == ESP_OK) {
            if (fresh) save_cache(archive, size);   /* first: good data is kept even if the receiver does not answer */
            err = send_to_gps(set, (uint32_t)time(NULL), accepted, NULL, NULL);
            free(set);
        }
    } else if (err == ESP_OK) err = ESP_ERR_INVALID_STATE;
    free(archive);
    ESP_LOGI(TAG, "EPO result: %s, accepted %u/32", esp_err_to_name(err), *accepted);
    return err;
}

esp_err_t agnss_download(unsigned timeout_ms, keep_t keep, void *arg)
{
    if (stopped(keep, arg)) return ESP_ERR_NOT_FINISHED;
    if (time(NULL) < CLOCK_SET) return ESP_ERR_INVALID_ARG;   /* nothing could be checked against it */
    uint8_t *archive = heap_caps_malloc(MAX_ARCHIVE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT), *set;
    if (!archive) return ESP_ERR_NO_MEM;
    size_t size = 0;
    uint32_t expires;
    esp_err_t err = download(archive, &size, timeout_ms, keep, arg);
    time_t utc = time(NULL);
    if (err == ESP_OK) err = utc >= CLOCK_SET && utc <= UINT32_MAX ? select_set(archive, size, (uint32_t)utc, &set, &expires) : ESP_ERR_INVALID_ARG;
    if (err == ESP_OK) {
        free(set);
        if (!save_cache(archive, size)) err = ESP_FAIL;
    }
    free(archive);
    ESP_LOGI(TAG, "EPO download: %s", esp_err_to_name(err));
    return err;
}

esp_err_t agnss_apply_cached(uint32_t utc, unsigned *accepted, uint32_t *expires, keep_t keep, void *arg)
{
    *accepted = 0; *expires = 0;
    uint8_t *archive = heap_caps_malloc(MAX_ARCHIVE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!archive) return ESP_ERR_NO_MEM;
    size_t size = read_cache(archive);
    uint8_t *set;
    esp_err_t err = size ? select_set(archive, size, utc, &set, expires) : ESP_ERR_NOT_FOUND;
    free(archive);
    if (err != ESP_OK) return err;
    err = send_to_gps(set, utc, accepted, keep, arg);
    free(set);
    return err;
}
