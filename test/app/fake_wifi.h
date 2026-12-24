/* Stand-in for the parts of the ESP-IDF Wi-Fi, network, event and FreeRTOS calls that ov_net_esp.c, ov_scan.c, wifi_aid.c,
 * ov_mapnet.c, ov_upload.c and ov_netkeep_esp.c use, for test_ov_radio.c. Only what the test needs behaves; names and field names are
 * those of the real API (written from its use, no code copied). SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/types.h>
#include "esp_err.h"

#ifndef ESP_ERR_TIMEOUT
#define ESP_ERR_TIMEOUT 0x107
#endif

#ifndef ESP_ERR_INVALID_RESPONSE
#define ESP_ERR_INVALID_RESPONSE 0x108
#endif
#ifndef ESP_ERR_NOT_FINISHED
#define ESP_ERR_NOT_FINISHED 0x10C
#endif

/* FreeRTOS, heap, log */
#define pdMS_TO_TICKS(ms) (ms)
#define pdPASS 1
#define portTICK_PERIOD_MS 1
#define pdFALSE 0
#define BIT0 1u
#define BIT1 2u
#define portMUX_INITIALIZER_UNLOCKED 0
#define taskENTER_CRITICAL(m) ((void)(m))
#define taskEXIT_CRITICAL(m) ((void)(m))
#define MALLOC_CAP_INTERNAL 1u
#define MALLOC_CAP_SPIRAM 2u
#define MALLOC_CAP_8BIT 4u
#define portMAX_DELAY 0xffffffffu
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
typedef int portMUX_TYPE;
typedef uint32_t EventBits_t;
typedef struct fake_events *EventGroupHandle_t;
static inline size_t heap_caps_get_free_size(unsigned c) { (void)c; return 0; }
static inline size_t heap_caps_get_largest_free_block(unsigned c) { (void)c; return 0; }
static inline size_t heap_caps_get_minimum_free_size(unsigned c) { (void)c; return 0; }
static inline void *heap_caps_malloc(size_t n, unsigned c) { (void)c; return malloc(n); }
static inline void *heap_caps_calloc(size_t n, size_t size, unsigned c) { (void)c; return calloc(n, size); }
int xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg, unsigned prio, void *out);
void vTaskDelete(void *task);
void vTaskDelay(unsigned ticks);
uint32_t xTaskGetTickCount(void);
static inline unsigned uxTaskGetStackHighWaterMark(void *task) { (void)task; return 0; }
EventGroupHandle_t xEventGroupCreate(void);
void vEventGroupDelete(EventGroupHandle_t e);
EventBits_t xEventGroupSetBits(EventGroupHandle_t e, EventBits_t b);
EventBits_t xEventGroupClearBits(EventGroupHandle_t e, EventBits_t b);
EventBits_t xEventGroupGetBits(EventGroupHandle_t e);
EventBits_t xEventGroupWaitBits(EventGroupHandle_t e, EventBits_t b, int clear, int all, unsigned ticks);

/* events and network */
typedef int esp_event_base_t;
typedef void (*esp_event_handler_t)(void *arg, esp_event_base_t base, int32_t id, void *data);
typedef struct fake_handler *esp_event_handler_instance_t;
typedef struct fake_netif esp_netif_t;
enum { WIFI_EVENT = 1, IP_EVENT };
enum { WIFI_EVENT_STA_DISCONNECTED = 5, WIFI_EVENT_AP_START = 12, WIFI_EVENT_AP_STACONNECTED = 14, WIFI_EVENT_AP_STADISCONNECTED };
#define ESP_EVENT_ANY_ID (-1)
enum { IP_EVENT_STA_GOT_IP = 0 };
esp_err_t esp_event_loop_create_default(void);
esp_err_t esp_event_loop_delete_default(void);
esp_err_t esp_event_handler_instance_register(esp_event_base_t base, int32_t id, esp_event_handler_t fn, void *arg, esp_event_handler_instance_t *out);
esp_err_t esp_event_handler_instance_unregister(esp_event_base_t base, int32_t id, esp_event_handler_instance_t h);
esp_err_t esp_netif_init(void);
esp_netif_t *esp_netif_create_default_wifi_sta(void);
esp_netif_t *esp_netif_create_default_wifi_ap(void);
void esp_netif_destroy_default_wifi(void *netif);

/* device, card and screen: only so that the headers compile */
typedef struct fake_lv_obj lv_obj_t;
typedef struct fake_lv_image lv_image_dsc_t;
typedef struct { char version[32]; } esp_app_desc_t;
typedef struct { int unused; } sdmmc_host_t;
typedef struct { int unused; } sdmmc_slot_config_t;
const esp_app_desc_t *esp_app_get_description(void);
void esp_restart(void);
esp_err_t esp_vfs_fat_info(const char *path, uint64_t *total, uint64_t *free_);

/* time */
typedef struct { const char *server; } esp_sntp_config_t;
#define ESP_NETIF_SNTP_DEFAULT_CONFIG(s) { .server = (s) }
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t *c);
esp_err_t esp_netif_sntp_sync_wait(unsigned ticks);
void esp_netif_sntp_deinit(void);

/* web server */
typedef struct fake_server *httpd_handle_t;
typedef struct { size_t content_len; } httpd_req_t;
typedef struct { unsigned stack_size, max_open_sockets; bool lru_purge_enable; } httpd_config_t;
typedef struct { const char *uri; int method; esp_err_t (*handler)(httpd_req_t *req); } httpd_uri_t;
enum { HTTP_GET = 1, HTTP_POST };
enum { HTTPD_SOCK_ERR_TIMEOUT = -3 };
#define HTTPD_DEFAULT_CONFIG() { 0 }
esp_err_t httpd_start(httpd_handle_t *out, const httpd_config_t *c);
esp_err_t httpd_stop(httpd_handle_t h);
esp_err_t httpd_register_uri_handler(httpd_handle_t h, const httpd_uri_t *u);
esp_err_t httpd_resp_sendstr(httpd_req_t *r, const char *s);
esp_err_t httpd_resp_sendstr_chunk(httpd_req_t *r, const char *s);
esp_err_t httpd_resp_send_chunk(httpd_req_t *r, const char *s, ssize_t n);
esp_err_t httpd_resp_set_type(httpd_req_t *r, const char *s);
esp_err_t httpd_resp_set_status(httpd_req_t *r, const char *s);
esp_err_t httpd_resp_set_hdr(httpd_req_t *r, const char *k, const char *v);
int httpd_req_recv(httpd_req_t *r, char *buf, size_t n);
esp_err_t httpd_req_get_url_query_str(httpd_req_t *r, char *buf, size_t n);
esp_err_t httpd_query_key_value(const char *q, const char *key, char *out, size_t n);
uint32_t esp_random(void);

/* Wi-Fi */
enum { WIFI_STORAGE_RAM = 1 };
enum { WIFI_MODE_STA = 1, WIFI_MODE_AP };
enum { WIFI_IF_STA = 0, WIFI_IF_AP };
enum { WIFI_PS_NONE = 0, WIFI_PS_MIN_MODEM };
enum { WIFI_AUTH_OPEN = 0, WIFI_AUTH_WPA2_PSK = 3 };
typedef struct { int unused; } wifi_init_config_t;
#define WIFI_INIT_CONFIG_DEFAULT() { 0 }
typedef union {
    struct { uint8_t ssid[32], password[64]; struct { bool capable; } pmf_cfg; } sta;
    struct { uint8_t ssid[32], password[64], ssid_len, channel; int authmode; uint8_t max_connection; } ap;
} wifi_config_t;
typedef struct { uint8_t ssid[33]; int8_t rssi; int authmode; } wifi_ap_record_t;
esp_err_t esp_wifi_init(const wifi_init_config_t *c);
esp_err_t esp_wifi_deinit(void);
esp_err_t esp_wifi_set_storage(int s);
esp_err_t esp_wifi_set_mode(int m);
esp_err_t esp_wifi_set_config(int ifx, wifi_config_t *c);
esp_err_t esp_wifi_start(void);
esp_err_t esp_wifi_set_ps(int ps);
esp_err_t esp_wifi_stop(void);
esp_err_t esp_wifi_connect(void);
esp_err_t esp_wifi_disconnect(void);
esp_err_t esp_wifi_scan_start(const void *c, bool block);
esp_err_t esp_wifi_scan_get_ap_records(uint16_t *n, wifi_ap_record_t *rec);
