/* openvelo: the Czech letters the fonts have above Latin-1, the same as EXTRA in tools/gen_latin_font.py (test_l10n.py).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* `cp` is a Unicode code point. Each capital is followed by its small letter, one above it. */
static inline bool ov_czech(uint32_t cp)
{
    static const uint16_t k[] = { 0x10C, 0x10D, 0x10E, 0x10F, 0x11A, 0x11B, 0x147, 0x148, 0x158, 0x159, 0x160, 0x161,
                                  0x164, 0x165, 0x16E, 0x16F, 0x17D, 0x17E };
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++) if (k[i] == cp) return true;
    return false;
}
