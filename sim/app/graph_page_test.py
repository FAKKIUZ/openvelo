#!/usr/bin/env python3
"""Puts a graph on a page of the ride in the firmware simulator and checks its columns, their colours, the pause and the units.

    make graph-page-test      (builds build/appsim first; not part of `make check`)

No maps needed. The cases run at the same time. Standard library only. SPDX-License-Identifier: GPL-3.0-or-later
"""
import os
import re
import sys
import threading

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_page_test as e
import guide_shots as g
import turn_page_test as t


def row_of(field, group):                              # its row in a group of the data list, from the table in fields.c
    with open(os.path.join(g.ROOT, "app/main/fields.c")) as f:
        table = re.search(r"\b%s\[\]\s*=\s*\{(.*?)\};" % group, f.read(), re.S).group(1)
    names = re.sub(r"ALL4\((\w+)\)", r"\1, \1, \1, \1", table)     # current, average, maximum, minimum
    return re.findall(r"\w+", names).index(field)


SPEED, HEART, POWER = row_of("FIELD_SPEED_GRAPH", "k_g_ride"), row_of("FIELD_HR_GRAPH", "k_g_train"), row_of("FIELD_PWR_GRAPH", "k_g_train")


def columns(raw):                                      # the colours of the columns of the graph in a ride, the newest first
    row = [g.px(raw, x, 309) for x in range(226, 10, -2)]     # 108 columns of 2 pixels, over the line at the foot
    return [c for c in row if c != g.px(raw, 6, 309)]


def rows(raw):                                         # the whole rows of a list: middle, letters
    edge = [g.px(raw, 16, y) != g.px(raw, 2, y) for y in range(68, 320)] + [False]
    found, top = [], 0
    for i, on in enumerate(edge):
        if on:
            continue
        if i - top == 44:                              # 46 less the round corners; a row cut by the title or by the end is left out
            y = 68 + (top + i) // 2
            found.append((y, tuple(g.px(raw, x, j) for j in range(y - 10, y + 11) for x in range(20, 200))))
        top = i + 1
    return found


def pick_row(s, n):                                    # the row n of a list, from 0: a drag does not always go as far
    seen = []
    for _ in range(20):
        now = rows(s.step())
        if seen and not any(k in seen for _, k in now):
            raise AssertionError("the list went past rows never seen")
        seen += [k for _, k in now if k not in seen]
        if len(seen) > n:
            s.press(120, next(y for y, k in now if k == seen[n]))
            return
        s.drag(120, 250, 120, 160)                     # less than the list shows: some rows stay
    raise AssertionError("no row %d in the list" % n)


def add(s, group, row):                                # the graph in place of four values of the first page
    e.open_page(s, 95)
    for cy in (200, 245):
        for x in (60, 180):
            s.press(x, cy)
            s.until("chosen", e.widget)
            s.press(210, 298)
            s.until("deleted", e.undo)
    s.press(60, 200)
    s.until("the groups", e.picker)
    s.press(*group)
    s.until("the data of the group", lambda r: not e.picker(r))
    s.wait(5)
    pick_row(s, row)
    s.until("the page with the graph", e.undo)
    s.shot_to("editor")


def ride(s):
    s.cmd("k 2 0")                                     # the ride starts, the menus close
    s.cmd("r")
    s.cmd("v 30")
    s.cmd("h 150 200 250")                             # heart rate, power, FTP
    s.until("the first column", lambda r: len(columns(r)) == 1, 200)


def speed(s):                                          # a column every 10 seconds in one colour, none in pause
    add(s, e.RIDE, SPEED)
    ride(s)
    s.until("the second column, both blue", lambda r: len(columns(r)) == 2 and all(c[2] > 27 and c[0] < 8 for c in columns(r)), 200)
    s.shot_to("ride")
    s.cmd("k 2 0")                                     # pause, longer than a column; its menu covers the page
    s.until("the menu of the pause", lambda r: e.blue(r, 20, 60, 262, 304) > 0.8)
    s.wait(120)
    s.cmd("k 2 0")                                     # the ride goes on
    s.until("the page again", lambda r: len(columns(r)) < 10)
    t.never(s, "a column of the pause", lambda r: len(columns(r)) != 2, 30)


def heart(s):                                          # the colour of the zone
    add(s, e.TRAINING, HEART)
    ride(s)
    s.cmd("h 185 200 250")
    s.until("the second column in another colour", lambda r: len(set(columns(r))) == 2, 200)
    s.shot_to("ride")


def power(s):                                          # the colour of the zone, of the FTP of 250 W
    add(s, e.TRAINING, POWER)
    ride(s)
    s.cmd("h 150 400 250")
    s.until("the second column in another colour", lambda r: len(set(columns(r))) == 2, 200)
    s.shot_to("ride")


def title(raw, y0, y1, x1):                            # the letters of a name and its unit, without the space between them
    bg = g.px(raw, 2, y0)
    cols = [tuple(g.px(raw, x, y) for y in range(y0, y1)) for x in range(4, x1)]
    return [c for c in cols if any(p != bg for p in c)]


def units(s):                                          # miles chosen after the page was made: "Speed mph" as in the first cell
    add(s, e.RIDE, SPEED)
    km = title(s.step(), 33, 47, 236)
    s.tap(30, 298)                                     # back to Home: the pages of the ride are made
    for _ in range(4):
        s.tap(20, 48)
    s.drag(120, 280, 120, 60)
    s.tap(120, 260)                                    # Settings
    for _ in range(2):
        s.drag(120, 280, 120, 60)
    s.tap(120, 135)                                    # Language and region
    s.tap(120, 150)                                    # Distance
    s.tap(120, 150)                                    # Miles
    s.cmd("k 2 0")                                     # the ride starts, the menus close
    s.until("the first cell in miles", lambda r: 10 < len(title(r, 33, 47, 236)) != len(km))
    s.until("the graph in miles", lambda r: title(r, 205, 219, 120) == title(r, 33, 47, 236))
    s.shot_to("ride")


def run(case, bad):
    s = t.Sim(True)
    s.shot_to = lambda name: (s.wait(3), g.png(s.step(), os.path.join(g.APP, "graph_page_%s_%s.png" % (case.__name__, name))))
    try:
        case(s)
        print("ok:", case.__name__)
    except Exception as x:
        g.png(s.step(), os.path.join(g.APP, "graph_page_%s.png" % case.__name__))
        bad.append("%s: %s (screen in build/appsim/graph_page_%s.png)" % (case.__name__, x, case.__name__))
    finally:
        s.close()


if __name__ == "__main__":
    bad = []
    jobs = [threading.Thread(target=run, args=(c, bad)) for c in (speed, heart, power, units)]
    for j in jobs:
        j.start()
    for j in jobs:
        j.join()
    sys.exit("\n".join(bad) if bad else 0)
