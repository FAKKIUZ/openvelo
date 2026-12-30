# SPDX-License-Identifier: GPL-3.0-or-later
"""Icon masks come in a few size roles (GRAFICA proposal 7); the generated header must not grow another size, and no LV_SYMBOL_* glyph stands in for an icon."""
import pathlib
import re
import unittest

HDR = pathlib.Path(__file__).resolve().parents[2] / "app" / "main" / "ov_icons.h"
# 14 status bar, 17 list, 22 toolbar and button, 30 card, 32 popup, 48 big, 96 bike hero; 18 only for map markers (poi_*); 72 only for the arrows of the turns (turn_*), which ov_nav.c shrinks
SIZES = {14, 17, 22, 30, 32, 48, 96}
DECL = re.compile(r"extern const lv_image_dsc_t ov_icon_(\w+?)_(\d+);")


class IconSizes(unittest.TestCase):
    def test_sizes_are_roles(self):
        bad = []
        for name, size in DECL.findall(HDR.read_text(encoding="utf-8")):
            ok = int(size) in SIZES or (name.startswith("poi_") and int(size) == 18) or (name.startswith("turn_") and int(size) == 72)
            if not ok:
                bad.append("%s_%s" % (name, size))
        self.assertEqual(bad, [])

    def test_no_font_symbols(self):
        main = HDR.parent
        hits = []
        for f in sorted(main.iterdir()):
            if f.suffix not in (".c", ".inc", ".h"):
                continue
            for n, line in enumerate(f.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
                if "LV_SYMBOL_" in line:
                    hits.append("%s:%d" % (f.name, n))
        self.assertEqual(hits, [])

    def test_header_has_icons(self):
        self.assertGreater(len(DECL.findall(HDR.read_text(encoding="utf-8"))), 50)


if __name__ == "__main__":
    unittest.main()
