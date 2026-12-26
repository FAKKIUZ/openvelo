#!/usr/bin/env python3
"""Rides a route with a climb the wrong way in the firmware simulator: the warning strip, and the climb page that stays closed.

    make backwards-page-test      (builds build/appsim first; not part of `make check`)

No maps needed. The cases run at the same time. Standard library only.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import os
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_page_test as e
import guide_shots as g
import phone_page_test as p

LENGTH, FOOT, TOP = 1500, 400, 1000                    # metres: flat, a climb of 7 %, flat
KMH = 60
NOTICE = "beep 8"                                      # OV_TONE_NOTICE in app/main/ov_beep.h


def place(m): return "%f %f" % (45.6940 + m / 111320, 9.6600)


class Sim(p.Sim):
    def __init__(self, track):                         # track: metres along the route, the rider goes from one to the next
        self.tmp = tempfile.TemporaryDirectory()
        d = os.path.join(self.tmp.name, "openvelo")
        os.makedirs(os.path.join(d, "routes"))
        with open(os.path.join(d, "LAYOUT"), "w") as f:
            f.write("openvelo-layout 1\n")
        with open(os.path.join(d, "routes/climb.gpx"), "w") as f:
            f.write('<gpx version="1.1"><trk><trkseg>%s</trkseg></trk></gpx>' % "".join(
                '<trkpt lat="%s" lon="%s"><ele>%.1f</ele></trkpt>' % (*place(m).split(), 100 + 0.07 * (min(max(m, FOOT), TOP) - FOOT))
                for m in range(0, LENGTH + 1, 20)))
        path = os.path.join(self.tmp.name, "track.txt")
        with open(path, "w") as f:
            f.write("".join(place(m) + "\n" for m in track))
        self.log = os.path.join(self.tmp.name, "log.txt")
        with open(self.log, "w") as log:
            self.p = g.subprocess.Popen([os.path.join(g.APP, "sim_app"), self.tmp.name, path], stdin=g.subprocess.PIPE,
                                        stdout=g.subprocess.PIPE, stderr=log, cwd=g.ROOT,
                                        env=dict(os.environ, OV_SIM_ROUTE="climb.gpx"))
        self.cmd("v 0")

    def notices(self):
        with open(self.log) as f:
            return f.read().split("\n").count(NOTICE)


def strip(raw):                                        # the amber box under the status bar
    seen = [g.px(raw, x, y) for y in range(34, 86, 4) for x in range(8, 232, 4)]
    return sum(1 for r, green, b in seen if r > 24 and green > 32 and b < 12) > len(seen) * 0.5


def no_climb(raw):                                     # a grey "--" in the four cells (a value is dark), a message and no profile under them
    values = sum(e.dark(raw, x, x + 100, y, y + 32) for x in (10, 130) for y in (50, 107))
    message = e.dark(raw, 60, 180, 215, 245)
    return values == 0 and message > 100 and e.dark(raw, 0, 240, 250, 312) == 0


def start(s):
    s.cmd("t 1")
    s.wait(50)                                         # boot screen
    s.english()
    for _ in range(2):                                 # Next, Next: Home
        s.tap(120, 282)
    s.key(2)                                           # the ride starts
    s.cmd("r")
    s.cmd("v %d" % KMH)
    s.begun = time.monotonic()


def never(s, what, test, seconds):                     # by the clock, as the rider moves
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if test(s.step()):
            raise AssertionError("seen: " + what)
        time.sleep(0.1)


def forwards(s):                                       # the climb page opens by itself, no strip
    start(s)
    end = time.monotonic() + 60
    while not g.climb_page_open(s.step()):
        assert time.monotonic() < end, "the climb page did not open"
        assert not strip(s.step()), "a strip on the right way"
        time.sleep(0.1)


def backwards(s):                                      # from the flat after the climb down into it, then round and up again
    start(s)
    before = s.notices()
    s.until("the strip", strip, 250)
    s.shot_to("strip")
    assert s.notices() == before + 1, "one tone for the strip"
    s.press(120, 60)
    s.until("the strip closed by a tap", lambda r: not strip(r), 20)
    s.cmd("v 0")                                       # still, or the pause asks "You are moving"
    still = time.monotonic()
    s.key(2)                                           # pause and on again: the same wrong way, already closed
    s.wait(20)
    s.shot_to("pause")
    s.key(2)
    s.cmd("v %d" % KMH)
    s.begun += time.monotonic() - still                # the stop is not part of the way down
    never(s, "the strip again after a pause", strip, 5)
    assert s.notices() == before + 1, "a second tone after a pause"
    end = time.monotonic() + 90                        # the climb page opens only on the way up: the rider has turned
    while not g.climb_page_open(s.step()):
        assert time.monotonic() < end, "the climb page did not open on the right way"
        time.sleep(0.1)
    down = (LENGTH - TURN) / (KMH / 3.6)
    assert time.monotonic() - s.begun > down, "the climb page opened on the way down"
    s.shot_to("up")


def values(s):                                         # starts in the climb: its page opens before the wrong way is told, then closes
    start(s)
    s.until("the climb page", g.climb_page_open, 80)
    s.shot_to("values")
    s.until("the strip", strip, 250)
    s.until("the climb page closed", lambda r: not g.climb_page_open(r), 20)   # its own clock: it may come after the strip
    s.press(120, 60)
    s.until("the strip closed by a tap", lambda r: not strip(r), 20)
    for _ in range(4):                                 # the other three data pages, then the climb page
        s.key(1)
    s.until("no climb values and Wrong way on the climb page", no_climb, 30)
    s.shot_to("no_values")


TURN = 600                                             # in the climb


def run(case, bad):
    s = Sim({forwards: (0, LENGTH), backwards: (LENGTH, TURN, LENGTH), values: (900, 0)}[case])
    s.shot_to = lambda name: g.png(s.step(), os.path.join(g.APP, "backwards_page_%s.png" % name))
    try:
        case(s)
        print("ok:", case.__name__)
    except Exception as x:
        g.png(s.step(), os.path.join(g.APP, "backwards_page_%s.png" % case.__name__))
        bad.append("%s: %s (screen in build/appsim/backwards_page_%s.png)" % (case.__name__, x, case.__name__))
    finally:
        s.close()


if __name__ == "__main__":
    bad = []
    jobs = [threading.Thread(target=run, args=(c, bad)) for c in (forwards, backwards, values)]
    for j in jobs:
        j.start()
    for j in jobs:
        j.join()
    sys.exit("\n".join(bad) if bad else 0)
