# SPDX-License-Identifier: GPL-3.0-or-later
"""app_cfg_t bookkeeping (config.c): one size per version, last size = the _Static_assert, a migration line for the newest
fields, and the map layers are read through stored_layers() so the pause-menu POI switch is never bypassed."""
import pathlib
import re
import unittest

MAIN = pathlib.Path(__file__).resolve().parents[2] / "app" / "main"


class AppCfgVersion(unittest.TestCase):
    def setUp(self):
        self.src = (MAIN / "config.c").read_text(encoding="utf-8")

    def test_one_size_per_version(self):
        version = int(re.search(r"#define CFG_VERSION (\d+)", self.src).group(1))
        sizes = [int(x) for x in re.search(r"k_len_by_version\[\] = \{([^}]*)\}", self.src).group(1).split(",")]
        self.assertEqual(len(sizes), version)   # index 0..version-1: only older versions are upgraded
        self.assertEqual(sizes, sorted(sizes))
        self.assertLessEqual(sizes[-1], int(re.search(r"sizeof\(app_cfg_t\) == (\d+)", self.src).group(1)))

    def test_newest_fields_migrate(self):
        for n, field in ((40, "sound_muted"), (41, "map_poi_hidden"), (42, "notif_off"), (42, "bt_on")):
            self.assertRegex(self.src, r"tmp\.version < %d\) .*tmp\.%s = 0" % (n, field))

    def test_wifi_defaults_to_on(self):   # an old config had no switch: Wi-Fi must stay allowed
        self.assertRegex(self.src, r"tmp\.version < 43\) tmp\.wifi_on = 1")
        self.assertRegex(self.src, r"c->wifi_on = 1;")

    def test_auto_update_defaults_to_on(self):
        self.assertRegex(self.src, r"tmp\.version < 44\) tmp\.auto_update = 1")
        self.assertRegex(self.src, r"c->auto_update = 1;")

    def test_keys_of_home_and_menus(self):   # made from the ride keys, which version 25 fills in: after that line
        self.assertRegex(self.src, r"(?s)tmp\.version < 25\).*tmp\.version < 45\) ov_keys_from_ride\(tmp\.key_act, tmp\.key_home, tmp\.key_menu\)")

    def test_layers_go_through_stored_layers(self):
        mv = (MAIN / "mapview.c").read_text(encoding="utf-8")
        reads = [l for l in mv.splitlines() if "map_layers" in l and not l.lstrip().startswith("/*")]
        self.assertEqual(len(reads), 2, reads)   # stored_layers() and mapview_any_poi_on() only
        self.assertIn("map_poi_hidden", reads[0])


if __name__ == "__main__":
    unittest.main()
