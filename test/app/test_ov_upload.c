/* Host test of app/main/ov_upload_name.c and of the phone page (ov_upload_page.inc). SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ov_upload_name.h"
#include "ov_upload_page.inc"

static const char *name(const char *in)
{
    static char out[32];
    ov_upload_name(in, out, sizeof out, "percorso");
    return out;
}

static int count(const char *s, char c)
{
    int n = 0;
    for (; *s; s++) n += *s == c;
    return n;
}

int main(void)
{
    char fb[32];
    ov_upload_name("%C3%A8.gpx", fb, sizeof fb, "route");   /* nothing left: the fallback given */
    assert(strcmp(fb, "route") == 0);
    /* the two pages differ only in their texts: an apostrophe inside a text of the script would break it */
    const char *it = strstr(k_page_it, "<script>"), *en = strstr(k_page_en, "<script>");
    assert(it && en);
    for (const char *c = "'\"<>{}"; *c; c++) assert(count(it, *c) == count(en, *c));
    assert(count(k_page_it, '<') == count(k_page_en, '<') && count(k_page_it, '>') == count(k_page_en, '>'));
    assert(strstr(k_page_it, "<h2>Le tue corse</h2>") && strstr(k_page_en, "<h2>Your rides</h2>"));
    assert(!strstr(k_page_en, "Invia") && !strstr(k_page_en, "Scegli") && !strstr(k_page_en, "dispositivo"));
    assert(ov_upload_loose_first("lombardia.map") && ov_upload_loose_first("lombardia.ovroads"));
    assert(!ov_upload_loose_first("comuni.ovtowns"));
    assert(strcmp(name("Giro%20lago.GPX"), "Giro lago") == 0);
    assert(strcmp(name("../../CONFIG/ProductInfo.config"), "CONFIGProductInfoconfig") == 0);
    assert(strcmp(name("%2e%2e%2fa%00b.gpx"), "a") == 0);
    assert(strcmp(name("%C3%A8.gpx"), "percorso") == 0);
    assert(strcmp(name(""), "percorso") == 0);
    assert(strlen(name("abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz")) == 31);
    assert(strcmp(name("a%zz"), "azz") == 0);
    assert(ov_ride_file_ok("20261211-081500.fit"));
    assert(!ov_ride_file_ok("../config.fit") && !ov_ride_file_ok("a/b.fit") && !ov_ride_file_ok(".fit"));
    assert(!ov_ride_file_ok("20261211-081500.old") && !ov_ride_file_ok("a.fit.fit") && !ov_ride_file_ok("a%2e.fit"));
    char l[48];
    ov_ride_label("20261211-081500.fit", l, sizeof l);
    assert(strcmp(l, "11/12/2026 08:15") == 0);
    ov_ride_label("ride-1.fit", l, sizeof l);
    assert(strcmp(l, "ride-1.fit") == 0);
    char d[64];
    ov_upload_map_dir("lombardia.map", d, sizeof d);
    assert(strcmp(d, "europe/italy/lombardia") == 0);
    ov_upload_map_dir("valle-d-aosta.ovroads", d, sizeof d);
    assert(strcmp(d, "europe/italy/valle-d-aosta") == 0);
    ov_upload_map_dir("comuni.ovtowns", d, sizeof d);
    assert(strcmp(d, "europe/italy") == 0);
    ov_upload_map_dir("slovenia.ovroads", d, sizeof d);
    assert(strcmp(d, "europe/slovenia") == 0);
    ov_upload_map_dir("bergamo.map", d, sizeof d);
    assert(d[0] == 0);
    ov_upload_map_dir("lombardia.ovtowns", d, sizeof d);
    assert(strcmp(d, "europe/italy/lombardia") == 0);
    ov_upload_map_dir("bergamo.ovtowns", d, sizeof d);
    assert(d[0] == 0);
    puts("ok ov_upload_name");
    return 0;
}
