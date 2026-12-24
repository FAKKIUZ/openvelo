/* openvelo: saved Wi-Fi networks. SPDX-License-Identifier: GPL-3.0-or-later */
#include <string.h>
#include "ov_wifi.h"

#define MAGIC 0x0F1A

void ov_wifi_set_init(ov_wifi_set_t *s)
{
    memset(s, 0, sizeof *s);
    s->magic = MAGIC;
}

bool ov_wifi_set_valid(const ov_wifi_set_t *s)
{
    if (s->magic != MAGIC || s->n > OV_WIFI_MAX) return false;
    for (int i = 0; i < s->n; i++) {
        if (!memchr(s->net[i].ssid, 0, sizeof s->net[i].ssid) || !memchr(s->net[i].pass, 0, sizeof s->net[i].pass)) return false;
        if (!s->net[i].ssid[0]) return false;
    }
    return true;
}

bool ov_wifi_ssid_ok(const char *ssid) { return ssid[0] && strlen(ssid) <= 32; }

bool ov_wifi_pass_ok(const char *p)
{
    size_t n = strlen(p);
    if (n == 0) return true;                       /* open network */
    if (n >= 8 && n <= 63) return true;
    return n == 64 && strspn(p, "0123456789abcdefABCDEF") == 64;
}

bool ov_wifi_set_add(ov_wifi_set_t *s, const char *ssid, const char *pass)
{
    if (!ov_wifi_ssid_ok(ssid) || !ov_wifi_pass_ok(pass)) return false;
    for (int i = 0; i < s->n; i++) {
        if (!strcmp(s->net[i].ssid, ssid)) {
            strcpy(s->net[i].pass, pass);
            return true;
        }
    }
    if (s->n >= OV_WIFI_MAX) return false;
    strcpy(s->net[s->n].ssid, ssid);
    strcpy(s->net[s->n].pass, pass);
    s->n++;
    return true;
}

void ov_wifi_set_remove(ov_wifi_set_t *s, int i)
{
    if (i < 0 || i >= s->n) return;
    for (int k = i; k + 1 < s->n; k++) s->net[k] = s->net[k + 1];
    s->n--;
    memset(&s->net[s->n], 0, sizeof s->net[s->n]);
}

void ov_wifi_seen_add(ov_wifi_seen_t *list, int *n, int max, const char *ssid, int rssi, bool open)
{
    size_t len = strlen(ssid);
    if (!len || len > 32) return;
    for (int i = 0; i < *n; i++) {
        if (strcmp(list[i].ssid, ssid)) continue;
        if (list[i].rssi >= rssi) return;
        memmove(list + i, list + i + 1, (size_t)(*n - i - 1) * sizeof *list);
        --*n;
        break;
    }
    int at = 0;
    while (at < *n && list[at].rssi >= rssi) at++;
    if (at >= max) return;
    if (*n < max) ++*n;
    memmove(list + at + 1, list + at, (size_t)(*n - at - 1) * sizeof *list);
    memcpy(list[at].ssid, ssid, len + 1);
    list[at].rssi = (int8_t)rssi;
    list[at].open = open;
}
