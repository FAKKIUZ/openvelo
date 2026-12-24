#!/usr/bin/env python3
"""Smoke test of the interactive preview: keys, pointer, screens, HTTP front end. It checks navigation and that
frames change, not that the drawing is correct. SPDX-License-Identifier: GPL-3.0-or-later"""
import json
import os
import sys
import tempfile
import threading
import unittest
import urllib.error
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import server  # noqa: E402

BINARY, ROUTE = sys.argv[1:3]


MENU = [["k", 2], ["k", 1], ["k", 1], ["k", 2]]          # mini menu, then Riprendi, Stop, Home


def click(x, y):
    return [["p", x, y, 1], ["p", x, y, 0]]


class Preview(unittest.TestCase):
    def setUp(self):
        self.sim = server.Sim(BINARY, ROUTE)
        self.addCleanup(self.sim.close)

    def go(self, *events):
        return self.sim.step(list(events))[0]

    def test_keys_cycle_pages_and_menu(self):
        self.assertEqual([self.go(["k", 1]) for _ in range(4)], ["Sensori", "Mappa", "Salita", "Corsa"])
        self.assertEqual(self.go(["k", 0]), "Corsa")                    # top key: power only
        self.assertEqual(self.go(["k", 2]), "Mini menu")
        self.assertEqual(self.go(["k", 1], ["k", 1]), "Mini menu")      # Riprendi, Stop, Home
        self.assertEqual(self.go(["k", 2]), "Menu")
        self.assertEqual(self.go(["k", 1], ["k", 1], ["k", 2]), "Mappa")

    def test_pointer_menu_item_and_swipe(self):
        self.assertEqual(self.go(["k", 2]), "Mini menu")                # drawn once before the tap: it has no layout yet
        self.assertEqual(self.go(*click(60, 30), ["p", 60, 30, 0]), "Menu")   # Home; it waits for one more released read
        self.assertEqual(self.go(*click(120, 26 + 4 + 3 * 36 + 17)), "Salita")
        swipe = [["p", 200 - i * 20, 150, 1] for i in range(8)] + [["p", 60, 150, 0]]
        self.assertEqual(self.go(*swipe), "Corsa")

    def test_ride_advances_and_pause_stops_it(self):
        first = self.sim.step([])[1]
        moving = self.sim.step([["s", 1000, 60]])[1]
        self.assertNotEqual(first, moving)
        self.sim.step([["k", 2], ["s", 1000, 1]])                # pauses, mini menu open
        below_status = 26 * 240 * 2                     # the clock keeps running while paused
        paused = self.sim.step([["s", 500, 1]])[1][below_status:]
        self.assertEqual(paused, self.sim.step([["s", 1000, 60]])[1][below_status:])

    def corner(self, *events):
        frame = self.sim.step(list(events))[1]
        return frame[:2]                                # top left pixel: the screen background

    def settle(self):
        for _ in range(20):
            self.sim.step([["s", 100, 1]])
        return self.corner()

    def test_theme_manual_and_automatic(self):
        day, night = b"\xbe\xf7", b"\xa3\x10"          # F2F4F7 and 101418 of ov_theme.c, RGB565 little endian
        self.assertEqual(self.settle(), day)            # 10:00
        self.sim.step([["h", 1200]])
        self.assertEqual(self.settle(), night)
        self.sim.step([["t", 1]])
        self.assertEqual(self.settle(), day)
        self.sim.step([["t", 2], ["h", 600]])
        self.assertEqual(self.settle(), night)
        self.sim.step([["t", 0]])
        self.assertEqual(self.settle(), day)
        self.sim.step([["w", 2], ["h", 1200]])          # GPS lost: the last position is still used
        self.assertEqual(self.settle(), night)

    def test_theme_change_has_no_jump(self):
        """The red channel of the background only decreases from day to night, in several steps."""
        self.settle()
        seen = [31]
        self.sim.step([["t", 2]])
        for _ in range(20):
            seen.append(self.corner(["s", 60, 1])[1] >> 3)
        self.assertEqual(seen, sorted(seen, reverse=True))
        self.assertEqual(seen[-1], 0x10 >> 3)           # 101418
        self.assertGreater(len(set(seen)), 4)

    def test_whole_ride_on_every_page(self):
        for _ in range(4):
            for _ in range(40):
                self.sim.step([["s", 1000, 60]])
            self.go(["k", 1])

    def test_screen_files_pass_the_config_checker(self):
        self.assertEqual(server.check_pages(self.sim.pages()), [])
        self.assertEqual([p["name"] for p in self.sim.pages()][:1], [self.go()])

    def test_editor_saves_reorders_and_refuses_bad_pages(self):
        def page(name, *widgets):
            return {"format": "openvelo.screen", "version": 1, "minor": 0, "id": "p", "name": name,
                    "grid": {"columns": 4, "rows": 6}, "widgets": list(widgets)}

        def widget(i, kind, y, h):
            return {"id": "w%d" % i, "type": kind, "x": 0, "y": y, "w": 4, "h": h}

        with tempfile.TemporaryDirectory() as tmp:
            sim = server.Sim(BINARY, ROUTE, tmp)
            self.addCleanup(sim.close)
            pages = [page("P%d" % i, widget(0, "clock", 0, 2), widget(1, "map", 2, 4)) for i in range(10)]
            sim.save_pages(pages, 9)
            self.assertEqual(sim.step([])[0], "P9")
            self.assertEqual([sim.step([["k", 1]])[0] for _ in range(2)], ["Salita", "P0"])
            self.assertEqual(sim.step(MENU + [["k", 1]] * 15 + [["k", 2]])[0], "P0")   # menu wraps
            sim.save_pages([page("Solo mappa", widget(0, "map", 0, 6))], 0)
            self.assertEqual(sim.step([["z", 1]])[0], "Solo mappa")
            self.assertEqual(len(sim.pages()), 1)
            for bad in ([], pages + pages[:1], [page("x", widget(0, "map", 0, 3), widget(1, "map", 3, 3))],
                        [page("x", widget(0, "clock", 0, 7))]):
                with self.assertRaises(ValueError):
                    sim.save_pages(bad, 0)
            self.assertEqual(len(sim.pages()), 1)

    def test_http_front_end(self):
        web = server.make_server(self.sim, 0)
        threading.Thread(target=web.serve_forever, daemon=True).start()
        self.addCleanup(web.server_close)
        self.addCleanup(web.shutdown)
        url = "http://127.0.0.1:%d" % web.server_address[1]
        self.assertIn(b"<canvas", urllib.request.urlopen(url + "/").read())

        def post(body, headers):
            return urllib.request.urlopen(urllib.request.Request(url + "/step", json.dumps(body).encode(), headers))

        kind = {"Content-Type": "application/json"}
        reply = post([["k", 1]], kind)
        self.assertEqual((reply.headers["X-Screen"], len(reply.read())), ("Sensori", server.FRAME))
        for body, headers in (([["k", "0\nf"]], kind), ([["q"]], kind), ([], {"Content-Type": "text/plain"}),
                              ([], dict(kind, Host="evil.example"))):
            with self.assertRaises(urllib.error.HTTPError) as caught:
                post(body, headers)
            caught.exception.close()


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1])
