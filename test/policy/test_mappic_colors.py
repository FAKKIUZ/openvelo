# SPDX-License-Identifier: GPL-3.0-or-later
"""The drawing of the map in the data page editor (ov_mappic.c) uses only colours of the map (mapview.c)."""
import pathlib
import re
import unittest

MAIN = pathlib.Path(__file__).resolve().parents[2] / "app" / "main"


class MappicColors(unittest.TestCase):
    def test_colours_are_those_of_the_map(self):
        view = (MAIN / "mapview.c").read_text(encoding="utf-8")
        known = {int(h, 16) for h in re.findall(r"0x([0-9a-fA-F]{6})\b", view)}
        for r, g, b in re.findall(r"RGB\(0x(\w\w), 0x(\w\w), 0x(\w\w)\)", view):
            known.add(int(r + g + b, 16))
        pic = (MAIN / "ov_mappic.c").read_text(encoding="utf-8")
        used = {int(h, 16) for h in re.findall(r"0x([0-9a-fA-F]{6})\b", pic)}
        self.assertTrue(used)
        self.assertEqual(["%06x" % c for c in sorted(used - known)], [])


if __name__ == "__main__":
    unittest.main()
