#!/usr/bin/env python3
"""Rides a loop into a second lap in the firmware simulator: "You have arrived" comes once at the end of every lap, and not
while the rider is off the route beside its end.

    make laps-page-test      (builds build/appsim first; not part of `make check`)

No maps needed. The cases run at the same time. The window is told by its tone, which the simulator writes in its log.
Standard library only.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import math
import os
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import guide_shots as g
import phone_page_test as p

SIDE = 260                                             # metres; the notice needs a route longer than 1 km
CORNERS = ((0, 0), (0, SIDE), (SIDE, SIDE), (SIDE, 0), (0, 0))   # east, north
KMH = 90
ARRIVED = "beep 2"                                     # OV_TONE_ARRIVED in app/main/ov_beep.h


def place(e, n): return 45.6940 + n / 111320, 9.6600 + e / 111320 / math.cos(math.radians(45.6940))


class Sim(p.Sim):
    def __init__(self, ridden):
        self.tmp = tempfile.TemporaryDirectory()
        d = os.path.join(self.tmp.name, "openvelo")
        os.makedirs(os.path.join(d, "routes"))
        with open(os.path.join(d, "LAYOUT"), "w") as f:
            f.write("openvelo-layout 1\n")
        with open(os.path.join(d, "routes/loop.gpx"), "w") as f:
            f.write('<gpx version="1.1"><trk><trkseg>%s</trkseg></trk></gpx>'
                    % "".join('<trkpt lat="%f" lon="%f"></trkpt>' % place(*c) for c in CORNERS))
        track = os.path.join(self.tmp.name, "track.txt")
        with open(track, "w") as f:
            f.write("".join("%f %f\n" % place(*c) for c in ridden))
        self.log = os.path.join(self.tmp.name, "log.txt")
        with open(self.log, "w") as log:
            self.p = g.subprocess.Popen([os.path.join(g.APP, "sim_app"), self.tmp.name, track], stdin=g.subprocess.PIPE,
                                        stdout=g.subprocess.PIPE, stderr=log, cwd=g.ROOT,
                                        env=dict(os.environ, OV_SIM_ROUTE="loop.gpx"))
        self.cmd("v 0")

    def arrivals(self):
        with open(self.log) as f:
            return f.read().split("\n").count(ARRIVED)


def start(s):
    s.cmd("t 1")
    s.wait(50)                                         # boot screen
    s.english()
    for _ in range(2):                                 # Next, Next: Home
        s.tap(120, 282)
    s.key(2)                                           # the ride starts
    s.cmd("v %d" % KMH)


def laps(s):
    start(s)
    lap_s = 4 * SIDE / (KMH / 3.6)
    s.until("the arrival of the first lap", lambda _: s.arrivals() == 1, int(lap_s * 10))
    s.key(1)                                           # closes the window, the ride goes on
    end = time.monotonic() + lap_s * 0.8               # by the clock, as the rider moves
    while time.monotonic() < end:
        s.wait(2)
        assert s.arrivals() == 1, "an arrival in the middle of the second lap"
    s.until("the arrival of the second lap", lambda _: s.arrivals() == 2, int(lap_s * 5))
    s.key(1)
    s.wait(40)                                         # standing at the end
    assert s.arrivals() == 2, "a second window for the same arrival"


def beside(s):
    """Along the last side 100 m from it, then to the end."""
    start(s)
    end = time.monotonic() + (2 * SIDE + 100) / (KMH / 3.6) + 1   # the last corner before the end, 100 m from it
    while time.monotonic() < end:
        s.wait(2)
        assert s.arrivals() == 0, "an arrival 100 m from the route"
    s.until("the arrival at the end", lambda _: s.arrivals() == 1, 200)


# laps: from the third corner, half of the first lap, all of the second
CASES = ((laps, CORNERS[2:] + CORNERS[1:]),
         (beside, (CORNERS[2], (SIDE, -100), (0, -100), (0, 0))))


def run(case, ridden, bad):
    s = Sim(ridden)
    shot = "laps_page_%s.png" % case.__name__
    try:
        case(s)
        print("ok:", case.__name__)
    except Exception as x:
        g.png(s.step(), os.path.join(g.APP, shot))
        bad.append("%s: %s (screen in build/appsim/%s)" % (case.__name__, x, shot))
    finally:
        s.close()


if __name__ == "__main__":
    bad = []
    g.together(run, CASES, bad)
    sys.exit("\n".join(bad) if bad else 0)
