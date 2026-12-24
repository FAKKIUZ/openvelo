#!/usr/bin/env python3
"""Checks in the firmware simulator when the window "Update available" opens over Home, and when it must not.

    make newver-page-test      (builds build/appsim first; not part of `make check`)

The new version is made up (command a of sim_app.c). No maps and no network needed; the cases run at the same time.
Standard library only. SPDX-License-Identifier: GPL-3.0-or-later
"""
import os
import sys
import threading

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import guide_shots as g
import phone_page_test as p

RIDE, LEFT, HOLD = "k 2 0", "k 1 0", "k 0 1"      # board_cc700pro.h; HOLD: the power key held
NEW = "a 0 3 0"                    # the simulator is 0.2.0


class Sim(p.Sim):
    def start(self):
        self.cmd("t 1")
        self.wait(50)                                  # boot screen

    def home(self):
        self.start()
        self.english()
        for x, y in ((120, 282), (120, 282)):          # Next, Next
            self.tap(x, y)

    def restart(self):
        args = self.p.args
        self.p.stdin.close()
        self.p.wait()
        self.p = g.subprocess.Popen(args, stdin=g.subprocess.PIPE, stdout=g.subprocess.PIPE, stderr=g.subprocess.DEVNULL, cwd=g.ROOT)
        self.start()

    def never(self, what):                             # Home is looked at every 3 s
        for _ in range(45):
            if window(self.step()):
                raise AssertionError("window seen: " + what)
            g.time.sleep(0.1)


def blue(raw, y0, y1):                                 # pixels of the main button (theme day)
    return sum(1 for y in range(y0, y1, 2) for x in range(20, 220, 2)
               if (lambda c: c[2] > 27 and c[0] < 8 and c[1] < 34)(g.px(raw, x, y)))


def window(raw): return g.px(raw, 4, 300)[0] < 20 and blue(raw, 140, 240) > 700       # the page behind is dimmed


def once(s):
    s.home()
    s.never("no new version")
    s.cmd(NEW)
    s.until("the window", window)
    s.cmd(LEFT)                                        # the left key closes it, Home stays
    s.never("told already")
    s.cmd(NEW)
    s.never("the same version again")
    s.restart()
    s.never("after a restart")
    s.cmd("a 0 4 0")
    s.until("the next version", window)


def waits(s):
    s.start()
    s.cmd(NEW)
    s.never("first start")
    s.english()
    s.tap(120, 282)
    s.never("your data")
    s.press(120, 282)                                  # Next: Home
    s.until("the window on Home", window)


def ride(s):
    s.home()
    s.cmd(RIDE)
    s.wait(10)
    s.cmd(NEW)
    s.never("in a ride")


def starts(s):                                         # the ride key works with the window open, and closes it
    s.home()
    s.cmd(NEW)
    s.until("the window", window)
    s.cmd(RIDE)
    s.wait(5)
    s.never("after the ride key")


def power(s):                                          # "Power off?" opens over the window, which is still there after Cancel
    s.home()
    s.cmd(NEW)
    s.until("the window", window)
    s.cmd(HOLD)
    s.until("the question", lambda r: p.red(r, 100, 240) > 700)
    s.cmd(LEFT)
    s.until("the window again", lambda r: window(r) and p.red(r, 100, 240) < 50)


def switched_off(s):
    p.open_connections(s)
    s.until("automatic updates on", p.updates_on)
    s.press(200, 205)
    s.until("automatic updates off", lambda r: not p.updates_on(r), 30)
    s.cmd(LEFT)
    s.cmd(LEFT)
    s.cmd(NEW)
    s.never("automatic updates off")


def run(case, bad):
    s = Sim()
    try:
        case(s)
        print("ok:", case.__name__)
    except Exception as e:
        g.png(s.step(), os.path.join(g.APP, "newver_page_%s.png" % case.__name__))
        bad.append("%s: %s (screen in build/appsim/newver_page_%s.png)" % (case.__name__, e, case.__name__))
    finally:
        s.close()


if __name__ == "__main__":
    bad = []
    jobs = [threading.Thread(target=run, args=(c, bad)) for c in (once, waits, ride, starts, power, switched_off)]
    for j in jobs:
        j.start()
    for j in jobs:
        j.join()
    sys.exit("\n".join(bad) if bad else 0)
