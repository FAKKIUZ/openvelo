#!/usr/bin/env python3
"""The climb page that opens by itself, in the firmware simulator: it goes back at the end of the climb also after a pause,
stays during a short time off the route, and goes away with its route.

    make climbauto-page-test      (builds build/appsim first; not part of `make check`)

No maps needed. The cases run at the same time. Standard library only.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import backwards_page_test as b
import guide_shots as g

ASIDE = 0.0009                                         # degrees of longitude: 70 m


class Sim(b.Sim):
    def __init__(self, track):                         # track: metres along the route, or (metres, degrees aside)
        self.tmp = tempfile.TemporaryDirectory()
        d = os.path.join(self.tmp.name, "openvelo")
        os.makedirs(os.path.join(d, "routes"))
        with open(os.path.join(d, "LAYOUT"), "w") as f:
            f.write("openvelo-layout 1\n")
        for name, grade in (("climb", 0.07), ("flat", 0)):
            with open(os.path.join(d, "routes/%s.gpx" % name), "w") as f:
                f.write('<gpx version="1.1"><trk><trkseg>%s</trkseg></trk></gpx>' % "".join(
                    '<trkpt lat="%s" lon="%s"><ele>%.1f</ele></trkpt>'
                    % (*b.place(m).split(), 100 + grade * (min(max(m, b.FOOT), b.TOP) - b.FOOT)) for m in range(0, b.LENGTH + 1, 20)))
        path = os.path.join(self.tmp.name, "track.txt")
        with open(path, "w") as f:
            for p in track:
                m, aside = p if isinstance(p, tuple) else (p, 0)
                lat, lon = b.place(m).split()
                f.write("%s %f\n" % (lat, float(lon) + aside))
        self.log = os.path.join(self.tmp.name, "log.txt")
        with open(self.log, "w") as log:
            self.p = g.subprocess.Popen([os.path.join(g.APP, "sim_app"), self.tmp.name, path], stdin=g.subprocess.PIPE,
                                        stdout=g.subprocess.PIPE, stderr=log, cwd=g.ROOT,
                                        env=dict(os.environ, OV_SIM_ROUTE="climb.gpx"))
        self.cmd("v 0")


def names(raw): return [g.px(raw, x, y) for y in range(30, 48) for x in range(0, 240)]   # the names of the first cells


def opened(s):                                         # from the second page, not the one shown when a page is not found
    b.start(s)
    s.wait(5)
    first = names(s.step())
    s.key(1)
    s.wait(5)
    s.before = names(s.step())
    assert s.before != first, "the second page has the same names: the test proves nothing"
    s.shot_to("before")
    s.until("the climb page", g.climb_page_open, 600)


def paused(s):                                         # stops in the climb, goes on: back to the page before at the end
    opened(s)
    s.cmd("v 0")
    s.key(2)
    s.wait(20)
    s.shot_to("paused")
    s.key(2)
    s.cmd("v %d" % b.KMH)
    s.until("the climb page after the pause", g.climb_page_open, 30)
    s.until("the page before the climb", lambda r: names(r) == s.before, 600)


def aside(s):                                          # about 10 s off the route: the page stays, without values
    opened(s)
    s.until("the climb page without values", b.no_climb, 300)
    s.shot_to("aside")
    s.until("its values again", g.climb_page_open, 300)


def other_route(s):                                    # a route without climbs, chosen in the pause
    opened(s)
    s.cmd("v 0")
    s.key(2)
    s.wait(20)
    s.tap(65, 186)                                     # Route
    s.tap(120, 185)                                    # the flat one, second in the list
    s.tap(120, 283)                                    # Apply
    s.key(2)
    s.until("the page before the climb", lambda r: names(r) == s.before, 100)


CASES = {paused: (0, b.LENGTH), aside: (0, 600, (640, ASIDE), (760, ASIDE), 800, b.LENGTH), other_route: (0, b.LENGTH)}


def run(case, bad):
    s = Sim(CASES[case])
    s.shot_to = lambda name: g.png(s.step(), os.path.join(g.APP, "climbauto_page_%s.png" % name))
    try:
        case(s)
        print("ok:", case.__name__)
    except Exception as x:
        s.shot_to(case.__name__)
        bad.append("%s: %s (screen in build/appsim/climbauto_page_%s.png)" % (case.__name__, x, case.__name__))
    finally:
        s.close()


if __name__ == "__main__":
    bad = []
    g.together(run, [(c,) for c in CASES], bad)
    sys.exit("\n".join(bad) if bad else 0)
