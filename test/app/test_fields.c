/* Host test of app/main/fields.c: each average power cell shows its own length. SPDX-License-Identifier: GPL-3.0-or-later
 * Only the functions these fields call are here; the link leaves out the others (see the Makefile). */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fields.h"
#include "ov_hist.h"

static bool s_live = true;
bool ov_hist_power(int seconds, int *watts) { *watts = 200 + seconds; return s_live; }

static void shows(field_id_t id, const char *want)
{
    char b[24];
    field_value(id, b, sizeof b);
    if (strcmp(b, want)) fprintf(stderr, "field %d: %s, not %s\n", (int)id, b, want);
    assert(!strcmp(b, want));
}

int main(void)
{
    shows(FIELD_PWR_3S, "203");
    shows(FIELD_PWR_10S, "210");
    shows(FIELD_PWR_30S, "230");
    s_live = false;
    shows(FIELD_PWR_3S, "--");
    shows(FIELD_PWR_10S, "--");
    shows(FIELD_PWR_30S, "--");
    puts("PASS: average power fields");
    return 0;
}
