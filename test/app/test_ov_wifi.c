/* Host test of app/main/ov_wifi.c. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ov_wifi.h"

int main(void)
{
    ov_wifi_set_t s;
    ov_wifi_set_init(&s);
    assert(ov_wifi_set_valid(&s) && s.n == 0);
    assert(ov_wifi_set_add(&s, "Casa", "password123") && s.n == 1);
    assert(ov_wifi_set_add(&s, "Bar", "") && s.n == 2);                      /* open network */
    assert(!ov_wifi_set_add(&s, "", "password123"));                         /* no name */
    assert(!ov_wifi_set_add(&s, "Corta", "1234567"));                        /* password too short */
    assert(!ov_wifi_set_add(&s, "Lunga", "0123456789012345678901234567890123456789012345678901234567890123456")); /* 67 chars */
    assert(!ov_wifi_set_add(&s, "Hex", "zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz"));   /* 64, not hex */
    assert(ov_wifi_set_add(&s, "Hex", "0123456789abcdef0123456789abcdef0123456789abcdef0123456789ABCDEF"));
    assert(ov_wifi_pass_ok("") && ov_wifi_pass_ok("12345678") && !ov_wifi_pass_ok("1234567"));
    assert(ov_wifi_pass_ok("012345678901234567890123456789012345678901234567890123456789abc"));           /* 63 */
    assert(ov_wifi_ssid_ok("0123456789abcdef0123456789abcdef") && !ov_wifi_ssid_ok("0123456789abcdef0123456789abcdefg") && !ov_wifi_ssid_ok(""));
    assert(s.n == 3);
    assert(ov_wifi_set_add(&s, "Casa", "nuovapassword") && s.n == 3 && !strcmp(s.net[0].pass, "nuovapassword"));
    assert(ov_wifi_set_add(&s, "Ufficio", "password456") && s.n == 4);
    assert(!ov_wifi_set_add(&s, "Quinta", "password789") && s.n == 4);       /* full */
    assert(ov_wifi_set_add(&s, "Bar", "nuovapassword") && s.n == 4);         /* replacing still works when full */
    ov_wifi_set_remove(&s, 1);
    assert(s.n == 3 && !strcmp(s.net[1].ssid, "Hex") && s.net[3].ssid[0] == 0);
    ov_wifi_set_remove(&s, 9);
    assert(s.n == 3);
    assert(ov_wifi_set_valid(&s));
    s.net[0].ssid[sizeof s.net[0].ssid - 1] = 'x';
    memset(s.net[0].ssid, 'x', sizeof s.net[0].ssid);                         /* not terminated */
    assert(!ov_wifi_set_valid(&s));
    s.magic = 0;
    assert(!ov_wifi_set_valid(&s));
    ov_wifi_seen_t seen[3];
    int n = 0;
    ov_wifi_seen_add(seen, &n, 3, "a", -70, false);
    ov_wifi_seen_add(seen, &n, 3, "b", -50, true);
    ov_wifi_seen_add(seen, &n, 3, "", -10, true);                            /* hidden */
    ov_wifi_seen_add(seen, &n, 3, "a", -40, false);                          /* same name, stronger */
    ov_wifi_seen_add(seen, &n, 3, "b", -90, true);                           /* same name, weaker */
    assert(n == 2 && !strcmp(seen[0].ssid, "a") && seen[0].rssi == -40 && !strcmp(seen[1].ssid, "b") && seen[1].open);
    ov_wifi_seen_add(seen, &n, 3, "c", -60, false);
    ov_wifi_seen_add(seen, &n, 3, "d", -45, false);                          /* full: the weakest leaves */
    ov_wifi_seen_add(seen, &n, 3, "e", -99, false);
    assert(n == 3 && !strcmp(seen[1].ssid, "d") && !strcmp(seen[2].ssid, "b"));
    puts("PASS: saved Wi-Fi list");
    return 0;
}
