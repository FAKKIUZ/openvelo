/* Host test of app/main/ov_blebond.c. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ov_blebond.h"

#define RS 10

static void fill(unsigned char *p, int n, int seed) { for (int i = 0; i < n; i++) p[i] = (unsigned char)(seed + i * 7); }

int main(void)
{
    unsigned char our[2 * RS], peer[1 * RS], blk[256], o2[OV_BLEBOND_MAX * RS], p2[OV_BLEBOND_MAX * RS];
    int no = 0, np = 0;
    fill(our, sizeof our, 1);
    fill(peer, sizeof peer, 100);

    size_t n = ov_blebond_pack(blk, sizeof blk, RS, our, 2, peer, 1);
    assert(n == 12 + 3 * RS);
    assert(ov_blebond_unpack(blk, n, RS, o2, &no, p2, &np));
    assert(no == 2 && np == 1 && !memcmp(o2, our, sizeof our) && !memcmp(p2, peer, sizeof peer));

    /* empty */
    n = ov_blebond_pack(blk, sizeof blk, RS, NULL, 0, NULL, 0);
    assert(n == 12 && ov_blebond_unpack(blk, n, RS, o2, &no, p2, &np) && no == 0 && np == 0);

    /* does not fit / bad counts / bad size */
    assert(ov_blebond_pack(blk, 20, RS, our, 2, peer, 1) == 0);
    assert(ov_blebond_pack(blk, sizeof blk, RS, our, OV_BLEBOND_MAX + 1, peer, 0) == 0);
    assert(ov_blebond_pack(blk, sizeof blk, RS, our, -1, peer, 0) == 0);
    assert(ov_blebond_pack(blk, sizeof blk, 0, our, 1, peer, 1) == 0);
    assert(ov_blebond_pack(blk, sizeof blk, RS, NULL, 1, peer, 1) == 0);

    /* damaged: wrong rec_size, short, long, bad magic, bad version, count too big; counts untouched */
    n = ov_blebond_pack(blk, sizeof blk, RS, our, 2, peer, 1);
    no = 7; np = 8;
    assert(!ov_blebond_unpack(blk, n, RS + 1, o2, &no, p2, &np));
    assert(!ov_blebond_unpack(blk, n - 1, RS, o2, &no, p2, &np));
    assert(!ov_blebond_unpack(blk, n + 1, RS, o2, &no, p2, &np));
    assert(!ov_blebond_unpack(blk, 5, RS, o2, &no, p2, &np));
    unsigned char bad[256];
    memcpy(bad, blk, n); bad[0] ^= 1;
    assert(!ov_blebond_unpack(bad, n, RS, o2, &no, p2, &np));
    memcpy(bad, blk, n); bad[4] = 2;
    assert(!ov_blebond_unpack(bad, n, RS, o2, &no, p2, &np));
    memcpy(bad, blk, n); bad[8] = OV_BLEBOND_MAX + 1;
    assert(!ov_blebond_unpack(bad, n, RS, o2, &no, p2, &np));
    assert(no == 7 && np == 8);

    /* full: OV_BLEBOND_MAX of each kind */
    unsigned char fa[OV_BLEBOND_MAX * RS], fb[OV_BLEBOND_MAX * RS], fo[OV_BLEBOND_MAX * RS], fp[OV_BLEBOND_MAX * RS], big[12 + 2 * OV_BLEBOND_MAX * RS];
    fill(fa, sizeof fa, 3);
    fill(fb, sizeof fb, 50);
    n = ov_blebond_pack(big, sizeof big, RS, fa, OV_BLEBOND_MAX, fb, OV_BLEBOND_MAX);
    assert(n == sizeof big);
    assert(ov_blebond_unpack(big, n, RS, fo, &no, fp, &np) && no == OV_BLEBOND_MAX && np == OV_BLEBOND_MAX);
    assert(!memcmp(fo, fa, sizeof fa) && !memcmp(fp, fb, sizeof fb));
    assert(ov_blebond_pack(big, sizeof big - 1, RS, fa, OV_BLEBOND_MAX, fb, OV_BLEBOND_MAX) == 0);   /* one byte short */

    puts("ov_blebond: ok");
    return 0;
}
