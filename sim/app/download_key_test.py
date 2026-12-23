#!/usr/bin/env python3
"""Presses the ride key and the left key while an update or a map downloads in the firmware simulator.

    make download-key-test      (builds build/appsim first; not part of `make check`)

The ride key must not start a ride, the left key must ask first; with the download stopped the ride key starts a ride.
No maps and no network needed: the download is made up (sim_mapnet.c), it lasts 12 seconds.
Standard library only. SPDX-License-Identifier: GPL-3.0-or-later
"""
import os
import sys
import threading

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import guide_shots as g
import phone_page_test as p

RIDE, LEFT = "k 2 0", "k 1 0"      # board_cc700pro.h


class Sim(p.Sim):
    def wait(self, n):                                 # shorter than the guide pictures need: 1 s after a tap
        super().wait(min(n, 10) if n == 25 else n)


def blue(raw, x0, x1, y0, y1):                         # pixels of the accent colour (theme day)
    return sum(1 for y in range(y0, y1) for x in range(x0, x1)
               if (lambda c: c[2] > 27 and c[0] < 8 and c[1] < 34)(g.px(raw, x, y)))


def riding(raw): return g.px(raw, 53, 14)[0] > 20 and g.px(raw, 53, 14)[1] < 20      # the red dot of the status bar
def bar(raw): return blue(raw, 20, 26, 176, 202) > 10                              # the left end of the progress bar
def message(raw): return blue(raw, 100, 140, 105, 145) > 30                        # the "i" over the text


def settings(s):
    s.cmd("t 1")
    s.wait(50)                                         # boot screen
    for x, y in ((120, 173), (120, 282), (120, 282)):  # English, Next, Next
        s.tap(x, y)
    s.drag(120, 280, 120, 60)
    s.tap(120, 260)                                    # Settings


def scroll(s, n):
    for _ in range(n):
        s.drag(120, 280, 120, 60)


def update(s):
    settings(s)
    scroll(s, 4)
    s.tap(120, 283)                                    # System
    scroll(s, 2)
    s.tap(120, 177)                                    # Update
    s.tap(120, 285)                                    # Check for updates
    s.wait(28)
    s.press(120, 285)                                  # Download


def area(s):
    settings(s)
    scroll(s, 1)
    s.tap(120, 117)                                    # Map
    scroll(s, 3)
    s.tap(120, 285)                                    # Manage maps
    s.tap(120, 285)                                    # Add
    s.wait(28)
    s.tap(120, 97)                                     # Europe
    s.tap(120, 97)                                     # Italy
    s.wait(14)
    s.tap(120, 97)                                     # Liguria
    s.press(120, 285)                                  # Download


def keys(s, start):
    start(s)
    s.until("the download", bar, 30)
    s.cmd(RIDE)
    s.until("the message", message, 10)
    if riding(s.step()):
        raise AssertionError("the ride key started a ride")
    s.until("the download goes on", lambda r: bar(r) and not message(r), 30)
    s.cmd(LEFT)
    s.until("the question", p.dialog, 10)
    s.tap(120, 170)                                    # Stop
    s.until("the download stopped", lambda r: not p.dialog(r) and not bar(r), 20)
    s.cmd(RIDE)
    s.until("the ride", riding, 20)


def run(start, bad):
    s = Sim()
    try:
        keys(s, start)
        print("ok:", start.__name__)
    except Exception as e:
        shot = "download_key_%s.png" % start.__name__
        g.png(s.step(), os.path.join(g.APP, shot))
        bad.append("%s: %s (screen in build/appsim/%s)" % (start.__name__, e, shot))
    finally:
        s.close()


if __name__ == "__main__":
    bad = []
    jobs = [threading.Thread(target=run, args=(c, bad)) for c in (update, area)]
    for j in jobs:
        j.start()
    for j in jobs:
        j.join()
    if bad:
        sys.exit("FAIL " + "; ".join(bad))
    print("PASS: keys during a download")
