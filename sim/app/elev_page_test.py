#!/usr/bin/env python3
"""Opens the page of a route and of a ride in the firmware simulator: the elevation chart under the map, turned round by the switch;
and the choice of a route for an activity, which goes through that page.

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
from download_key_test import RIDE, riding

ROUTES, HISTORY = 95, 205                              # rows of Home, scrolled to its end


class Sim(p.Sim):
    def __init__(self, ele, base=100):                 # one route (level, then up to its last metre) and the made-up rides
        self.tmp = tempfile.TemporaryDirectory()
        d = os.path.join(self.tmp.name, "openvelo")
        for name in ("routes", "rides"):
            os.makedirs(os.path.join(d, name))
        with open(os.path.join(d, "LAYOUT"), "w") as f:
            f.write("openvelo-layout 1\n")
        at = [(45.6940 + i * 0.0002, 9.6600 + i * 0.0001) for i in range(150)]   # more points than the page keeps
        with open(os.path.join(d, "routes/climb.gpx"), "w") as f:
            f.write('<gpx version="1.1"><trk><trkseg>%s</trkseg></trk></gpx>' % "".join(
                '<trkpt lat="%f" lon="%f">%s</trkpt>' % (la, lo, "<ele>%.1f</ele>" % (base if i < 76 else 100 + 3 * (i - 75)) if ele else "")
                for i, (la, lo) in enumerate(at)))
        track = os.path.join(self.tmp.name, "track.txt")
        with open(track, "w") as f:
            f.write("".join("%f %f\n" % c for c in at))
        subprocess.run([sys.executable, "-B", "-I", os.path.join(g.ROOT, "sim/app/demo_rides.py"), track, os.path.join(d, "rides")],
                       check=True, stdout=subprocess.DEVNULL)
        self.p = subprocess.Popen([os.path.join(g.APP, "sim_app"), self.tmp.name, track], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, cwd=g.ROOT)

    def home(self):                                    # from the first start to Home
        self.cmd("v 0")
        self.cmd("t 1")
        self.wait(50)                                  # boot screen
        self.english()
        for _ in range(2):                             # Next, Next: Home
            self.tap(120, 282)
        p.at_rest(self)

    def open(self, home_row, row):                     # from the first start to the page of a route or ride
        self.home()
        self.drag(120, 280, 120, 60)
        p.at_rest(self)
        self.tap(120, home_row)
        self.tap(100, row)
        p.at_rest(self)

    def scroll(self):
        self.drag(120, 230, 120, 130)
        p.at_rest(self)


LEVEL = (0xD3 >> 3, 0xD9 >> 2, 0xE1 >> 3)
FILL = {LEVEL} | {(c >> 19, c >> 10 & 63, c >> 3 & 31) for c in (0x2E8B57, 0xD99A00, 0xE8650A, 0xC0261E, 0x6A1B6E)}   # then by gradient


def chart(raw):                                        # height of the colour under the line, from left to right
    return [sum(g.px(raw, x, y) in FILL for y in range(70, 255)) for x in range(24, 217, 8)]


def climbing(raw):                                     # is the ground in the colour of a climb, from left to right
    return [any(g.px(raw, x, y) in FILL - {LEVEL} for y in range(70, 255)) for x in range(24, 217, 8)]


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
    up = climbing(s.step())
    assert not any(up[:11]) and all(up[14:]), "colours: %s" % up
    y = switch(s.step())
    s.tap(198, y)
    assert not any(climbing(s.step())), "downhill in the colour of a climb"
    assert blue(s.step(), 186, y), "the switch is not on"
    back = chart(s.step())
    assert max(abs(a - b) for a, b in zip(back, h[::-1])) <= 3, "not turned round: %s %s" % (h, back)
    s.tap(198, y)
    assert chart(s.step()) == h, "not turned back"


def dark(raw, x0, x1, y0, y1):                         # pixels of a text
    return {(x, y) for x in range(x0, x1) for y in range(y0, y1) if g.px(raw, x, y)[0] < 20}


def texts(s):                                          # the page of a route: lowest, highest, and the pixels of the three distances
    s.open(ROUTES, 124)
    s.scroll()
    raw = s.step()
    low, end = (min(y for y in range(70, 255) if g.px(raw, x, y) in FILL) for x in (24, 216))
    foot = max(y for y in range(70, 255) if g.px(raw, 24, y) in FILL) + 1
    lowest = {(x, y - low) for x, y in dark(raw, 18, 90, low - 20, low - 4)}
    return lowest, dark(raw, 160, 224, end - 20, end - 4), [len(dark(raw, a, b, foot + 2, foot + 18)) for a, b in ((18, 40), (100, 140), (170, 222))]


def labels(s):                                         # below the sea by less than half a metre: "0 m", not "-0 m"
    lowest, highest, foot = texts(s)
    assert len(lowest) > 10 and len(highest) > 10 and min(foot) > 3, "a text is missing: %d %d %s" % (len(lowest), len(highest), foot)
    sea = Sim(True, 0)
    try:
        assert texts(sea)[0] == lowest, "-0.3 m is not written like 0 m"
    finally:
        sea.close()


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


def from_activity(s):                                  # the route of an activity: its page first, then "Use route"
    def tap(x, y):
        s.tap(x, y)
        p.at_rest(s)
        return s.step()

    def chosen(raw): return blue(raw, 120, 152)        # the border of the only route of the list

    ROUTE, FIRST, BACK, USE = (120, 160), (100, 180), (20, 48), (120, 283)
    s.home()
    tap(120, 150)                                      # the first activity
    assert not chosen(tap(*ROUTE)), "a route in use at the start"
    assert blue(tap(*FIRST), 30, 283), "the page of the route did not open"
    assert not chosen(tap(*BACK)), "only looking at a route must not choose it"
    tap(*FIRST)
    s.scroll()
    tap(198, switch(s.step()))
    raw = tap(*USE)
    assert blue(raw, 120, 32), "not back on the page of the activity"
    assert chosen(tap(*ROUTE)), "the route is not in use"
    tap(*FIRST)
    s.scroll()
    h = chart(s.step())
    assert h[0] > h[-1] + 25, "not used in reverse: %s" % h
    tap(*BACK)
    assert blue(tap(120, 97), 120, 32), "No route: not back on the page of the activity"
    assert not chosen(tap(*ROUTE)), "No route: still in use"


def spoil(s):
    with open(os.path.join(s.tmp.name, "openvelo/routes/climb.gpx"), "w") as f:
        f.write("not a route")


def only_message(s):                                   # the page of a file that cannot be read: no button and no switch
    p.at_rest(s)
    raw = s.step()
    assert sum(g.px(raw, x, y)[0] < 25 for y in range(120, 140) for x in range(40, 200)) > 40, "no message"
    assert not blue(raw, 30, 283), "a button"
    assert g.px(raw, 30, 208) == g.px(raw, 30, 245), "the switch"
    s.tap(120, 283)                                    # where the button would be
    p.at_rest(s)
    assert s.step()[g.W * 28 * 2:] == raw[g.W * 28 * 2:], "the page changed"


def unreadable_activity(s):
    spoil(s)
    s.home()
    for x, y in ((120, 150), (120, 160), (100, 180)):  # the first activity, Route, the only one
        s.tap(x, y)
        p.at_rest(s)
    only_message(s)


def unreadable_routes(s):
    spoil(s)
    s.open(ROUTES, 124)
    only_message(s)


def unreadable_pause(s):
    spoil(s)
    s.home()
    s.cmd(RIDE)
    s.until("the ride", riding, 60)
    s.cmd(RIDE)
    s.until("the pause page", lambda r: p.red(r, 64, 114) > 20, 30)
    for x, y in ((63, 165), (100, 124)):               # Route, the only one
        s.tap(x, y)
        p.at_rest(s)
    only_message(s)


def run(case, bad):
    s = Sim(case is not no_elevation, -0.3 if case is labels else 100)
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
    g.together(run, [(c,) for c in (route, labels, no_elevation, ride, from_activity, unreadable_activity,
                                     unreadable_routes, unreadable_pause)], bad)
    sys.exit("\n".join(bad) if bad else 0)
