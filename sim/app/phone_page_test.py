#!/usr/bin/env python3
"""Drives Settings > Connections (the automatic updates row) and its Phone page in the firmware simulator and checks what is on the screen.

    make phone-page-test      (builds build/appsim first; not part of `make check`)

No maps needed. The phone and its radio are made up (command l of sim_app.c): this checks the page, not the Bluetooth.
Standard library only. SPDX-License-Identifier: GPL-3.0-or-later
"""
import os
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import guide_shots as g


class Sim(g.Sim):
    def __init__(self):                                # an empty card and a two-point track
        self.tmp = tempfile.TemporaryDirectory()
        os.makedirs(os.path.join(self.tmp.name, "openvelo"))
        with open(os.path.join(self.tmp.name, "openvelo/LAYOUT"), "w") as f:
            f.write("openvelo-layout 1\n")
        track = os.path.join(self.tmp.name, "track.txt")
        with open(track, "w") as f:
            f.write("45.6940 9.6600\n45.7040 9.6700\n")
        self.p = g.subprocess.Popen([os.path.join(g.APP, "sim_app"), self.tmp.name, track], stdin=g.subprocess.PIPE,
                                    stdout=g.subprocess.PIPE, stderr=g.subprocess.DEVNULL, cwd=g.ROOT)

    def press(self, x, y):                             # a tap without the long wait of tap()
        self.step(["p %d %d 1" % (x, y)])
        time.sleep(0.1)
        self.step(["p %d %d 0" % (x, y)])

    def until(self, what, test, limit=80):             # the page follows the state once a second
        for _ in range(limit):
            if test(self.step()):
                return
            time.sleep(0.1)
        raise AssertionError("not seen: " + what)


def red(raw, y0, y1):                                  # pixels of the red button (theme day)
    return sum(1 for y in range(y0, y1, 2) for x in range(20, 220, 2)
               if (lambda c: c[0] > 23 and c[1] < 18 and c[2] < 10)(g.px(raw, x, y)))


def button(raw): return red(raw, 140, 182) > 1000      # "Forget phone" under the state row
def no_button(raw): return red(raw, 60, 310) < 50
def dialog(raw): return g.px(raw, 5, 300)[0] < 20 and red(raw, 160, 210) > 1000   # the page behind is dimmed


def updates_on(raw):                                   # the third row has a switch that is on (theme day)
    r, _, b = g.px(raw, 185, 205)
    return r < 8 and b > 25


def at_rest(s):                                        # the list has stopped: ten frames in a row alike, under the status bar
    last = []
    def same(raw):
        page = raw[g.W * 28 * 2:]
        last[:] = [page, last[1] + 1 if last and last[0] == page else 1]
        return last[1] >= 10
    s.until("a list at rest", same)


def open_connections(s):
    s.cmd("t 1")
    s.wait(50)                                         # boot screen
    s.english()
    for x, y in ((120, 282), (120, 282)):              # Next, Next
        s.tap(x, y)
    s.drag(120, 280, 120, 60)
    s.tap(120, 260)                                    # Settings
    for _ in range(3):                                 # to the very end of the list, where the rows are always in the same place
        s.drag(120, 280, 120, 60)
    at_rest(s)
    s.tap(120, 171)                                    # Connections
    s.until("the Connections page", updates_on)        # not the row above or below


def open_page(s):
    open_connections(s)
    s.press(200, 257)                                  # Bluetooth on: the Phone row appears
    s.wait(15)
    s.tap(120, 304)                                    # Phone
    s.until("the Phone page", lambda r: not updates_on(r))


def forgets(s):
    s.until("no phone: no button", no_button)
    s.cmd("l 1 1")
    s.until("button when a phone connects", button)
    s.cmd("l 0 1")
    s.wait(12)
    s.until("button for a phone that is paired only", button)
    s.press(120, 160)
    s.until("question", dialog)
    s.press(120, 235)                                  # Cancel
    s.until("button after Cancel", lambda r: button(r) and not dialog(r))
    s.press(120, 160)
    s.until("question", dialog)
    s.press(120, 180)                                  # Forget
    s.until("no button while it works", no_button, 20)
    s.wait(80)                                         # done, the message is gone
    s.until("no button after", no_button)


def fails(s):
    s.cmd("l 1 1 1")
    s.until("button", button)
    s.press(120, 160)
    s.until("question", dialog)
    s.press(120, 180)
    s.until("no button while it works", no_button, 20)
    s.until("the button is back", button, 120)
    s.cmd("l 0 1 2")                                   # the stored phone cannot be read
    s.until("no button when not known", no_button)


def updates_row(s):                                    # only while Wi-Fi is on, and it keeps what was chosen
    def look(what, on):
        s.wait(20)                                     # a switch just drawn goes from grey to blue slowly
        if updates_on(s.step()) != on:
            raise AssertionError("not seen: " + what)

    look("automatic updates on", True)
    s.press(200, 97)                                   # Wi-Fi off: Bluetooth (off) takes the place of the row
    look("no automatic updates without Wi-Fi", False)
    s.press(200, 97)
    look("automatic updates still on", True)
    s.press(200, 205)                                  # off by hand
    look("automatic updates off", False)
    s.press(200, 97)
    s.wait(10)
    s.press(200, 97)
    look("automatic updates still off", False)


def run(case, bad):
    s = Sim()
    try:
        (open_connections if case is updates_row else open_page)(s)
        case(s)
        print("ok:", case.__name__)
    except Exception as e:
        g.png(s.step(), os.path.join(g.APP, "phone_page_%s.png" % case.__name__))
        bad.append("%s: %s (screen in build/appsim/phone_page_%s.png)" % (case.__name__, e, case.__name__))
    finally:
        s.close()


if __name__ == "__main__":
    bad = []
    jobs = [threading.Thread(target=run, args=(c, bad)) for c in (forgets, fails, updates_row)]
    for j in jobs:
        j.start()
    for j in jobs:
        j.join()
    if bad:
        sys.exit("FAIL " + "; ".join(bad))
    print("PASS: phone page, automatic updates row")
