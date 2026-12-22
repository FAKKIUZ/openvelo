/* openvelo: see ov_tr.h. SPDX-License-Identifier: GPL-3.0-or-later */
#include <string.h>
#include "l10n.h"
#include "ov_tr.h"

/* Columns after the Italian key: the other languages in the order of language_t, without LANG_IT. */
static const struct { const char *it, *other[LANG_COUNT - 1]; } k_tr[] = {
#define T(it, ...) { it, { __VA_ARGS__ } },
#include "ov_tr.inc"
#undef T
};

const char *ov_tr(const char *italian)
{
    language_t lang = l10n_current();
    if (!italian || lang == LANG_IT) return italian;
    int col = lang < LANG_IT ? lang : lang - 1;
    for (size_t i = 0; i < sizeof k_tr / sizeof k_tr[0]; i++)
        if (!strcmp(italian, k_tr[i].it)) return k_tr[i].other[col] ? k_tr[i].other[col] : italian;
    return italian;
}

const char *ov_tr_fit(const char *italian, size_t max)
{
    const char *shown = ov_tr(italian);
    return shown && strlen(shown) <= max ? shown : "";
}
