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
static size_t name_answer(uint8_t *p, const char *id, const char *name)
{
    p[0] = 1;
    strcpy((char *)p + 1, id);
    return 2 + strlen(id) + attr(p + 2 + strlen(id), 0, name);
}
static uint32_t sent(void)   /* uid of the command that goes out; 0: none */
{
    return ov_ancs_next(&a, cmd, 253) ? (uint32_t)cmd[1] | (uint32_t)cmd[2] << 8 | (uint32_t)cmd[3] << 16 | (uint32_t)cmd[4] << 24 : 0;
}
static bool clean(void)      /* no text left behind */
{
    for (size_t i = 0; i < sizeof a.rx; i++) if (a.rx[i]) return false;
    return a.rx_len == 0;
}

static ov_ancs_name_t names[OV_ANCS_NAMES];
static uint8_t r2[600];
/* A whole notification of this app; the name it comes with */
static const char *notif(const char *app)
{
    ov_ancs_add(&a, 77);
    assert(sent() == 77);
    ov_ancs_written(&a, a.tag, true);
    size_t n = answer(r2, 77, app, "t", "x");
    assert(ov_ancs_data(&a, r2, n, &m) == OV_ANCS_NOTIF && !strcmp(m.title, "t"));
    return m.name;
}
static bool asks(const char *id)   /* the next command asks the name of this app */
{
    size_t n = strlen(id);
    return ov_ancs_next(&a, cmd, 253) == n + 3 && cmd[0] == 1 && !memcmp(cmd + 1, id, n + 1) && cmd[n + 2] == 0;
}
static ov_ancs_got_t named(const char *id, const char *name)
{
    ov_ancs_written(&a, a.tag, true);
    size_t n = name_answer(r2, id, name);
    return ov_ancs_data(&a, r2, n, &m);
}
static bool idle(void) { return !a.busy && !ov_ancs_next(&a, cmd, 253); }

static void name_cases(void)
{
    static const char cal[] = "com.apple.mobilecal", wa[] = "net.whatsapp.WhatsApp";
    ov_ancs_reset(&a);
    a.names = names;

    /* the first notification does not wait for the name; the name comes in two pieces cut at every point; then it is known */
    for (size_t cut = 0; cut <= 24 + strlen("Calendario"); cut++) {
        assert(!notif(cal)[0] && asks(cal));
        ov_ancs_written(&a, a.tag, true);
        size_t n = name_answer(r2, cal, "Calendario");
        assert(n == 24 + strlen("Calendario"));
        ov_ancs_got_t first = ov_ancs_data(&a, r2, cut, &m);
        assert(first == (cut == n ? OV_ANCS_NAME : OV_ANCS_NONE));
        if (!first) assert(ov_ancs_data(&a, r2 + cut, n - cut, &m) == OV_ANCS_NAME);
        assert(!strcmp(m.app, cal) && !strcmp(m.name, "Calendario") && !m.title[0] && clean() && idle());
        assert(!strcmp(notif(cal), "Calendario") && idle());
        ov_ancs_reset(&a);              /* the phone left: asked again */
        assert(a.names == names && !names[0].id[0]);
    }

    /* notifications go before names; one of the same app while its name is asked does not ask twice */
    notif(cal); notif(wa);
    ov_ancs_add(&a, 5); assert(sent() == 5); ov_ancs_timeout(&a);
    assert(asks(cal));
    ov_ancs_add(&a, 6); assert(sent() == 0);
    assert(named(cal, "Calendario") == OV_ANCS_NAME && sent() == 6);
    ov_ancs_written(&a, a.tag, true);
    size_t n = answer(r2, 6, wa, "t", "x");
    assert(ov_ancs_data(&a, r2, n, &m) == OV_ANCS_NOTIF && !m.name[0]);
    assert(asks(wa) && named(wa, "WhatsApp") == OV_ANCS_NAME && idle());

    /* no name: error, silence, empty, too long for the buffer. Not asked again until the phone comes back */
    notif("a.error"); assert(asks("a.error")); ov_ancs_written(&a, a.tag, false); assert(!notif("a.error")[0] && idle());
    notif("a.silence"); assert(asks("a.silence")); ov_ancs_timeout(&a); assert(!notif("a.silence")[0] && idle());
    notif("a.empty"); assert(asks("a.empty") && named("a.empty", "") == OV_ANCS_NONE); assert(!notif("a.empty")[0] && idle());
    char big[401]; memset(big, 'b', 400); big[400] = 0;
    notif("a.big"); assert(asks("a.big") && named("a.big", big) == OV_ANCS_NONE); assert(!notif("a.big")[0] && idle());
    /* a name longer than its place is cut */
    big[60] = 0;
    notif("a.long"); assert(asks("a.long") && named("a.long", big) == OV_ANCS_NAME && strlen(m.name) == OV_ANCS_NAME_MAX - 1);

    /* the late name of another app is not taken for this one, and does not spoil it */
    notif("a.one"); assert(asks("a.one")); ov_ancs_timeout(&a);
    notif("a.two"); assert(asks("a.two"));
    n = name_answer(r2, "a.one", "Uno");
    assert(!ov_ancs_data(&a, r2, n, &m) && clean());
    assert(named("a.two", "Due") == OV_ANCS_NAME && !strcmp(m.name, "Due"));

    /* the longest id is asked whole, a longer one is not asked; a command the link would cut waits */
    char id[OV_ANCS_ID_MAX + 1];
    memset(id, 'i', sizeof id); id[OV_ANCS_ID_MAX] = 0;
    notif(id); assert(idle());
    id[OV_ANCS_ID_MAX - 1] = 0;
    notif(id); assert(!ov_ancs_next(&a, cmd, 20) && asks(id) && named(id, "Lungo") == OV_ANCS_NAME);

    /* more apps than places: the oldest goes, also when none was asked yet */
    ov_ancs_reset(&a);
    for (int i = 0; i <= OV_ANCS_NAMES; i++) { char x[16]; snprintf(x, sizeof x, "b.%d", i); notif(x); }
    for (int i = 1; i <= OV_ANCS_NAMES; i++) { char x[16]; snprintf(x, sizeof x, "b.%d", i); assert(asks(x) && named(x, x) == OV_ANCS_NAME); }
    assert(idle() && !strcmp(notif("b.1"), "b.1") && !notif("b.0")[0] && asks("b.0"));

    /* the phone leaves while a name is asked */
    uint32_t old = a.tag;
    ov_ancs_reset(&a); ov_ancs_written(&a, old, false);
    assert(idle() && !named("b.0", "Zero"));
}

int main(void)
{
    uint8_t r[600];
    size_t n = answer(r, 0x04030201, "com.apple.mobilecal", "Riunione", "Alle 15");

    /* the command, byte by byte */
    assert(!ov_ancs_next(&a, cmd, 253));
    ov_ancs_add(&a, 0x04030201);
    static const uint8_t want[] = { 0, 1, 2, 3, 4, 0, 1, 40, 0, 3, 100, 0 };
    assert(ov_ancs_next(&a, cmd, 253) == sizeof want && !memcmp(cmd, want, sizeof want));
    assert(!ov_ancs_next(&a, cmd, 253));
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
    name_cases();
    puts("test_ov_ancs: ok");
    return 0;
}
