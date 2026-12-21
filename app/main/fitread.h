/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/fitread.h
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (sport name, temperature, grade, moving time, laps); see UPSTREAM.md. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

/* Minimal FIT activity reader for the ride history: streams a file once,
 * hands every `record` with its position to a callback (the route loader
 * turns them into a track for the map) and collects a summary from the
 * `session` message — or, when the file has none (power lost mid-ride),
 * from the records themselves.
 *
 * Tolerant by design: the vendor's files have a zero data size in the
 * header and no trailing CRC, so the reader goes by the file size, stops
 * quietly at the first byte it cannot make sense of and keeps what it has.
 * Big-endian definitions, developer fields and compressed-timestamp
 * headers are handled; only the fields listed in fitread.c are decoded. */

typedef struct {
    uint32_t timestamp;      /* FIT seconds, 0 = none */
    double lat, lon;         /* degrees, valid when has_pos */
    float alt_m;             /* valid when has_alt */
    float speed_ms;          /* < 0 = none */
    float distance_m;        /* < 0 = none */
    int hr, cadence, power, temp_c;   /* -1 / INT_MIN (temp) = none */
    float grade_pct;         /* valid when has_grade */
    bool has_pos, has_alt, has_grade;
} fit_rec_t;

typedef struct {
    bool has_session;        /* summary from the session message (else derived from the records) */
    uint32_t start_time;     /* FIT seconds (unix = + FIT_EPOCH_UNIX) */
    uint32_t end_time;
    uint32_t elapsed_ms, timer_ms;
    float distance_m;        /* < 0 = unknown */
    float avg_speed_ms, max_speed_ms;
    int avg_hr, max_hr, avg_cad, max_cad, avg_power, max_power;   /* -1 = unknown */
    int ascent_m, descent_m, calories;
    float max_alt_m, min_alt_m;
    bool has_alt;
    float avg_alt_m;         /* valid when has_avg_alt */
    bool has_avg_alt;
    int min_temp_c, max_temp_c;   /* INT_MIN = unknown; the minimum comes from the records only */
    uint32_t moving_ms;      /* 0 = unknown */
    float avg_grade_pct, max_grade_pct;   /* valid when has_avg_grade / has_max_grade; the maximum comes from the records only */
    bool has_avg_grade, has_max_grade;
    int work_j;              /* -1 = unknown (no power meter) */
    int laps;                /* lap messages seen */
    uint32_t records;
    uint16_t manufacturer, product;
    char product_name[17];
    char sport_name[17];     /* name of the sport message: openvelo writes the activity there */
} fit_summary_t;

typedef void (*fitread_record_cb)(const fit_rec_t *r, void *ctx);
/* Every lap message in file order: `lap` holds the same summary fields as a session (only those the lap has). */
typedef void (*fitread_lap_cb)(const fit_summary_t *lap, int index, void *ctx);

/* Reads `path`. `cb` (optional) gets every record; `sum` (optional) the
 * summary. Fails only when the file cannot be opened or is not a FIT file. */
esp_err_t fitread_file(const char *path, fitread_record_cb cb, void *ctx, fit_summary_t *sum);
/* As fitread_file(), and `lap_cb` (optional) gets every lap. */
esp_err_t fitread_file_laps(const char *path, fitread_record_cb cb, void *ctx, fit_summary_t *sum, fitread_lap_cb lap_cb, void *lap_ctx);

/* Summary of one of the vendor's compressed files without reading all of it (see fitread.c). ESP_ERR_NOT_SUPPORTED:
 * not such a file or no session at its end: use fitread_file(). The record callback is not available. */
esp_err_t fitread_vendor_summary(const char *path, fit_summary_t *sum);
