#!/usr/bin/env python3
"""Opens the page of a route and of a ride in the firmware simulator: the elevation chart under the map, turned round by the switch.

    make elev-page-test      (builds build/appsim first; not part of `make check`)

No maps needed. The cases run at the same time. Standard library only.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import guide_shots as g
import phone_page_test as p

ROUTES, HISTORY = 95, 205                              # rows of Home, scrolled to its end


class Sim(p.Sim):
    def __init__(self, ele):                           # one route (level, then up to its last metre) and the made-up rides
        self.tmp = tempfile.TemporaryDirectory()
        d = os.path.join(self.tmp.name, "openvelo")
        for name in ("routes", "rides"):
            os.makedirs(os.path.join(d, name))
        with open(os.path.join(d, "LAYOUT"), "w") as f:
            f.write("openvelo-layout 1\n")
        at = [(45.6940 + i * 0.0002, 9.6600 + i * 0.0001) for i in range(150)]   # more points than the page keeps
        with open(os.path.join(d, "routes/climb.gpx"), "w") as f:
            f.write('<gpx version="1.1"><trk><trkseg>%s</trkseg></trk></gpx>' % "".join(
                '<trkpt lat="%f" lon="%f">%s</trkpt>' % (la, lo, "<ele>%d</ele>" % (100 + 3 * max(0, i - 75)) if ele else "")
                for i, (la, lo) in enumerate(at)))
        track = os.path.join(self.tmp.name, "track.txt")
        with open(track, "w") as f:
            f.write("".join("%f %f\n" % c for c in at))
        subprocess.run([sys.executable, "-B", "-I", os.path.join(g.ROOT, "sim/app/demo_rides.py"), track, os.path.join(d, "rides")],
                       check=True, stdout=subprocess.DEVNULL)
        self.p = subprocess.Popen([os.path.join(g.APP, "sim_app"), self.tmp.name, track], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, cwd=g.ROOT)

    def open(self, home_row, row):                     # from the first start to the page of a route or ride
        self.cmd("v 0")
        self.cmd("t 1")
        self.wait(50)                                  # boot screen
        self.english()
        for _ in range(2):                             # Next, Next: Home
            self.tap(120, 282)
        self.drag(120, 280, 120, 60)
        p.at_rest(self)
        self.tap(120, home_row)
        self.tap(100, row)
        p.at_rest(self)

    def scroll(self):
        self.drag(120, 230, 120, 130)
        p.at_rest(self)


def chart(raw):                                        # height of the pale blue under the line, from left to right
    def pale(c): return 22 < c[0] < 29 and c[2] >= 29 and c[2] - c[0] >= 3
    return [sum(pale(g.px(raw, x, y)) for y in range(70, 255)) for x in range(24, 217, 8)]


def blue(raw, x, y):
    r, _, b = g.px(raw, x, y)
    return r < 8 and b > 25


def switch(raw):                                       # off: its grey, next to the panel, from the bottom up
    for y in range(249, 130, -1):
        if g.px(raw, 212, y)[0] == 28 and g.px(raw, 170, y)[0] == 31:
            return y - 8
    raise AssertionError("no switch")


def route(s):
    s.open(ROUTES, 124)
    s.scroll()
    h = chart(s.step())
    assert h[0] == h[8] and h[-1] > h[0] + 25, "level, then up: %s" % h
    assert all(b >= a for a, b in zip(h, h[1:])), "never down: %s" % h
    y = switch(s.step())
    s.tap(198, y)
    assert blue(s.step(), 186, y), "the switch is not on"
    back = chart(s.step())
    assert max(abs(a - b) for a, b in zip(back, h[::-1])) <= 3, "not turned round: %s %s" % (h, back)
    s.tap(198, y)
    assert chart(s.step()) == h, "not turned back"


def no_elevation(s):
    s.open(ROUTES, 124)
    assert blue(s.step(), 30, 283), "the page of the route did not open"
    s.scroll()
    assert not any(chart(s.step())), "a chart without elevations"


def ride(s):
    s.open(HISTORY, 90)
    assert blue(s.step(), 20, 306), "Use route is not a main button"
    s.scroll()
    assert min(chart(s.step())) > 0, "no chart"


def run(case, bad):
    s = Sim(case is not no_elevation)
    try:
        case(s)
        print("ok:", case.__name__)
    except Exception as x:
        g.png(s.step(), os.path.join(g.APP, "elev_page_%s.png" % case.__name__))
        bad.append("%s: %s (screen in build/appsim/elev_page_%s.png)" % (case.__name__, x, case.__name__))
    finally:
        s.close()


if __name__ == "__main__":
    bad = []
    g.together(run, [(c,) for c in (route, no_elevation, ride)], bad)
    sys.exit("\n".join(bad) if bad else 0)
