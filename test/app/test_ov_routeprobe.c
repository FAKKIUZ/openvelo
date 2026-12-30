/* The probe finds what the router finds, and counts. With a second argument "bench": the fixed searches on a real file.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <math.h>
#include <string.h>
#include "ov_routeprobe.h"

#define LAT 45600000            /* the made-up net of test_ov_router.py */
#define LON 9800000

int main(int argc, char **argv)
{
    assert(argc >= 2);
    ov_routeprobe_t p;
    if (argc > 2 && !strcmp(argv[2], "bench")) {
        for (int profile = 0; profile <= 2; profile += 2)
            for (int i = 0; i < ov_routeprobe_ncases; i++) {
                const ov_routeprobe_case_t *c = &ov_routeprobe_cases[i];
                ov_routeprobe_run(argv[1], c->from, c->to, profile, &p);
                ov_routeprobe_print(stdout, c->name, profile, ov_routeprobe_straight(c->from, c->to), &p);
            }
        return 0;
    }
    ov_pt_t from = { LAT + 10000, LON + 7700 }, to = { LAT + 10000, LON }, out[600];
    ov_routeprobe_run(argv[1], from, to, 0, &p);
    ov_router_t *r = ov_router_open(argv[1]);
    float len = 0;
    int n = ov_router_back(r, from, -1, &to, 1, 0, out, 600, &len);
    ov_router_close(r);
    assert(n >= 2 && p.result == n && fabsf(p.len_m - len) < 1);
    assert(p.nodes > 0 && p.reads > 0 && p.bytes > 0 && p.io_us <= p.total_us);
    ov_routeprobe_run(argv[1], from, (ov_pt_t){ LAT - 40000, LON }, 0, &p);
    assert(p.result == OV_ROUTER_NO_ROAD && !p.reads);      /* no road at the destination: no search */
    ov_routeprobe_run("/nonexistent", from, to, 0, &p);
    assert(p.result == OV_ROUTER_ERROR);
    puts("test_ov_routeprobe: ok");
    return 0;
}
