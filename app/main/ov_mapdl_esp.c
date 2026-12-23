/* openvelo: see ov_mapdl_esp.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "ov_mapdl_esp.h"

static bool forever(void *arg) { (void)arg; return true; }

bool ov_mapdl_esp_get(void *ctx, const char *url, uint32_t from,
                      bool (*begin)(void *arg, bool partial), bool (*data)(void *arg, const void *p, size_t n), void *arg)
{
    (void)ctx;
    ov_mapdl_esp_brief_t b = { .timeout_ms = 20000, .keep = forever };
    return ov_mapdl_esp_get_brief(&b, url, from, begin, data, arg);
}

bool ov_mapdl_esp_get_brief(void *ctx, const char *url, uint32_t from,
                            bool (*begin)(void *arg, bool partial), bool (*data)(void *arg, const void *p, size_t n), void *arg)
{
    const ov_mapdl_esp_brief_t *how = ctx;
    enum { CHUNK = 16384 };
    char *buf = heap_caps_malloc(CHUNK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    esp_http_client_config_t cfg = {
        .url = url, .crt_bundle_attach = esp_crt_bundle_attach, .timeout_ms = how->timeout_ms,
        .buffer_size = 4096, .buffer_size_tx = 2048,   /* GitHub redirects to an address of about 900 characters */
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    bool ok = false;
    if (!buf || !c) goto out;
    if (from) {
        char range[32];
        snprintf(range, sizeof range, "bytes=%lu-", (unsigned long)from);
        esp_http_client_set_header(c, "Range", range);
    }
    int code = 0;
    int64_t length = 0;
    for (int hop = 0; hop < 4; hop++) {
        if (!how->keep(how->arg) || esp_http_client_open(c, 0) != ESP_OK) goto out;
        if (!how->keep(how->arg)) goto out;
        length = esp_http_client_fetch_headers(c);
        code = esp_http_client_get_status_code(c);
        if (code != 301 && code != 302 && code != 307) break;
        if (esp_http_client_set_redirection(c) != ESP_OK) goto out;
        esp_http_client_close(c);
    }
    if ((code != 200 && !(code == 206 && from)) || length <= 0) goto out;
    if (!begin(arg, code == 206)) goto out;
    int64_t got = 0;
    while (got < length) {
        if (!how->keep(how->arg)) goto out;
        int n = esp_http_client_read(c, buf, CHUNK);
        if (n <= 0 || !data(arg, buf, (size_t)n)) goto out;
        got += n;
    }
    ok = true;
out:
    if (c) esp_http_client_cleanup(c);
    free(buf);
    return ok;
}
