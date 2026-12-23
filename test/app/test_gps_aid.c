/* Host test of the requests to the receiver in app/main/gps.c: one at a time, and the time sent is the one of when it is
 * sent. One thread, a clock moved by hand. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "esp_err.h"
#include "esp_timer.h"

#ifndef ESP_ERR_TIMEOUT
#define ESP_ERR_TIMEOUT 0x107
#endif
#define pdTRUE 1
#define pdFALSE 0
#define pdMS_TO_TICKS(ms) (ms)
#define portMAX_DELAY 0xffffffffu
#define BIT0 1u
#define BIT1 2u
#define ESP_RETURN_ON_FALSE(ok, err, tag, ...) do { if (!(ok)) return err; } while (0)
#define ESP_RETURN_ON_ERROR(expr, tag, ...) do { esp_err_t e_ = (expr); if (e_ != ESP_OK) return e_; } while (0)
typedef void *SemaphoreHandle_t, *QueueHandle_t, *EventGroupHandle_t;
typedef uint32_t EventBits_t;
typedef struct { int baud_rate, data_bits, parity, stop_bits, flow_ctrl, source_clk; } uart_config_t;
enum { UART_DATA_8_BITS, UART_PARITY_DISABLE, UART_STOP_BITS_1, UART_HW_FLOWCTRL_DISABLE, UART_SCLK_DEFAULT, UART_PIN_NO_CHANGE };

static struct {
    unsigned busy_ms;        /* another task's request goes on this long */
    bool silent, held;
    int queued, sent;
    unsigned char item[256];
    EventBits_t bits;
    char frame[256];
} f;
static SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &f; }
static QueueHandle_t xQueueCreate(unsigned n, size_t size) { return &f; }
static EventGroupHandle_t xEventGroupCreate(void) { return &f; }
static int xTaskCreate(void (*fn)(void *), const char *name, int stack, void *arg, int prio, void *out) { return pdTRUE; }
static int xSemaphoreTake(SemaphoreHandle_t s, unsigned ms)
{
    if (ms != portMAX_DELAY) {
        assert(!f.held);
        sim_clock_advance_ms(f.busy_ms < ms ? f.busy_ms : ms);
        if (f.busy_ms > ms) return pdFALSE;
        f.held = true;
    }
    return pdTRUE;
}
static void xSemaphoreGive(SemaphoreHandle_t s) { f.held = false; }
static size_t s_item_size;
static int queue_send(const void *p, size_t n) { assert(f.held && n <= sizeof f.item); s_item_size = n; memcpy(f.item, p, n); f.queued = 1; return pdTRUE; }
#define xQueueSend(q, p, t) queue_send(p, sizeof *(p))
static int xQueueReceive(QueueHandle_t q, void *p, unsigned t)
{
    if (!f.queued) return pdFALSE;
    f.queued = 0;
    memcpy(p, f.item, s_item_size);
    return pdTRUE;
}
static void xEventGroupClearBits(EventGroupHandle_t e, EventBits_t b) { f.bits &= ~b; }
static void xEventGroupSetBits(EventGroupHandle_t e, EventBits_t b) { f.bits |= b; }
static EventBits_t xEventGroupWaitBits(EventGroupHandle_t e, EventBits_t b, int clear, int all, unsigned ms);
static int uart_write_bytes(int u, const char *p, size_t n) { memcpy(f.frame, p, n); f.frame[n] = 0; f.sent++; return (int)n; }
static int uart_read_bytes(int u, void *p, size_t n, unsigned t) { return 0; }
static esp_err_t uart_set_baudrate(int u, uint32_t b) { return ESP_OK; }
static esp_err_t uart_flush_input(int u) { return ESP_OK; }
static esp_err_t uart_driver_install(int u, int rx, int tx, int q, void *qh, int fl) { return ESP_OK; }
static esp_err_t uart_param_config(int u, const uart_config_t *c) { return ESP_OK; }
static esp_err_t uart_set_pin(int u, int tx, int rx, int rts, int cts) { return ESP_OK; }

#include "../../app/main/gps.c"

static EventBits_t xEventGroupWaitBits(EventGroupHandle_t e, EventBits_t b, int clear, int all, unsigned ms)
{
    send_time_aid();                       /* the turn of the UART task */
    if (f.silent) sim_clock_advance_ms(ms);
    else f.bits |= AID_OK;
    return f.bits & b;
}

#define UTC 1798000000u
static bool sent_time(uint32_t utc)
{
    char want[224];
    return gps_aid_time_frame(utc, want, sizeof want) && !strcmp(f.frame, want);
}
static void reset(unsigned busy_ms) { memset(&f, 0, sizeof f); f.busy_ms = busy_ms; }

int main(void)
{
    sim_clock_set_us(1000000);
    assert(gps_assist_utc(UTC) == ESP_ERR_INVALID_STATE);      /* before gps_init() */
    assert(gps_init(NULL, NULL) == ESP_OK);
    s_fix.baud = 921600;

    reset(0);
    assert(gps_assist_utc(UTC) == ESP_OK && f.sent == 1 && !f.held && sent_time(UTC));
    reset(5000);                                               /* waited 5 s: 5 s later is sent */
    assert(gps_assist_utc(UTC) == ESP_OK && f.sent == 1 && !f.held && sent_time(UTC + 5));
    reset(6000);                                               /* the longest the other one can take */
    assert(gps_assist_utc(UTC) == ESP_OK && sent_time(UTC + 6));
    reset(60000);                                              /* never its turn */
    assert(gps_assist_utc(UTC) == ESP_ERR_INVALID_STATE && !f.sent);

    uint8_t record[72] = { 1, 0, 0, 1 };                       /* satellite 1; the wait does not touch the data */
    memcpy(record + 68, record, 4);
    char want[224];
    assert(epo_record_frame(record, want, sizeof want));
    reset(5000);
    assert(gps_assist_epo(record) == ESP_OK && !strcmp(f.frame, want));

    reset(0); f.silent = true;                                 /* no answer: the next one still has its turn */
    assert(gps_assist_utc(UTC) == ESP_ERR_TIMEOUT && !f.held);
    f.silent = false;
    assert(gps_assist_utc(UTC) == ESP_OK);
    puts("test_gps_aid: ok");
    return 0;
}
