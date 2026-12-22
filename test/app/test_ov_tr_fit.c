/* Host test of ov_tr_fit (app/main/ov_tr.c). SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "l10n.h"
#include "ov_tr.h"

static language_t s_lang;
language_t l10n_current(void) { return s_lang; }

int main(void)
{
    s_lang = LANG_IT;
    assert(!strcmp(ov_tr_fit("La mia bici", 23), "La mia bici"));
    s_lang = LANG_ES;
    assert(!strcmp(ov_tr_fit("La mia bici", 23), "Mi bici"));
    assert(!strcmp(ov_tr_fit("Nome mio", 23), "Nome mio"));   /* typed name: unchanged */
    s_lang = LANG_RU;
    assert(!ov_tr_fit("La mia bici", 23)[0]);                 /* 25 bytes: does not fit */
    assert(ov_tr_fit("La mia bici", 25)[0]);
    puts("test_ov_tr_fit: ok");
    return 0;
}
