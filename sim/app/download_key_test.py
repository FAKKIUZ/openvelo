#!/usr/bin/env python3
"""Presses the ride key and the left key while an update or a map downloads in the firmware simulator, and looks at what
"Add map" says while it gets the list.

    make download-key-test      (builds build/appsim first; not part of `make check`)

The ride key must not start a ride, the left key must ask first; with the download stopped the ride key starts a ride.
"Connecting to Wi-Fi" is shown only without a link; with the idle link up the page starts from "Loading the list...".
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


def riding(raw):                                       # the red dot of the status bar; it moves with the width of the time
    return sum(1 for x in range(40, 68) if (lambda c: c[0] > 20 and c[1] < 20 and c[2] < 14)(g.px(raw, x, 14))) >= 4
def bar(raw): return blue(raw, 20, 26, 176, 202) > 10                              # the left end of the progress bar
def message(raw): return blue(raw, 100, 140, 105, 145) > 30                        # the "i" over the text


def joining(raw): return blue(raw, 108, 132, 116, 136) > 30                        # the Wi-Fi symbol over the text
def loading(raw):                                      # the title alone, in the middle; "Cancel" is there too
    ink = sum(1 for y in range(152, 172) for x in range(40, 200) if g.px(raw, x, y)[1] < 20)
    edge = sum(1 for x in range(40, 200) if g.px(raw, x, 256)[1] < 58)
    return ink > 200 and edge > 100 and not joining(raw)


def settings(s):
    s.cmd("t 1")
    s.wait(50)                                         # boot screen
    s.english()
    for x, y in ((120, 282), (120, 282)):              # Next, Next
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
    s.tap(120, 123)                                    # Update
    s.tap(120, 285)                                    # Check for updates
    s.wait(28)
    s.press(120, 285)                                  # Download


def manage(s):
    settings(s)
    scroll(s, 1)
    s.tap(120, 117)                                    # Map
    scroll(s, 3)
    s.tap(120, 285)                                    # Manage maps


def area(s):
    manage(s)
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
    s.until("the ride", riding, 60)


def key_update(s): keys(s, update)
def key_area(s): keys(s, area)


def list_joining(s):
    manage(s)
    s.press(120, 285)                                  # Add
    s.until("connecting", joining, 10)
    s.until("then loading", loading, 30)


def list_linked(s):
    manage(s)
    s.cmd("l 0 -50")                                   # the idle link is up
    s.wait(12)
    s.press(120, 285)

    def loads(raw):
        if joining(raw):
            raise AssertionError("connecting, with the link up")
        return loading(raw)
    s.until("loading", loads, 10)
    s.until("the list", lambda r: loads(r) is False, 30)


def run(case, bad):
    s = Sim()
    try:
        case(s)
        print("ok:", case.__name__)
    except Exception as e:
        shot = "download_%s.png" % case.__name__
        g.png(s.step(), os.path.join(g.APP, shot))
        bad.append("%s: %s (screen in build/appsim/%s)" % (case.__name__, e, shot))
    finally:
        s.close()


if __name__ == "__main__":
    bad = []
    jobs = [threading.Thread(target=run, args=(c, bad)) for c in (key_update, key_area, list_joining, list_linked)]
    for j in jobs:
        j.start()
    for j in jobs:
        j.join()
    if bad:
        sys.exit("FAIL " + "; ".join(bad))
    print("PASS: keys during a download, texts while the list loads")
