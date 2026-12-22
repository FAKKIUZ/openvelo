/* openvelo: English and Russian for the screens written in Italian. SPDX-License-Identifier: GPL-3.0-or-later
 * The Italian text is the key (ov_tr.inc). A file that includes this header after lvgl.h gets every label
 * translated; text with a format in it must be passed through ov_tr() before the format is applied.
 * Typed text must not be translated: (lv_label_set_text)(label, text) skips it. */
#pragma once
#include "lvgl.h"

const char *ov_tr(const char *italian);   /* unknown text (names, numbers) comes back as it is */
/* ov_tr() for a text field of `max` bytes: "" when the translation does not fit (cutting would split a letter) */
const char *ov_tr_fit(const char *italian, size_t max);

#define lv_label_set_text(label, text) (lv_label_set_text)((label), ov_tr(text))
