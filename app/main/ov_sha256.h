/* openvelo: SHA-256 (FIPS 180-4): our own code on the PC, the SHA unit of the chip on the device. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef ESP_PLATFORM
#include <stdbool.h>
#include "mbedtls/sha256.h"

typedef struct {
    mbedtls_sha256_context c;
    bool failed;            /* the result is then all zeros, which matches no file and no signature */
} ov_sha256_t;
#else
typedef struct {
    uint32_t h[8];
    uint64_t len;
    uint8_t buf[64];
} ov_sha256_t;
#endif

void ov_sha256_init(ov_sha256_t *s);
void ov_sha256_update(ov_sha256_t *s, const void *data, size_t n);
void ov_sha256_finish(ov_sha256_t *s, uint8_t out[32]);
