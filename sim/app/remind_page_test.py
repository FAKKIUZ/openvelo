#!/usr/bin/env python3
"""The reminders to drink and to eat during a ride in the firmware simulator: window, sound, pause, the wait near a turn,
and the minutes chosen in Settings > Reminders.

    make remind-page-test      (builds build/appsim first; not part of `make check`)

Command m of sim_app.c sets the minutes (-1: as they are) and moves the clock of the ride on. No maps needed. The cases run at the same time.
Standard library only. SPDX-License-Identifier: GPL-3.0-or-later
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import guide_shots as g
import turn_page_test as t

TONE = 21                                              # OV_TONE_REMIND in app/main/ov_beep.h


def count(raw, test):                                  # pixels of an icon, in the middle of the screen
    return sum(1 for y in range(120, 172) for x in range(60, 180) if test(*g.px(raw, x, y)))


def drink(raw): return count(raw, lambda r, _, b: b > 26 and r < 10) > 100    # blue bottle
def eat(raw): return count(raw, lambda r, _, b: r > 24 and b < 10) > 100      # orange cookie
def window(raw): return drink(raw) or eat(raw)


def beeps(s):
    with open(s.log) as f:
        return f.read().split("\n").count("beep %d" % TONE)


def start(s):                                          # riding, far from any turn
    s.cmd("t 1")
    s.wait(50)                                         # boot screen
    s.english()
    for _ in range(2):                                 # Next, Next: Home
        s.tap(120, 282)
    s.key(2)
    s.cmd("r")
    s.cmd("v 4")                                       # standing still would pause the ride


def over(s, what, minutes):                            # `minutes` of riding go by with the reminders `what`
    s.cmd("m %s 0" % what)
    s.wait(15)                                         # the count starts at the next second
    s.cmd("m %s %d" % (what, minutes))


def ride(s):
    start(s)
    over(s, "15 0", 14)
    t.never(s, "a reminder before its time", window, 25)
    s.cmd("m 15 0 1")
    s.until("time to drink", lambda r: drink(r) and not eat(r))
    s.wait(8)
    assert beeps(s) == 2, "%d beeps, not 2" % beeps(s)
    s.cmd("k 1 0")
    s.wait(3)
    assert drink(s.step()), "the page key closed the window"
    s.press(120, 160)
    s.until("closed with a tap", lambda r: not window(r), 10)
    over(s, "0 20", 20)
    s.until("time to eat", lambda r: eat(r) and not drink(r))
    opened = time.monotonic()
    s.until("closed by itself", lambda r: not window(r), 150)
    assert 6 < time.monotonic() - opened < 12, "open for %.1f s, not 8" % (time.monotonic() - opened)
    over(s, "5 10", 10)
    s.until("both", lambda r: drink(r) and eat(r))


def paused(s):                                         # over during a menu: it comes when the ride goes on
    start(s)
    over(s, "15 0", 14)
    s.key(2)                                           # pause: the count stands still
    s.wait(5)
    s.cmd("m 15 0 30")
    t.never(s, "a reminder in a pause", window, 30)
    s.key(2)
    t.never(s, "the pause was counted", window, 25)
    s.cmd("m 15 0 1")
    s.until("time to drink", drink)


def turn(s):                                           # the card first; after a minute the reminder comes all the same
    start(s)
    s.cmd("v 40")
    s.until("the card of the turn", t.card, 300)
    s.cmd("v 3")                                       # 50 m in a minute: the turn stays between 200 and 50 m
    over(s, "15 0", 15)
    began = time.monotonic()
    while time.monotonic() - began < 50:
        t.never(s, "a reminder near a turn", window, 1)
    s.until("the reminder after a minute", drink, 250)
    s.wait(20)
    assert drink(s.step()), "the turn that let it open closed it"


def chosen(s):                                         # Settings > Reminders: the minutes, kept after a restart, in the ride
    s.cmd("t 1")
    s.wait(50)                                         # boot screen
    s.english()
    for _ in range(2):                                 # Next, Next: Home
        s.tap(120, 282)
    s.drag(120, 280, 120, 60)
    s.tap(120, 260)                                    # Settings
    s.drag(120, 280, 120, 60)
    s.tap(120, 215)                                    # Reminders
    for y, plus in ((97, 3), (151, 2)):                # Drink 15 min, Eat 10 min
        s.tap(120, y)
        for _ in range(plus):
            s.tap(192, 116)
        s.tap(20, 47)                                  # back
    s.wait(30)                                         # the settings are written
    s.p.stdin.close()
    s.p.terminate()
    s.p.wait()
    s.p = g.subprocess.Popen(s.p.args, stdin=g.subprocess.PIPE, stdout=g.subprocess.PIPE, stderr=g.subprocess.DEVNULL, cwd=g.ROOT)
    s.cmd("t 1")
    s.wait(50)
    s.key(2)
    s.cmd("r")
    s.cmd("v 4")
    s.wait(15)
    s.cmd("m -1 -1 9")
    t.never(s, "a reminder before its time", window, 25)
    s.cmd("m -1 -1 1")
    s.until("time to eat, after 10 minutes", lambda r: eat(r) and not drink(r))
    s.press(120, 160)
    s.until("closed with a tap", lambda r: not window(r), 10)
    s.cmd("m -1 -1 5")
    s.until("time to drink, after 15 minutes", lambda r: drink(r) and not eat(r))


def run(case, bad):
    s = t.Sim()
    try:
        case(s)
        print("ok:", case.__name__)
    except (AssertionError, SystemExit) as x:
        g.png(s.step(), os.path.join(g.APP, "remind_%s.png" % case.__name__))
        bad.append("%s: %s (screen in build/appsim/remind_%s.png)" % (case.__name__, x, case.__name__))
    finally:
        s.close()


if __name__ == "__main__":
    bad = []
    g.together(run, [(c,) for c in (ride, paused, turn, chosen)], bad)
    sys.exit("\n".join(bad) if bad else 0)
