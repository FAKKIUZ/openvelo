/* Origin: HighwayStar/c606-oss @ ec9f1ee6ef88bda847091ef94180399831e63f87, main/tracklog.h
 * Copyright (C) Vitalii Tomin (HighwayStar) and contributors. GPL-3.0-or-later.
 * Modified by openvelo (rides in openvelo/rides, interrupted ride recovery, summer time, ascent for the data pages, slope at low speed); see UPSTREAM.md. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "ov_store.h"

#define TRACKLOG_DIR OV_RIDES_DIR

/* Ride recorder: writes a standard FIT activity file (file_id, file_creator,
 * device_info, timer events, one record per second, a lap message per lap,
 * session and activity) to openvelo/rides/<local date-time>.fit.
 *
 * Driven by the ride state machine: tracklog_start() at ride start,
 * tracklog_pause() / tracklog_resume() on pauses, tracklog_stop() at the
 * end (also called before USB storage mode takes the card away). The main
 * loop calls tracklog_tick() about once a second; it writes a record while
 * the ride is running and closes laps as trip.c completes them.
 *
 * The file is only created once the UTC date and time are known (nRF RTC or
 * GPS, see utc.h); until then the start is pending. Records are timestamped
 * from the ESP timer relative to that start, so they never jump. */
esp_err_t tracklog_start(void);
void tracklog_pause(void);
void tracklog_resume(void);
void tracklog_stop(void);
void tracklog_tick(void);

/* A ride file left open by a power cut (openvelo). interrupted() says whether there is one with something in it
 * and how far it went; recover() closes it with a lap, the session and the activity (the original is kept
 * as <name>.old); drop() deletes it. Not while a ride is recording. */
bool tracklog_interrupted(float *km);
bool tracklog_recover(void);
bool tracklog_drop(void);
/* After tracklog_stop(): deletes the file of the ride just ended (only that one, only in openvelo/rides). */
bool tracklog_discard(void);
int tracklog_ascent_m(void);   /* total climb of the ride in metres, -1 = no altitude recorded. Never waits for the card: a data page asks for it */
void tracklog_flush(void);   /* push buffered data to the card */
bool tracklog_active(void);  /* recording, or start pending */
uint32_t tracklog_points(void);
const char *tracklog_filename(void);
