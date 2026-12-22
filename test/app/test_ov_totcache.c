/* openvelo: host test of ov_totcache. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ov_totcache.h"

int main(void)
{
    ov_totride_t in[3] = {
        { .name = "a.fit", .size = 10, .metres = 1500, .ms = 60000, .ok = 1 },
        { .name = "bad.fit", .size = 5 },
        { .name = "b.fit", .size = 20, .metres = 2500, .ms = 90000, .vendor = 1, .ok = 1 },
    };
    ov_totride_t out[3];
    unsigned char buf[512];
    assert(ov_totcache_size(3) <= sizeof buf);
    size_t len = ov_totcache_encode(in, 3, buf);
    assert(len == ov_totcache_size(2));
    assert(ov_totcache_decode(buf, len, out, 3) == 2);
    assert(!strcmp(out[0].name, "a.fit") && out[0].size == 10 && out[0].metres == 1500 && out[0].ms == 60000);
    assert(!strcmp(out[1].name, "b.fit") && out[1].vendor == 1);

    assert(ov_totcache_decode(buf, len - 1, out, 3) == 0);   /* cut short */
    assert(ov_totcache_decode(buf, len, out, 1) == 0);       /* more rides than room */
    assert(ov_totcache_decode(buf, 3, out, 3) == 0);
    buf[0] ^= 1;
    assert(ov_totcache_decode(buf, len, out, 3) == 0);       /* not our file */
    buf[0] ^= 1;
    in[0].metres = NAN;
    len = ov_totcache_encode(in, 3, buf);
    assert(ov_totcache_decode(buf, len, out, 3) == 0);
    memset(in[2].name, 'x', sizeof in[2].name);
    len = ov_totcache_encode(&in[2], 1, buf);
    assert(ov_totcache_decode(buf, len, out, 3) == 0);       /* name without its end */
    len = ov_totcache_encode(in, 0, buf);
    assert(ov_totcache_decode(buf, len, out, 3) == 0);

    ov_totent_t e[2];
    int n = 0;
    ov_totcache_see(e, &n, 2, "a.fit", false, 10);
    ov_totcache_see(e, &n, 2, "a.fit", true, 10);            /* same name, the maker's folder: another ride */
    ov_totcache_see(e, &n, 2, "c.fit", false, 10);           /* list full */
    ov_totcache_see(e, &n, 2, "123456789012345678901234.fit", false, 1);
    assert(n == 2 && e[0].seen && !e[0].read && e[1].c.vendor);
    e[0].read = e[1].read = true;
    e[0].c.ok = e[1].c.ok = 1;
    ov_totcache_see(e, &n, 2, "a.fit", false, 10);
    assert(e[0].read);                                       /* unchanged: not read again */
    ov_totcache_see(e, &n, 2, "a.fit", false, 11);
    assert(!e[0].read && e[0].c.size == 11);                 /* changed: read again */
    assert(!ov_totcache_sweep(e, &n) && n == 2);
    e[0].seen = false;
    assert(ov_totcache_sweep(e, &n) && n == 1 && e[0].c.vendor);   /* deleted: the file must be written again */
    e[0].seen = false;
    e[0].c.ok = 0;
    assert(!ov_totcache_sweep(e, &n) && n == 0);             /* a ride never read was not in the file */
    puts("ov_totcache: OK");
    return 0;
}
