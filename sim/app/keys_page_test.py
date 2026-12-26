#!/usr/bin/env python3
"""Presses and holds the keys in the firmware simulator: on Home, in the settings, during a ride and paused.

    make keys-page-test      (builds build/appsim first; not part of `make check`)

The simulator has no real hold time: it sends the frames of the nRF one by one (2 = held, still down, 3 = let go).
No maps needed. Standard library only. SPDX-License-Identifier: GPL-3.0-or-later
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import guide_shots as g
import phone_page_test as p
from download_key_test import blue, riding

POWER, LEFT, RIGHT = 0, 1, 2       # board_cc700pro.h
CLICK, DOWN, UP = 0, 2, 3


def dark(raw): return not any(raw)                     # the black cover over everything
def dimmed(raw): return g.px(raw, 4, 316)[1] < 40      # a window over the page (theme day)
def lit(raw): return not dark(raw) and not dimmed(raw)
def title(raw):                                        # "Settings", between where the icon and the text of a row of Home are
    return sum(1 for y in range(36, 60) for x in range(52, 59) if g.px(raw, x, y)[1] < 32) > 8

def paused(raw): return p.red(raw, 74, 104) > 20       # "End ride", in red


class Sim(p.Sim):
    def __init__(self):
        super().__init__()
        self.cmd("v 0")
        self.cmd("t 1")
        self.wait(50)                                  # boot screen
        self.english()
        for _ in range(2):                             # Next, Next: Home
            self.tap(120, 282)

    def k(self, key, how=CLICK):
        self.cmd("k %d %d" % (key, how))
        self.wait(6)
        return self.step()

    def settings(self):
        self.drag(120, 280, 120, 60)
        self.tap(120, 260)
        assert title(self.step()), "the settings did not open"


def home(s):
    assert dark(s.k(POWER)), "the power key does not switch the screen off on Home"
    assert lit(s.k(RIGHT)) and not riding(s.step()), "the key that wakes the screen must do nothing else"
    s.k(POWER)
    s.press(120, 200)
    s.wait(5)
    assert lit(s.step()), "a touch does not wake the screen"
    assert dimmed(s.k(POWER, DOWN)), "no power off question while the key is down"
    s.k(POWER, UP)
    assert dimmed(s.step()), "the release closed the question"
    s.k(LEFT)
    assert lit(s.step())


def menu(s):
    s.settings()
    assert dark(s.k(POWER)), "the power key does not switch the screen off in the settings"
    assert title(s.k(LEFT)), "the key that wakes the screen went back"
    assert not title(s.k(LEFT)), "the left key does not go back"


def ride(s):
    assert riding(s.k(RIGHT)), "the ride did not start"
    assert not dark(s.k(RIGHT, DOWN)) and dimmed(s.step()), "no end of ride question while the key is down"
    s.k(LEFT)                                          # cancelled with the key still down
    assert not dimmed(s.k(RIGHT, DOWN)), "a second question for the same hold"
    s.k(RIGHT, UP)
    assert not dimmed(s.step()), "a question at the release"
    s.k(RIGHT)                                         # pause
    assert dimmed(s.k(RIGHT, DOWN)), "no question from the pause page"
    s.k(RIGHT, UP)
    s.k(LEFT)
    s.k(RIGHT)                                         # resumed
    assert riding(s.step()), "not riding again"


def restart(s):
    s.settings()                                       # Cancel would leave this page open
    s.k(POWER, 1)
    s.tap(120, 175)                                    # Restart, the button in the middle
    s.wait(50)
    assert lit(s.step()) and not title(s.step()), "no Home after the restart"


def choose(s):                                         # Settings > Buttons
    s.settings()
    for _ in range(4):
        s.drag(120, 280, 120, 60)
    s.tap(120, 227)
    s.drag(120, 280, 120, 170)
    s.tap(120, 223)                                    # Home, left key
    s.tap(120, 252)                                    # Control centre
    s.k(LEFT)
    for _ in range(3):
        s.drag(120, 280, 120, 60)
    s.tap(120, 157)                                    # other pages, left key
    s.tap(120, 198)                                    # go to Home
    assert not title(s.k(LEFT)), "the left key does not close all the pages"
    assert g.px(s.k(LEFT), 4, 316)[1] < 40, "no control centre"
    assert lit(s.k(LEFT)), "a second press does not close the control centre"
    s.k(RIGHT)                                         # a ride
    assert paused(s.k(RIGHT)), "no pause page"
    s.tap(177, 165)                                    # Sensors
    s.tap(120, 283)                                    # Add sensor: two pages over the pause
    assert not paused(s.step())
    assert paused(s.k(LEFT)), "go to Home does not stop at the pause page"
    s.k(RIGHT, DOWN)
    s.k(RIGHT, UP)
    s.k(RIGHT)                                         # the ride ends
    s.k(LEFT)                                          # its summary closes
    assert g.px(s.k(LEFT), 4, 316)[1] < 40, "no control centre after the ride"
    s.tap(62, 101)                                     # the lock
    assert lit(s.step()), "the lock did not close the control centre"
    assert lit(s.k(LEFT)), "the control centre opens over the touch lock"


def run(case, bad):
    s = Sim()
    try:
        case(s)
        print("ok:", case.__name__)
    except (AssertionError, SystemExit) as x:
        g.png(s.step(), os.path.join(g.APP, "keys_%s.png" % case.__name__))
        bad.append("%s: %s (screen in build/appsim/keys_%s.png)" % (case.__name__, x, case.__name__))
    finally:
        s.close()


if __name__ == "__main__":
    bad = []
    g.together(run, [(c,) for c in (home, menu, ride, restart, choose)], bad)
    sys.exit("\n".join(bad) if bad else 0)
