/* Host test of app/main/fields.c: each average power cell shows its own length, a graph its live value. SPDX-License-Identifier: GPL-3.0-or-later
 * Only the functions these fields call are here; the link leaves out the others (see the Makefile). */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fields.h"
#include "ov_hist.h"

static bool s_live = true;
bool ov_hist_power(int seconds, int *watts) { *watts = 200 + seconds; return s_live; }

void stats_get(stat_id_t id, stat_values_t *v) { memset(v, 0, sizeof *v); v->cur = 100 + id; v->valid = true; v->live = s_live; }
void stats_format(stat_id_t id, float v, bool valid, char *b, size_t n) { (void)id; snprintf(b, n, valid ? "%.0f" : "--", v); }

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
    shows(FIELD_HR_GRAPH, "102");     /* 100 + the statistic */
    shows(FIELD_PWR_GRAPH, "105");
    shows(FIELD_SPEED_GRAPH, "100");
    s_live = false;
    shows(FIELD_PWR_3S, "--");
    shows(FIELD_PWR_10S, "--");
    shows(FIELD_PWR_30S, "--");
    shows(FIELD_HR_GRAPH, "--");
    puts("PASS: average power and graph fields");
    return 0;
}
