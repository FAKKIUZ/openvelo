/* Host test of app/main/ov_ancs.c. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ov_ancs.h"

static ov_ancs_t a;
static ov_ancs_msg_t m;
static uint8_t cmd[OV_ANCS_CMD_MAX];

static size_t attr(uint8_t *p, uint8_t id, const char *t)
{
    size_t n = strlen(t);
    p[0] = id; p[1] = (uint8_t)n; p[2] = (uint8_t)(n >> 8);
    memcpy(p + 3, t, n);
    return n + 3;
}
static size_t answer(uint8_t *p, uint32_t uid, const char *app, const char *title, const char *msg)
{
    size_t n = 5;
    p[0] = 0;
    for (int i = 0; i < 4; i++) p[1 + i] = (uint8_t)(uid >> (8 * i));
    n += attr(p + n, 0, app);
    n += attr(p + n, 1, title);
    n += attr(p + n, 3, msg);
    return n;
}
static uint32_t sent(void)   /* uid of the command that goes out; 0: none */
{
    return ov_ancs_next(&a, cmd) ? (uint32_t)cmd[1] | (uint32_t)cmd[2] << 8 | (uint32_t)cmd[3] << 16 | (uint32_t)cmd[4] << 24 : 0;
}
static bool clean(void)      /* no text left behind */
{
    for (size_t i = 0; i < sizeof a.rx; i++) if (a.rx[i]) return false;
    return a.rx_len == 0;
}

int main(void)
{
    uint8_t r[600];
    size_t n = answer(r, 0x04030201, "com.apple.mobilecal", "Riunione", "Alle 15");

    /* the command, byte by byte */
    assert(!ov_ancs_next(&a, cmd));
    ov_ancs_add(&a, 0x04030201);
    static const uint8_t want[] = { 0, 1, 2, 3, 4, 0, 1, 40, 0, 3, 100, 0 };
    assert(ov_ancs_next(&a, cmd) == sizeof want && !memcmp(cmd, want, sizeof want));
    assert(!ov_ancs_next(&a, cmd));
    ov_ancs_reset(&a);

    /* an answer cut in two at every point, and in single bytes; the write result before or after it */
    for (size_t cut = 0; cut <= n; cut++)
        for (int late = 0; late < 2; late++) {
            ov_ancs_add(&a, 0x04030201);
            assert(sent() == 0x04030201);
            if (!late) ov_ancs_written(&a, a.tag, true);
            bool first = ov_ancs_data(&a, r, cut, &m);
            assert(first == (cut == n));
            if (!first) assert(ov_ancs_data(&a, r + cut, n - cut, &m));
            assert(m.uid == 0x04030201 && !strcmp(m.app, "com.apple.mobilecal") && !strcmp(m.title, "Riunione") && !strcmp(m.msg, "Alle 15"));
            assert(clean() && a.busy == late);
            if (late) ov_ancs_written(&a, a.tag, true);
            assert(!a.busy);
        }
    ov_ancs_add(&a, 0x04030201); sent();
    for (size_t i = 0; i < n; i++) assert(ov_ancs_data(&a, r + i, 1, &m) == (i == n - 1));
    ov_ancs_written(&a, a.tag, true);

    /* a second notification in the middle of the first answer: both are read */
    ov_ancs_add(&a, 1); assert(sent() == 1); ov_ancs_written(&a, a.tag, true);
    n = answer(r, 1, "a.b.c", "Uno", "x");
    assert(!ov_ancs_data(&a, r, 10, &m));
    ov_ancs_add(&a, 2); ov_ancs_add(&a, 2); assert(sent() == 0);
    assert(ov_ancs_data(&a, r + 10, n - 10, &m) && m.uid == 1 && !strcmp(m.title, "Uno"));
    assert(sent() == 2);
    n = answer(r, 2, "a.b.c", "Due", "");
    assert(ov_ancs_data(&a, r, n, &m) && m.uid == 2 && !strcmp(m.title, "Due") && !m.msg[0]);
    assert(sent() == 0);                                    /* the write result is still missing */
    ov_ancs_written(&a, a.tag, true); assert(sent() == 0 && !a.busy);   /* asked once only */

    /* the notification is gone: the next one goes; the result of an old request changes nothing */
    ov_ancs_add(&a, 3); ov_ancs_add(&a, 4); assert(sent() == 3);
    uint32_t old = a.tag;
    ov_ancs_written(&a, old, false); assert(sent() == 4);
    ov_ancs_written(&a, old, false); assert(a.busy && a.uid == 4);

    /* no answer: dropped; the rest of its answer, late, does not spoil the next */
    n = answer(r, 4, "a.b.c", "Quattro", "testo");
    assert(!ov_ancs_data(&a, r, 12, &m));
    ov_ancs_timeout(&a); assert(!a.busy && clean());
    assert(!ov_ancs_data(&a, r + 12, n - 12, &m) && clean());
    ov_ancs_add(&a, 5); assert(sent() == 5);
    assert(!ov_ancs_data(&a, r + 12, n - 12, &m) && clean());
    assert(!ov_ancs_data(&a, r, n, &m) && clean());         /* a whole one of another request */
    n = answer(r, 5, "a.b.c", "Cinque", "testo");
    assert(ov_ancs_data(&a, r, n, &m) && m.uid == 5);
    ov_ancs_written(&a, a.tag, true);

    /* longest legal answer; longer than the buffer: dropped, the next one goes */
    char app[156], title[41], msg[101], big[401];
    memset(app, 'a', 155); app[155] = 0;
    memset(title, 't', 40); title[40] = 0;
    memset(msg, 'm', 100); msg[100] = 0;
    memset(big, 'b', 400); big[400] = 0;
    ov_ancs_add(&a, 6); ov_ancs_add(&a, 7); sent();
    n = answer(r, 6, app, title, msg);
    assert(ov_ancs_data(&a, r, n, &m) && strlen(m.app) == sizeof m.app - 1 && !strcmp(m.title, title) && !strcmp(m.msg, msg));
    ov_ancs_written(&a, a.tag, true);
    assert(sent() == 7);
    n = answer(r, 7, "a", "b", big);
    assert(!ov_ancs_data(&a, r, 200, &m) && !ov_ancs_data(&a, r + 200, n - 200, &m) && !a.busy && clean());

    /* a burst: the oldest go */
    for (uint32_t i = 1; i <= OV_ANCS_QUEUE + 2; i++) ov_ancs_add(&a, i);
    for (uint32_t i = 3; i <= OV_ANCS_QUEUE + 2; i++) { assert(sent() == i); ov_ancs_timeout(&a); }
    assert(sent() == 0);

    /* the phone leaves half way: nothing is left, and the old write result is not taken for a new one */
    ov_ancs_add(&a, 8); ov_ancs_add(&a, 9); sent();
    old = a.tag;
    n = answer(r, 8, "a.b.c", "Otto", "testo");
    ov_ancs_data(&a, r, 20, &m);
    ov_ancs_reset(&a); assert(clean() && !a.busy && sent() == 0);
    assert(!ov_ancs_data(&a, r + 20, n - 20, &m) && clean());
    ov_ancs_add(&a, 10); assert(sent() == 10);
    ov_ancs_written(&a, old, false); assert(a.busy);
    puts("test_ov_ancs: ok");
    return 0;
}
