/* Host test of app/main/ov_wifi_store.c against a card in memory: nothing is lost when the networks are asked for before
 * the card is ready, and another task always copies a whole set. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "ov_store.h"
#include "ov_wifi.h"

static ov_wifi_set_t s_card;
static bool s_ready, s_broken, s_full;
static int s_reads;

size_t ov_store_load_checked(const char *name, void *data, size_t size, bool *failed)
{
    assert(!strcmp(name, "wifi") && size == sizeof s_card);
    *failed = !s_ready || s_broken;
    if (*failed) return 0;
    s_reads++;
    memcpy(data, &s_card, size);
    return size;
}
bool ov_store_save(const char *name, const void *data, size_t len)
{
    assert(!strcmp(name, "wifi") && len == sizeof s_card);
    if (!s_ready || s_full) return false;
    memcpy(&s_card, data, len);
    return true;
}

static atomic_bool s_quit;
static void *reader(void *arg)
{
    ov_wifi_set_t c;
    while (!atomic_load(&s_quit)) {
        assert(ov_wifi_copy(&c) && ov_wifi_set_valid(&c));
        for (int i = 0; i < c.n; i++) {          /* the password is one letter repeated, one half never from another */
            const char *p = c.net[i].pass;
            assert(strlen(p) == 63 && strspn(p, (char[]){ p[0], 0 }) == 63);
        }
    }
    return arg;
}

int main(void)
{
    char pass[64];
    memset(pass, 'a', 63);
    pass[63] = 0;
    ov_wifi_set_init(&s_card);
    assert(ov_wifi_set_add(&s_card, "Casa", pass));

    ov_wifi_set_t c;
    assert(ov_wifi_count() == 0 && !ov_wifi_get(0) && !ov_wifi_copy(&c));   /* the card is not there yet */
    assert(ov_wifi_add("Bar", pass) == OV_WIFI_FAILED);
    assert(!ov_wifi_remove(0) && ov_wifi_changes() == 0);
    s_ready = s_broken = true;                   /* there, but it cannot be read this time */
    assert(ov_wifi_count() == 0 && !ov_wifi_copy(&c) && ov_wifi_add("Bar", pass) == OV_WIFI_FAILED && s_card.n == 1);
    assert(ov_wifi_changes() == 0);              /* reading or failing is no change */
    s_broken = false;
    assert(ov_wifi_add("Bar", pass) == OV_WIFI_ADDED && s_card.n == 2 && !strcmp(s_card.net[0].ssid, "Casa"));
    assert(ov_wifi_copy(&c) && c.n == 2 && !strcmp(c.net[1].ssid, "Bar") && ov_wifi_count() == 2 && s_reads == 1);
    s_ready = false;                             /* the card is with the PC: what was read stays */
    assert(ov_wifi_copy(&c) && c.n == 2 && ov_wifi_count() == 2);
    s_ready = true;

    s_full = true;                               /* not saved: not in memory either */
    assert(ov_wifi_add("Ufficio", pass) == OV_WIFI_FAILED);
    assert(!ov_wifi_remove(0) && ov_wifi_count() == 2 && ov_wifi_changes() == 1);
    s_full = false;
    assert(ov_wifi_add("Ufficio", "corta") == OV_WIFI_INVALID && ov_wifi_add("", pass) == OV_WIFI_INVALID);
    assert(ov_wifi_add("Tre", pass) == OV_WIFI_ADDED && ov_wifi_add("Quattro", pass) == OV_WIFI_ADDED);
    assert(ov_wifi_add("Cinque", pass) == OV_WIFI_FULL && ov_wifi_add("Cinque", "corta") == OV_WIFI_INVALID);
    assert(ov_wifi_changes() == 3 && ov_wifi_remove(3) && ov_wifi_remove(2) && ov_wifi_changes() == 5);
    assert(ov_wifi_count() == 2);

    pthread_t t;
    assert(pthread_create(&t, NULL, reader, NULL) == 0);
    for (int i = 0; i < 100000; i++) {
        memset(pass, 'a' + i % 26, 63);
        assert(ov_wifi_add("Casa", pass) == OV_WIFI_ADDED);
        if (i % 2) assert(ov_wifi_add("Ufficio", pass) == OV_WIFI_ADDED);
        else ov_wifi_remove(2);
    }
    atomic_store(&s_quit, true);
    pthread_join(t, NULL);
    puts("PASS: saved Wi-Fi networks, card not ready and copies");
    return 0;
}
