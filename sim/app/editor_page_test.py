#!/usr/bin/env python3
"""Drives the editor of the data pages in the firmware simulator and checks where each tap leads.

    make editor-page-test      (builds build/appsim first; not part of `make check`)

No maps needed; the cases run at the same time. Standard library only. SPDX-License-Identifier: GPL-3.0-or-later
"""
import os
import sys
import threading

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import guide_shots as g
import phone_page_test as p


def blue(raw, x0, x1, y0, y1):                         # share of blue (theme day), 0 to 1
    pts = [(x, y) for y in range(y0, y1, 2) for x in range(x0, x1, 2)]
    return sum(1 for x, y in pts if (lambda c: c[2] > 27 and c[0] < 8 and c[1] < 34)(g.px(raw, x, y))) / len(pts)


def dark(raw, x0, x1, y0, y1):                         # number of dark pixels (text, icons)
    return sum(1 for y in range(y0, y1) for x in range(x0, x1) if max(g.px(raw, x, y)[::2]) < 8)


def page(raw): return blue(raw, 138, 164, 286, 312) > 0.35          # the four squares of the strip
def chip(raw, x0, x1): return blue(raw, x0, x1, 74, 98) > 0.4       # the chosen category
def picker(raw): return not page(raw) and blue(raw, 0, 240, 74, 98) > 0.1
def first(raw): return picker(raw) and chip(raw, 14, 56)
def undo(raw): return page(raw) and dark(raw, 72, 108, 282, 316) > 40
def no_undo(raw): return page(raw) and dark(raw, 72, 108, 282, 316) < 10
def is_on(raw): return page(raw) and blue(raw, 192, 206, 290, 306) > 0.5
def is_off(raw): return page(raw) and blue(raw, 188, 234, 286, 310) < 0.05
def widget(raw): return not page(raw) and p.red(raw, 250, 290) > 500    # Delete, on the screen of one widget


def rows(raw):                                         # pixels of a line between cells, in the first two rows (first at 77)
    return sum(1 for y in range(70, 84) if all(abs(g.px(raw, x, y)[0] - g.px(raw, 10, 50)[0]) > 1 for x in range(8, 40, 4)))


def open_activity(s):                                  # Settings > Activities > Road, its last rows
    s.cmd("t 1")
    s.wait(50)                                         # boot screen
    s.english()
    for x, y1 in ((120, 282), (120, 282)):             # Next, Next
        s.tap(x, y1)
    s.drag(120, 280, 120, 60)
    s.tap(120, 260)                                    # Settings
    s.tap(120, 211)                                    # Activities
    s.tap(120, 110)                                    # Road
    s.drag(120, 280, 120, 60)


def open_page(s, y):                                   # Data pages > the page at y
    open_activity(s)
    s.tap(120, 215)                                    # Data pages
    s.tap(120, y)
    s.until("the page", no_undo)


def free_cell(s):                                      # delete, then "+": first category, and back on the page
    open_page(s, 95)
    s.tap(60, 200)
    s.until("the widget", widget)
    s.tap(170, 270)
    s.until("the page after Delete", undo)
    s.tap(60, 200)
    s.until("the list, first category", first)
    s.tap(120, 133)
    s.until("the page after the choice", page)


def model_place(s):                                    # the "+" of a model leads to the list too
    open_page(s, 95)
    s.tap(150, 298)
    s.tap(45, 130)                                     # Empty: no data left to fill the next model
    s.tap(150, 298)
    s.tap(120, 130)                                    # Three blocks
    s.until("the page of the model", undo)
    s.tap(60, 60)
    s.until("the list, first category", first)
    s.tap(120, 133)
    s.until("the page after the choice", page)
    s.tap(60, 60)
    s.until("a filled place opens its screen", widget)


def empty_place(s):                                    # the bin of an empty place frees its cells, without filling it
    open_page(s, 95)
    s.tap(150, 298)
    s.tap(45, 130)                                     # Empty
    s.tap(150, 298)
    s.tap(120, 130)                                    # Three blocks: the first is 2x3
    s.until("one place at the top", lambda r: undo(r) and dark(r, 119, 121, 40, 60) == 0 and rows(r) == 0)
    s.tap(60, 60)
    s.until("the list with the bin", lambda r: first(r) and p.red(r, 34, 62) > 10)
    s.tap(214, 48)
    s.until("free cells at the top", lambda r: page(r) and rows(r) > 0)


def climb_page(s):                                     # the climb page has the same editor
    open_activity(s)
    s.tap(120, 269)                                    # Climb page
    s.tap(120, 95)                                     # Edit
    s.until("the page", lambda r: no_undo(r) and is_on(r))
    s.tap(184, 282)
    s.until("page off", lambda r: is_off(r) and undo(r))
    s.tap(64, 316)
    s.until("as before", lambda r: is_on(r) and no_undo(r))
    s.tap(20, 298)
    s.until("the menu", lambda r: not page(r))


def last_category(s):                                  # Time of Day is in the last category: its chip is in sight
    open_page(s, 157)
    s.tap(120, 60)
    s.until("the widget", widget)
    s.tap(120, 95)
    s.until("the last category", lambda r: picker(r) and chip(r, 180, 224))
    for _ in range(3):
        s.drag(120, 300, 120, 120)
    s.tap(120, 285)                                    # (empty), the last one: the widget goes, back on the page
    s.until("free cells at the top", lambda r: undo(r) and rows(r) > 0)


def strip(s):                                          # the whole areas work, also near their edges
    open_page(s, 95)
    s.until("page on", is_on)
    s.tap(184, 282)
    s.until("page off", lambda r: is_off(r) and undo(r))
    s.tap(64, 316)                                     # undo
    s.until("as before", lambda r: is_on(r) and no_undo(r))
    s.tap(124, 282)
    s.until("the models", lambda r: not page(r))
    s.cmd("k 1 0")                                     # left key
    s.until("the page again", page)
    s.tap(56, 282)                                     # back
    s.until("the list of pages", lambda r: not page(r))


def move(s):                                           # Move: the arrow goes back to the widget, a free cell takes it
    open_page(s, 95)
    s.tap(60, 200)
    s.tap(170, 270)                                    # a free cell to move to
    s.tap(60, 250)
    s.tap(60, 270)
    s.until("the lit cells", lambda r: not page(r) and blue(r, 0, 120, 176, 178) > 0.8)
    s.tap(56, 316)
    s.until("the widget again", widget)
    s.tap(60, 270)
    s.tap(60, 200)
    s.until("the page after the move", undo)
    s.tap(60, 200)
    s.until("the widget in its new place", widget)


def run(case, bad):
    s = p.Sim()
    try:
        case(s)
        print("ok:", case.__name__)
    except Exception as e:
        g.png(s.step(), os.path.join(g.APP, "editor_page_%s.png" % case.__name__))
        bad.append("%s: %s (screen in build/appsim/editor_page_%s.png)" % (case.__name__, e, case.__name__))
    finally:
        s.close()


if __name__ == "__main__":
    bad = []
    jobs = [threading.Thread(target=run, args=(c, bad)) for c in (free_cell, model_place, empty_place, climb_page, last_category, strip, move)]
    for j in jobs:
        j.start()
    for j in jobs:
        j.join()
    sys.exit("\n".join(bad) if bad else 0)
