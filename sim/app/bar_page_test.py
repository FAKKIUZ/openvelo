#!/usr/bin/env python3
"""The status bar with everything on fits the screen, in the firmware simulator.

    make bar-page-test      (builds build/appsim first; not part of `make check`)

Command x of sim_app.c turns everything on: lock, pause, -10 degrees, Wi-Fi, Bluetooth, battery 100. No maps needed.
Standard library only. SPDX-License-Identifier: GPL-3.0-or-later
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import guide_shots as g
import turn_page_test as t

ROWS = range(4, 25)                                    # the bar is 28 pixels high
EDGE = 6                                               # empty on both sides
SENSORS = 142                                          # from here on: sensors, GPS, battery


def columns(raw):                                      # the columns of the bar with something drawn
    bg = g.px(raw, 1, 2)
    return [x for x in range(g.W) if any(g.px(raw, x, y) != bg for y in ROWS)]


def right(raw): return [g.px(raw, x, y) for y in ROWS for x in range(SENSORS, g.W)]


def main():
    s = t.Sim()
    try:
        s.wait(50)                                     # boot screen
        s.english()
        for _ in range(2):                             # Next, Next: Home
            s.tap(120, 282)
        s.cmd("x 1")
        s.wait(15)                                     # the clock changes once a second
        full = s.step(["x 1"])
        ink = columns(full)
        assert ink[0] >= EDGE and ink[-1] < g.W - EDGE, "the bar runs from %d to %d" % (ink[0], ink[-1])
        gap = max(b - a - 1 for a, b in zip(ink, ink[1:]))
        assert gap >= 8, "only %d pixels between the left and the right part" % gap
        s.cmd("x 0")
        s.wait(15)
        less = s.step(["x 0"])
        assert len(columns(less)) < len(ink), "Bluetooth was not shown"
        assert right(less) == right(full), "sensors, GPS or battery moved with the Bluetooth icon"
    finally:
        s.close()
    print("PASS: the full status bar fits, %d pixels free in the middle" % gap)


if __name__ == "__main__":
    main()
