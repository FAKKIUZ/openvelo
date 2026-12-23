/* Host test of app/main/ov_mapdl_esp.c: redirects, resuming, errors, and that the brief read stops wherever it is told,
 * always closing the connection. Fake server. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_err.h"

#define SIZE  30
#define PIECE 10

static struct {
    int redirects, status;                /* status after the redirects */
    bool offline, no_length;
    int cut_at;                           /* the connection drops at this read, 0 = never */
    bool refuse_begin, refuse_data;
    int stop_at;                          /* keep() says false at this call, 0 = never */
    int opens, reads, asked, got, clients, timeout_ms;
    bool partial;
    char range[32];
} f;

/* the server */
typedef struct { const char *url; int (*crt_bundle_attach)(void *); int timeout_ms, buffer_size, buffer_size_tx; } esp_http_client_config_t;
typedef void *esp_http_client_handle_t;
static int esp_crt_bundle_attach(void *c) { return 0; }
static esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c)
{
    assert(!strcmp(c->url, "https://x/f") && c->crt_bundle_attach);
    f.timeout_ms = c->timeout_ms;
    f.clients++;
    return &f;
}
static esp_err_t esp_http_client_set_header(esp_http_client_handle_t c, const char *k, const char *v)
{
    assert(!strcmp(k, "Range"));
    snprintf(f.range, sizeof f.range, "%s", v);
    return ESP_OK;
}
static esp_err_t esp_http_client_open(esp_http_client_handle_t c, int n) { f.opens++; return f.offline ? ESP_FAIL : ESP_OK; }
static int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c) { return f.no_length ? 0 : SIZE; }
static int esp_http_client_get_status_code(esp_http_client_handle_t c) { return f.opens <= f.redirects ? 302 : f.status; }
static esp_err_t esp_http_client_set_redirection(esp_http_client_handle_t c) { return ESP_OK; }
static esp_err_t esp_http_client_close(esp_http_client_handle_t c) { return ESP_OK; }
static int esp_http_client_read(esp_http_client_handle_t c, char *out, int max)
{
    assert(max >= PIECE);
    if (++f.reads == f.cut_at) return -1;
    memset(out, 'x', PIECE);
    return PIECE;
}
static esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c) { f.clients--; return ESP_OK; }

#include "../../app/main/ov_mapdl_esp.c"

static int s_keep_arg, s_body_arg;
static bool keep(void *arg) { assert(arg == &s_keep_arg); return ++f.asked != f.stop_at; }
static bool begin(void *arg, bool partial) { assert(arg == &s_body_arg); f.partial = partial; return !f.refuse_begin; }
static bool data(void *arg, const void *p, size_t n) { assert(arg == &s_body_arg); f.got += (int)n; return !f.refuse_data; }

static void fresh(void) { memset(&f, 0, sizeof f); f.status = 200; }
static bool brief(uint32_t from)
{
    ov_mapdl_esp_brief_t how = { .timeout_ms = 5000, .keep = keep, .arg = &s_keep_arg };
    bool ok = ov_mapdl_esp_get_brief(&how, "https://x/f", from, begin, data, &s_body_arg);
    assert(!f.clients);                   /* closed, however it ended */
    return ok;
}

int main(void)
{
    /* maps and firmware: 20 s, never asked to stop; their ctx is not for this function */
    fresh(); f.redirects = 2;
    assert(ov_mapdl_esp_get(&s_keep_arg, "https://x/f", 0, begin, data, &s_body_arg));
    assert(f.timeout_ms == 20000 && f.got == SIZE && f.opens == 3 && !f.asked && !f.partial && !f.range[0] && !f.clients);

    fresh(); f.redirects = 2;
    assert(brief(0) && f.timeout_ms == 5000 && f.got == SIZE);
    int asked = f.asked, opens = f.opens, reads = f.reads;
    assert(asked >= opens + reads);       /* before every wait at least */
    for (int k = 1; k <= asked; k++) {
        fresh(); f.redirects = 2; f.stop_at = k;
        assert(!brief(0) && f.asked == k);            /* it does not go on after a no */
        assert(f.opens + f.reads < opens + reads);
    }

    fresh(); f.status = 206;
    assert(brief(7) && f.partial && !strcmp(f.range, "bytes=7-"));
    fresh();                              /* the server ignores the range: the whole file */
    assert(brief(7) && !f.partial);
    fresh(); f.status = 206;              /* a part that was not asked for */
    assert(!brief(0) && !f.got);

    fresh(); f.offline = true;      assert(!brief(0) && !f.got);
    fresh(); f.status = 404;        assert(!brief(0) && !f.got);
    fresh(); f.no_length = true;    assert(!brief(0) && !f.got);
    fresh(); f.redirects = 99;      assert(!brief(0) && f.opens == 4);
    fresh(); f.cut_at = 2;          assert(!brief(0) && f.got == PIECE);
    fresh(); f.refuse_begin = true; assert(!brief(0) && !f.got);
    fresh(); f.refuse_data = true;  assert(!brief(0) && f.reads == 1);
    puts("test_ov_mapdl_esp: ok");
    return 0;
}
