#!/usr/bin/env python3
"""Puts the next turn cell on a page of the ride in the firmware simulator and checks it, the turn card and the messages.

    make turn-page-test      (builds build/appsim first; not part of `make check`)

No maps needed: without roads every sharp bend of the route is a turn. The cases run at the same time. Standard library only.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import os
import struct
import sys
import tempfile
import threading
import time
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_page_test as e
import guide_shots as g
import phone_page_test as p

# 300 m north, right, 300 m east, left, 300 m north
ROUTE = ((45.6940, 9.6600), (45.6967, 9.6600), (45.6967, 9.66385), (45.6994, 9.66385))
# the same with 40 m between the two corners
CLOSE = ((45.6940, 9.6600), (45.6967, 9.6600), (45.6967, 9.660513), (45.6994, 9.660513))
# and with 90 m, 150 m
SOON = ((45.6940, 9.6600), (45.6967, 9.6600), (45.6967, 9.661155), (45.6994, 9.661155))
CHAIN = ((45.6940, 9.6600), (45.6967, 9.6600), (45.6967, 9.661925), (45.6994, 9.661925))
TONE = 1                                               # OV_TONE_START in app/main/ov_beep.h
CELL = (204, 254)                                      # the rows of the arrow in a ride, third row of the page


class Sim(p.Sim):
    def __init__(self, directions=b"2", backwards=False, route=ROUTE):
        self.tmp = tempfile.TemporaryDirectory()
        d = os.path.join(self.tmp.name, "openvelo")
        os.makedirs(os.path.join(d, "config"))
        os.makedirs(os.path.join(d, "routes"))
        with open(os.path.join(d, "LAYOUT"), "w") as f:
            f.write("openvelo-layout 1\n")
        with open(os.path.join(d, "routes/bends.gpx"), "w") as f:
            f.write('<gpx version="1.1"><trk><name>Bends</name><trkseg>%s</trkseg></trk></gpx>'
                    % "".join('<trkpt lat="%f" lon="%f"></trkpt>' % q for q in route))
        body = struct.pack("<II", 1, 1)                # as ov_slot.c: magic, seq, len, crc of the three, then the data
        mode = directions
        with open(os.path.join(d, "config/turns-a.bin"), "wb") as f:
            f.write(b"OLS1" + body + struct.pack("<I", zlib.crc32(body + mode)) + mode)
        track = os.path.join(self.tmp.name, "track.txt")
        with open(track, "w") as f:
            f.write("".join("%f %f\n" % q for q in (route[::-1] if backwards else route)))
        self.log = os.path.join(self.tmp.name, "log.txt")   # the simulator writes its tones here
        with open(self.log, "w") as log:
            self.p = g.subprocess.Popen([os.path.join(g.APP, "sim_app"), self.tmp.name, track], stdin=g.subprocess.PIPE,
                                        stdout=g.subprocess.PIPE, stderr=log, cwd=g.ROOT,
                                        env=dict(os.environ, OV_SIM_ROUTE="bends.gpx"))
        self.cmd("v 0")

    def tones(self):                                   # of the turns; the start of a ride has the same one
        with open(self.log) as f:
            return f.read().split("\n").count("beep %d" % TONE)


def cell(raw): return e.blue(raw, 6, 54, *CELL) > 0.4   # the blue square of the arrow
def message(raw): return e.blue(raw, 0, 240, *CELL) == 0 and e.dark(raw, 20, 220, 226, 252) == 0 and grey(raw) > 60
def grey(raw): return sum(1 for y in range(226, 252) for x in range(20, 220) if g.px(raw, x, y)[1] < 40)
def width(raw):                                        # of the message: "Wrong way" 115 px, "No turn nearby" 150
    x = [x for x in range(20, 220) if any(g.px(raw, x, y)[1] < 40 for y in range(226, 252))]
    return x[-1] - x[0] if x else 0


def card(raw): return e.blue(raw, 12, 54, 38, 82) > 0.4


def then(raw): return e.blue(raw, 194, 220, 40, 64) > 0.4   # the smaller square of the turn after it
def then_small(raw): return e.blue(raw, 86, 112, 48, 74) > 0.4   # the same on the card with the arrow only


def never(s, what, test, frames):                      # a screen that must not come
    for _ in range(frames):
        if test(s.step()):
            raise AssertionError("seen: " + what)
        time.sleep(0.1)


def ride_for(s, seconds):                              # by the clock, as the rider moves: on a busy computer a frame takes longer
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        never(s, "a card on the page with the cell", card, 1)


def start(s, ahead=True):                              # the cell in place of the two values of the third row, then the ride
    e.open_page(s, 95)
    for x in (60, 180):
        s.tap(x, 200)
        s.until("chosen", e.widget)
        s.tap(210, 298)
        s.until("deleted", e.undo)
    s.tap(60, 200)
    s.until("the groups", e.picker)
    s.tap(*e.ROUTE)
    s.tap(120, 205)                                    # Next turn
    s.until("the page with the cell, live", lambda r: e.undo(r) and (not ahead or e.blue(r, 8, 46, 182, 220) > 0.4))
    s.shot_to("editor")
    s.cmd("k 2 0")                                     # the ride starts, the menus close
    s.cmd("r")                                         # from the start of the route


def ride(s):
    start(s)
    s.until("the turn in the cell", cell)              # 300 m away: before the card would come


def on(s):                                             # the card stays away from the page with the cell, and comes on another
    ride(s)
    s.shot_to("far")
    s.cmd("v 40")
    ride_for(s, 13)                                    # about 145 m: within the 200 m of the card
    s.cmd("v 0")
    never(s, "the card over the cell", card, 25)
    s.until("still in the cell", cell)
    s.shot_to("near")
    s.cmd("k 1 0")
    s.cmd("v 40")                                      # without the map the card shows 8 s from 200 m, then from 50 m on
    s.until("the card on another page", card, 200)


def brief(s):                                          # a page without the map and the cell: the card comes at 200 m, for 8 s
    ride(s)
    s.cmd("k 1 0")
    s.cmd("v 40")
    s.until("the card in sight of the turn", card, 200)
    never(s, "a second turn 300 m further on", then, 10)
    s.cmd("v 0")                                       # far from the 50 m where it stays
    s.until("no card after its 8 seconds", lambda r: not card(r), 150)


def ride_pair(s, second):                              # to the card in sight of two corners 40 m apart
    s.cmd("t 1")
    s.wait(50)                                         # boot screen
    s.english()
    for _ in range(2):                                 # Next, Next: Home
        s.tap(120, 282)
    s.key(2)                                           # the ride starts
    s.cmd("r")
    s.wait(5)
    s.quiet = s.tones()                                # the start
    s.cmd("v 40")
    if second:
        s.until("both turns on the card", lambda r: card(r) and second(r), 300)


def heard(s, n):
    s.wait(3)
    if s.tones() - s.quiet != n:
        raise AssertionError("tones: %d, not %d" % (s.tones() - s.quiet, n))


def chain(s):                                          # corners 150 m apart: the second has its own 8 s and its own tones
    ride_pair(s, None)
    s.until("the first turn", card, 300)
    never(s, "a second turn on the card", then, 5)
    s.until("no card after its 8 seconds", lambda r: not card(r), 150)
    s.until("the card at the first corner", card, 200)
    heard(s, 2)
    s.until("the tone of the second turn", lambda r: s.tones() - s.quiet == 3, 200)
    s.cmd("v 20")
    s.until("the card of the second turn", card, 10)
    s.until("no card after its 8 seconds", lambda r: not card(r), 150)
    heard(s, 3)
    s.until("the card at the second corner", card, 300)
    heard(s, 4)


def pair(s, second=then):                              # one card for both, then the second alone
    ride_pair(s, second)
    s.shot_to("both")
    s.cmd("v 15")
    s.until("the second turn alone", lambda r: card(r) and not second(r), 900)
    heard(s, 3)                                        # in sight, at the corner, and one for the second turn
    s.shot_to("second")
    never(s, "the card gone before the second corner", lambda r: not card(r), 20)
    heard(s, 3)


def pair_small(s): pair(s, then_small)                 # the card with the arrow only


def pair_tap(s):                                       # the card closed just before the first corner: the second one has its own
    ride_pair(s, then)
    s.until("no card after its 8 seconds", lambda r: not card(r), 150)
    s.until("the card at the first corner", lambda r: card(r) and then(r), 200)
    s.cmd("v 10")
    s.tap(120, 60)
    s.until("closed by the tap", lambda r: not card(r), 5)
    s.until("the second turn alone", lambda r: card(r) and not then(r), 400)


def soon_tap(s):                                       # a second turn 90 m on has one tone: its card, once closed, stays closed
    ride_pair(s, then)
    s.until("the second turn alone", lambda r: card(r) and not then(r), 400)
    s.cmd("v 10")
    s.tap(120, 60)
    s.until("closed by the tap", lambda r: not card(r), 5)
    never(s, "the card again at 50 m", card, 150)      # 15 s at 10 km/h: from about 70 m to 30 m
    heard(s, 3)


def off(s):                                            # directions off: the cell works, no card anywhere
    ride(s)
    s.cmd("v 40")
    ride_for(s, 13)
    s.cmd("v 0")
    s.until("the turn in the cell", cell)
    s.cmd("t 0")
    s.shot_to("night")
    s.cmd("t 1")
    s.cmd("k 1 0")
    never(s, "a card with the directions off", card, 40)


def messages(s):                                       # no satellites, then the turn again; after the last turn nothing is ahead
    ride(s)
    s.cmd("g 1")
    s.until("a message without satellites", message)
    s.shot_to("no-gps")
    s.cmd("g 0")
    s.until("the turn is back", cell)
    s.cmd("v 100")
    s.until("nothing ahead", message, 450)
    s.shot_to("none")


def backwards(s):                                      # from the end of the route to its start: every turn is behind
    start(s, ahead=False)
    s.cmd("v 60")
    ride_for(s, 13)                                    # it is told after 10 s, before the first corner (18 s)
    s.until("Wrong way in the cell", lambda r: message(r) and 105 < width(r) < 130)
    s.shot_to("cell")
    end = time.monotonic() + 20                        # past the first corner: before, an arrow to it came here
    while time.monotonic() < end:
        never(s, "a turn behind the rider in the cell", cell, 1)
    s.cmd("k 1 0")
    never(s, "a card for a turn behind the rider", card, 100)


def run(case, bad):
    route = {pair: CLOSE, pair_small: CLOSE, pair_tap: CLOSE, soon_tap: SOON, chain: CHAIN}.get(case, ROUTE)
    s = Sim({off: b"0", pair_small: b"1"}.get(case, b"2"), case is backwards, route)
    s.shot_to = lambda name: (s.wait(8), g.png(s.step(), os.path.join(OUT, "turn_page_%s_%s.png" % (case.__name__, name))))
    try:
        case(s)
        print("ok:", case.__name__)
    except Exception as x:
        g.png(s.step(), os.path.join(g.APP, "turn_page_%s.png" % case.__name__))
        bad.append("%s: %s (screen in build/appsim/turn_page_%s.png)" % (case.__name__, x, case.__name__))
    finally:
        s.close()


OUT = g.APP                                            # pictures to look at: build/appsim/turn_page_*.png

if __name__ == "__main__":
    bad = []
    jobs = [threading.Thread(target=run, args=(c, bad)) for c in (on, brief, pair, pair_small, pair_tap, soon_tap, chain, off, messages, backwards)]
    for j in jobs:
        j.start()
    for j in jobs:
        j.join()
    sys.exit("\n".join(bad) if bad else 0)
