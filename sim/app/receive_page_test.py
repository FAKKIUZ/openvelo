#!/usr/bin/env python3
"""Receives routes from the phone in the firmware simulator, with a ride paused and without a ride, and looks at the screen.

    make receive-page-test      (builds build/appsim first; not part of `make check`)

During a ride a route sent alone opens its page and is used only after "Apply"; several routes only join the list.
Without a ride the page stays open and a route sent alone is used at once. The phone is made up (command d of sim_app.c): no Wi-Fi is tested.
Standard library only. SPDX-License-Identifier: GPL-3.0-or-later
"""
import os
import sys
import threading

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import guide_shots as g
import phone_page_test as p
from download_key_test import LEFT, RIDE, Sim, blue, riding


def dark(raw, x0, x1, y0, y1):
    return sum(1 for y in range(y0, y1) for x in range(x0, x1) if g.px(raw, x, y)[1] < 20)


def qr(raw): return dark(raw, 60, 180, 130, 250) > 3000
def button(raw): return blue(raw, 20, 220, 262, 304) > 4000 and not qr(raw)
def phone_icon(raw): return blue(raw, 35, 50, 270, 296) < 15 * 26                  # "Get from phone" starts there, "Apply" does not
def listing(raw): return button(raw) and phone_icon(raw)
def detail(raw): return button(raw) and not phone_icon(raw)
def rows(raw): return sum(dark(raw, 20, 140, y, y + 16) > 40 for y in (108, 170, 232))
def in_use(raw, dy=0): return blue(raw, 60, 180, 95 + dy, 101 + dy) > 100          # the border of the first row, or of one below
def paused(raw): return p.red(raw, 64, 114) > 20 and button(raw) and not listing(raw)


def ride(s):                                           # a ride, stopped and paused, on the list of the routes
    s.cmd("t 1")
    s.wait(50)                                         # boot screen
    s.english()
    for x, y in ((120, 282), (120, 282)):              # Next, Next
        s.tap(x, y)
    s.cmd("v 0")
    s.cmd(RIDE)
    s.until("the ride", riding, 60)
    s.cmd(RIDE)
    s.until("the pause page", paused, 30)
    s.press(63, 165)
    s.until("an empty list", lambda r: listing(r) and rows(r) == 0, 30)


def receive(s):
    s.wait(5)
    s.press(120, 285)
    s.until("the code", qr, 30)


def apply_one(s):
    ride(s)
    receive(s)
    s.cmd("d 1 1")
    s.until("the page of the route", detail, 50)
    s.wait(5)
    s.cmd(LEFT)
    s.until("the list, the route not in use", lambda r: listing(r) and rows(r) == 1 and not in_use(r), 30)
    s.wait(5)
    s.press(120, 125)
    s.until("the page again", detail, 30)
    s.wait(5)
    s.press(120, 285)                                  # Apply
    s.until("the pause page", paused, 30)
    s.wait(5)
    s.press(63, 165)
    s.until("the route in use", lambda r: listing(r) and in_use(r), 30)


def several(s):
    ride(s)
    receive(s)
    for i in (1, 2):
        s.cmd("d %d 3" % i)
        s.wait(15)
        if not qr(s.step()):
            raise AssertionError("the page closed before the last route")
    s.cmd("d 3 3")
    s.until("three routes, none in use", lambda r: listing(r) and rows(r) == 3 and not in_use(r), 50)


def left_half_way(s):
    ride(s)
    receive(s)
    s.cmd("d 1 3")
    s.wait(15)
    s.cmd(LEFT)
    s.until("the route that arrived", lambda r: listing(r) and rows(r) == 1, 30)


def phone_gone(s):
    ride(s)
    receive(s)
    s.cmd("d 1 3")
    s.wait(15)
    s.cmd("d 0 0")                                     # the phone leaves the network
    s.until("the route that arrived", lambda r: listing(r) and rows(r) == 1, 50)


def resumed_half_way(s):
    ride(s)
    receive(s)
    s.cmd("d 1 3")
    s.cmd("v 20")
    s.until("the question", lambda r: g.px(r, 5, 300)[0] < 20 and blue(r, 30, 210, 146, 180) > 3000, 80)
    s.press(120, 163)                                  # Resume
    s.until("the ride goes on", lambda r: riding(r) and not qr(r) and not button(r), 30)


def no_ride(s):
    s.cmd("t 1")
    s.wait(50)
    s.english()
    for x, y in ((120, 282), (120, 282)):
        s.tap(x, y)
    s.drag(120, 280, 120, 60)
    s.tap(120, 95)                                     # Routes
    s.until("an empty list", lambda r: listing(r) and rows(r) == 0, 30)
    receive(s)
    s.cmd("d 1 1")
    s.wait(30)
    if not qr(s.step()):
        raise AssertionError("the page closed without a ride")
    s.cmd(LEFT)
    s.until("the route in use", lambda r: listing(r) and rows(r) == 1 and in_use(r), 30)
    receive(s)
    s.cmd("d 1 0")                                     # one that cannot be read
    s.wait(25)
    s.cmd(LEFT)
    s.until("the route of before still in use", lambda r: listing(r) and rows(r) == 2 and (in_use(r) != in_use(r, 62)), 30)


def run(case, bad):
    s = Sim()
    try:
        case(s)
        print("ok:", case.__name__)
    except Exception as e:
        shot = "receive_%s.png" % case.__name__
        g.png(s.step(), os.path.join(g.APP, shot))
        bad.append("%s: %s (screen in build/appsim/%s)" % (case.__name__, e, shot))
    finally:
        s.close()


if __name__ == "__main__":
    bad = []
    jobs = [threading.Thread(target=run, args=(c, bad)) for c in (apply_one, several, left_half_way, phone_gone, resumed_half_way, no_ride)]
    for j in jobs:
        j.start()
    for j in jobs:
        j.join()
    if bad:
        sys.exit("FAIL " + "; ".join(bad))
    print("PASS: routes from the phone")
