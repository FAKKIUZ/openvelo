/* openvelo: Wi-Fi networks the rider saved (name + password), kept in openvelo/config/wifi. SPDX-License-Identifier: GPL-3.0-or-later
 * The passwords are stored as plain text on the card: they are only ever sent to the radio of the sync (wifi_aid). */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define OV_WIFI_MAX 4
typedef struct {
    char ssid[33];
    char pass[65];
} ov_wifi_net_t;

typedef struct {
    uint16_t magic;
    uint8_t n;
    ov_wifi_net_t net[OV_WIFI_MAX];
} ov_wifi_set_t;

/* pure list handling (tested on the PC) */
void ov_wifi_set_init(ov_wifi_set_t *s);
/* adds, or replaces the password of a network with the same name. false: empty name, a password that is neither
 * empty (open network) nor 8..63 characters nor 64 hex digits, or no room left. */
bool ov_wifi_ssid_ok(const char *ssid);
bool ov_wifi_pass_ok(const char *pass);
bool ov_wifi_set_add(ov_wifi_set_t *s, const char *ssid, const char *pass);
void ov_wifi_set_remove(ov_wifi_set_t *s, int i);
bool ov_wifi_set_valid(const ov_wifi_set_t *s);

/* one network found nearby; the list stays strongest first, one entry per name, hidden ones left out */
typedef struct {
    char ssid[33];
    int8_t rssi;
    bool open;
} ov_wifi_seen_t;
void ov_wifi_seen_add(ov_wifi_seen_t *list, int *n, int max, const char *ssid, int rssi, bool open);

/* the saved set, loaded on first use; empty while the card cannot be read. Only the screen task changes it. */
int ov_wifi_count(void);
const ov_wifi_net_t *ov_wifi_get(int i);
/* the whole set for another task, never half changed. false: the card cannot be read, ask again later */
bool ov_wifi_copy(ov_wifi_set_t *out);
/* goes up each time a network is saved or removed, after the set has changed: read it before ov_wifi_copy() */
unsigned ov_wifi_changes(void);
typedef enum {
    OV_WIFI_ADDED,
    OV_WIFI_INVALID,   /* name or password, see ov_wifi_set_add() */
    OV_WIFI_FULL,
    OV_WIFI_FAILED,    /* card not ready, not read or not written: nothing has changed */
} ov_wifi_add_t;
ov_wifi_add_t ov_wifi_add(const char *ssid, const char *pass);   /* saves to the card */
bool ov_wifi_remove(int i);   /* false: not saved, the network is still there */
