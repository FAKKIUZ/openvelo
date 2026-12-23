# SPDX-License-Identifier: GPL-3.0-or-later
"""Only app/main/ov_net_esp.c turns the Wi-Fi on and off, and ov_conn_esp.c reads its signal. Everything else claims the
radio and goes through ov_net.h: two owners at once end in a crash or in a network that drops."""
import pathlib
import re
import unittest

MAIN = pathlib.Path(__file__).resolve().parents[2] / "app" / "main"
OWNER = "ov_net_esp.c"
SIGNAL = "ov_conn_esp.c"
RADIO = re.compile(r"\besp_wifi\w*|\besp_netif_create_default_wifi\w*|\besp_netif_create_wifi\b|\besp_event_loop_create_default\b")


def uses(text):
    return set(RADIO.findall(text))


class RadioOwner(unittest.TestCase):
    def test_only_the_owner_calls_the_driver(self):
        hits = {}
        for p in sorted(MAIN.rglob("*")):
            if p.suffix in (".c", ".h", ".inc") and p.name not in (OWNER, SIGNAL):
                found = uses(p.read_text(encoding="utf-8", errors="replace"))
                if found:
                    hits[p.name] = sorted(found)
        self.assertEqual(hits, {})

    def test_the_signal_file_only_reads(self):
        text = (MAIN / SIGNAL).read_text(encoding="utf-8")
        self.assertEqual(uses(text), {"esp_wifi", "esp_wifi_sta_get_rssi"})   # the header and the one call

    def test_the_rule_sees_a_call(self):
        self.assertIn("esp_wifi_init", uses((MAIN / OWNER).read_text(encoding="utf-8")))
        self.assertEqual(uses("ov_net_sta_on(); wifi_aid_busy();"), set())


if __name__ == "__main__":
    unittest.main()
