#!/usr/bin/env python3
"""Takes the screenshots used by the user guides (docs/guide/images/) from the firmware simulator.

    sh sim/app/build.sh && sim/app/run.sh   (once, to prepare build/appsim: maps, routes, rides; stop the server)
    python3 -B -I sim/app/guide_shots.py [OUTDIR]

Starts its own simulator on a fresh card (no saved settings, English) and drives it with the same commands as the browser page.
The pictures are of the SIMULATOR, not of a device: made-up rides and position, OpenStreetMap map data.
Retake them whenever a screen they show changes (docs/guide/images/README.md lists which screen is in which file).
Standard library only. SPDX-License-Identifier: GPL-3.0-or-later
"""
import os
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
APP = os.path.join(ROOT, "build/appsim")
W, H = 240, 320


def png(raw, path):
    rows = bytearray()
    for y in range(H):
        rows.append(0)
        for x in range(W):
            v = raw[(y * W + x) * 2] | raw[(y * W + x) * 2 + 1] << 8
            r, g, b = v >> 11, (v >> 5) & 63, v & 31
            rows += bytes((r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b""))


class Sim:
    def __init__(self, out, route=None, prepared=True):
        self.out = out
        self.tmp = tempfile.TemporaryDirectory()
        card = os.path.join(self.tmp.name, "openvelo")
        src = os.path.join(APP, "card/openvelo")
        if prepared:
            os.makedirs(card)
        for name in os.listdir(src) if prepared else ():
            if name != "config":                       # no saved settings: first start, as on a new unit
                os.symlink(os.path.join(src, name), os.path.join(card, name))
        env = dict(os.environ, **({"OV_SIM_ROUTE": route} if route else {}))
        self.p = subprocess.Popen([os.path.join(APP, "sim_app"), self.tmp.name, os.path.join(APP, "track.txt")],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=env, cwd=ROOT)

    def step(self, lines=()):
        self.p.stdin.write(("\n".join(list(lines) + ["f"]) + "\n").encode())
        self.p.stdin.flush()
        return self.p.stdout.read(W * H * 2)

    def wait(self, n):                                 # n frames, 0.1 s each, the simulator follows the clock
        for _ in range(n):
            self.step()
            time.sleep(0.1)

    def tap(self, x, y):
        self.step(["p %d %d 1" % (x, y)])
        time.sleep(0.1)                                # a press shorter than this is not a click
        self.step(["p %d %d 0" % (x, y)])
        self.wait(25)                                  # shorter waits made taps land on the wrong screen

    def english(self):                                 # first start: the list opens on Italiano, English is above
        self.drag(120, 100, 120, 300)
        self.tap(120, 228)

    def drag(self, x1, y1, x2, y2):
        self.step(["p %d %d 1" % (x1, y1)])
        for i in range(1, 9):
            self.step(["p %d %d 1" % (x1 + (x2 - x1) * i // 8, y1 + (y2 - y1) * i // 8)])
            time.sleep(0.02)                           # a drag with no pauses is a flick: the list keeps moving
        for _ in range(3):                             # hold still before letting go: no flick, the list stops where the finger stopped
            self.step(["p %d %d 1" % (x2, y2)])
            time.sleep(0.1)
        self.step(["p %d %d 0" % (x2, y2)])
        self.wait(25)                                  # let the list stop moving before the next tap

    def wait_until(self, test, limit=600):            # the route is not always the same length: wait for the screen, not for a time
        for _ in range(limit):
            if test(self.step()):
                return
            self.wait(10)
        sys.exit("screen not reached")

    def key(self, k):
        self.step(["k %d 0" % k])
        self.wait(6)

    def cmd(self, c):
        self.step([c])

    def shot(self, name):
        self.wait(3)
        png(self.step(), os.path.join(self.out, name + ".png"))
        print(name)

    def close(self):
        self.p.stdin.close()
        self.p.terminate()
        self.p.wait()
        self.tmp.cleanup()


def px(raw, x, y):
    v = raw[(y * W + x) * 2] | raw[(y * W + x) * 2 + 1] << 8
    return v >> 11, (v >> 5) & 63, v & 31


def turn_card_open(raw):                               # the blue square of the turn card, top left
    r, g, b = px(raw, 22, 50)
    return b > 20 and r < 8


def climb_page_open(raw):                              # the orange climb profile, lower half
    n = sum(1 for y in range(200, 300) for x in range(240)
            if (lambda c: c[0] > 26 and 16 < c[1] < 36 and c[2] < 8)(px(raw, x, y)))
    return n > 1500


def together(run, cases, bad):                         # run(*case, bad) for every case at the same time
    def one(case):
        try:
            run(*case, bad)
        except (Exception, SystemExit) as x:           # no simulator, it is gone, or an exit: a thread that dies must not pass
            bad.append("%s: %r" % (getattr(case[0], "__name__", case[0]), x))
    jobs = [threading.Thread(target=one, args=(c,)) for c in cases]
    for j in jobs:
        j.start()
    for j in jobs:
        j.join()


def first_start_storage(out):                          # the first start on a card with no openvelo/
    s = Sim(out, prepared=False)
    s.cmd("t 1")
    s.wait(50)
    s.english()
    s.tap(120, 282)                                    # Next: prepare the storage
    s.shot("first-start-storage")
    s.close()


def main(out):
    os.makedirs(out, exist_ok=True)
    if not os.path.exists(os.path.join(APP, "sim_app")):
        sys.exit("run sim/app/build.sh and sim/app/run.sh first (builds build/appsim)")
    s = Sim(out)
    s.cmd("t 1")                                       # day theme
    s.wait(50)                                         # boot screen
    s.english()
    s.shot("first-start-language")
    s.tap(120, 282)                                    # Next: your data
    s.tap(120, 282)                                    # Next: Home
    s.shot("home")
    s.drag(120, 280, 120, 60)                          # Home, bottom
    s.tap(120, 205)                                    # History
    s.shot("history")
    s.tap(20, 47)                                      # back
    s.tap(120, 260)                                    # Settings
    s.shot("settings")
    s.drag(120, 230, 120, 130)                         # one short drag: the Map row is then at y=220
    s.tap(120, 220)                                    # Map
    s.shot("settings-map")
    s.drag(120, 280, 120, 60)
    s.drag(120, 280, 120, 60)                          # the end of the list: Rejoin, Useful places, Map layers, Manage maps
    s.shot("settings-map-end")
    s.close()

    first_start_storage(out)

    s = Sim(out)                                       # a ride on the demo route, 18 km/h
    s.cmd("t 1")
    s.wait(50)
    s.english()
    s.tap(120, 282)
    s.tap(120, 282)
    s.cmd("v 18")
    s.key(2)                                           # start (the simulator's key numbers: 0 power, 1 left, 2 right)
    s.wait_until(turn_card_open)                       # the first turn of the route
    s.shot("ride-turn-card")
    s.key(1)
    s.key(1)
    s.key(1)                                           # next page three times: the map
    s.wait(30)
    s.shot("ride-map-day")
    s.cmd("t 0")
    s.wait(10)
    s.shot("ride-map-night")
    s.close()

    s = Sim(out, "salita.gpx")                         # the climb page, on a route with a climb
    s.cmd("t 1")
    s.wait(50)
    s.english()
    s.tap(120, 282)
    s.tap(120, 282)
    s.cmd("v 30")
    s.key(2)
    s.wait(10)
    s.cmd("r")
    s.wait(10)
    s.key(1)
    s.key(1)
    s.key(1)                                           # the map; the climb page opens by itself when a climb starts
    s.wait_until(climb_page_open)
    s.wait(10)
    s.shot("climb")
    s.close()


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "docs/guide/images"))
