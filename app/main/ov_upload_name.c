/* openvelo: see ov_upload_name.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
#include <ctype.h>
#include <string.h>
#include <strings.h>
#include "ov_upload.h"
#include "ov_upload_name.h"

static int hex(int c)
{
    return isdigit(c) ? c - '0' : isxdigit(c) ? tolower(c) - 'a' + 10 : -1;
}

void ov_upload_name(const char *in, char *out, size_t size, const char *fallback)
{
    char plain[200];
    size_t n = 0;
    for (const char *p = in; *p && n < sizeof plain - 1; p++) {
        if (*p == '%' && hex((unsigned char)p[1]) >= 0 && hex((unsigned char)p[2]) >= 0) {
            plain[n++] = (char)(hex((unsigned char)p[1]) * 16 + hex((unsigned char)p[2]));
            p += 2;
        } else {
            plain[n++] = *p;
        }
    }
    plain[n] = 0;
    if (n >= 4 && strcasecmp(plain + n - 4, ".gpx") == 0) plain[n - 4] = 0;
    size_t o = 0;
    for (const char *p = plain; *p && o + 1 < size; p++) {
        unsigned char c = (unsigned char)*p;
        if (c < 0x80 && (isalnum(c) || c == '-' || c == '_' || (c == ' ' && o))) out[o++] = (char)c;
    }
    while (o && out[o - 1] == ' ') o--;
    out[o] = 0;
    if (!o) snprintf(out, size, "%s", fallback);
}

void ov_upload_map_dir(const char *name, char *out, size_t size)
{
    static const char *const regions[] = {   /* as in tools/maps/catalog.py */
        "abruzzo", "basilicata", "calabria", "campania", "emilia-romagna", "friuli-venezia-giulia", "lazio", "liguria",
        "lombardia", "marche", "molise", "piemonte", "puglia", "sardegna", "sicilia", "toscana", "trentino-alto-adige",
        "umbria", "valle-d-aosta", "veneto",
    };
    static const char *const countries[] = {   /* whole in one map, as in tools/maps/catalog.py */
        "albania", "andorra", "cyprus", "estonia", "kosovo", "latvia", "liechtenstein", "luxembourg", "malta",
        "moldova", "montenegro", "north-macedonia", "slovenia",
    };
    out[0] = 0;
    if (!strcmp(name, "comuni.ovtowns")) { snprintf(out, size, "europe/italy"); return; }
    const char *dot = strrchr(name, '.');
    if (!dot || (strcmp(dot, ".map") && strcmp(dot, ".ovroads") && strcmp(dot, ".ovtowns"))) return;
    for (size_t i = 0; i < sizeof regions / sizeof *regions; i++)
        if (strlen(regions[i]) == (size_t)(dot - name) && !strncmp(name, regions[i], (size_t)(dot - name))) {
            snprintf(out, size, "europe/italy/%s", regions[i]);
            return;
        }
    for (size_t i = 0; i < sizeof countries / sizeof *countries; i++)
        if (strlen(countries[i]) == (size_t)(dot - name) && !strncmp(name, countries[i], (size_t)(dot - name))) {
            snprintf(out, size, "europe/%s", countries[i]);
            return;
        }
}

bool ov_upload_loose_first(const char *name)
{
    return strcmp(name, "comuni.ovtowns") != 0;   /* ov_townsign.c reads europe/italy/ first */
}

bool ov_ride_file_ok(const char *name)
{
    size_t n = strlen(name);
    if (n < 5 || n > 40 || strcmp(name + n - 4, ".fit") != 0) return false;
    for (size_t i = 0; i < n - 4; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
    }
    return true;
}

void ov_ride_label(const char *name, char *out, size_t size)
{
    bool stamp = strlen(name) == 19 && name[8] == '-';
    for (int i = 0; stamp && i < 15; i++) if (i != 8 && (name[i] < '0' || name[i] > '9')) stamp = false;
    if (stamp) snprintf(out, size, "%.2s/%.2s/%.4s %.2s:%.2s", name + 6, name + 4, name, name + 9, name + 11);
    else snprintf(out, size, "%s", name);
}

void ov_upload_count(ov_upload_info_t *s, long i, long n, bool ok)
{
    if (n < 1 || n > UINT8_MAX || i < 1 || i > n) i = n = 1;
    if (i == 1) s->stored = 0;
    s->of = (uint8_t)n;
    if (ok) s->stored++;
    s->more = i < n;
    if (!s->more && s->stored) s->sends++;
}

void ov_upload_left(ov_upload_info_t *s)
{
    if (s->more && s->stored) s->sends++;
    s->more = false;
}
