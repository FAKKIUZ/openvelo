#!/usr/bin/env python3
"""Drives the firmware simulator on a card that is not prepared yet: Settings > System > "Prepare the storage" must keep
what was set before it, without a restart, and say so when it cannot.

    make first-run-page-test      (builds build/appsim first; not part of `make check`)

No maps needed. It checks the pages and the files, not the eMMC of the device.
Standard library only. SPDX-License-Identifier: GPL-3.0-or-later
"""
import os
import resource
import sys
import tempfile
import threading

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import guide_shots as g
import phone_page_test as p

LEFT = 1                                               # the left key (board_cc700pro.h): back
SMALL = 30                                             # bytes: LAYOUT fits in a file this long, the settings do not


class Sim(p.Sim):
    def __init__(self, small_files=False):             # an empty card: no openvelo/
        self.tmp = tempfile.TemporaryDirectory()
        self.track = os.path.join(self.tmp.name, "track.txt")
        with open(self.track, "w") as f:
            f.write("45.6940 9.6600\n45.7040 9.6700\n")
        self.start(small_files)

    def start(self, small_files=False):
        self.p = g.subprocess.Popen([os.path.join(g.APP, "sim_app"), self.tmp.name, self.track], stdin=g.subprocess.PIPE,
                                    stdout=g.subprocess.PIPE, stderr=g.subprocess.DEVNULL, cwd=g.ROOT,
                                    restore_signals=False)   # a write over the limit fails, it does not kill
        if small_files:
            resource.prlimit(self.p.pid, resource.RLIMIT_FSIZE, (SMALL, SMALL))
        self.cmd("t 1")
        self.wait(50)                                  # boot screen

    def restart(self):
        self.p.stdin.close()
        self.p.terminate()
        self.p.wait()
        self.start()

    def has(self, name): return os.path.exists(os.path.join(self.tmp.name, "openvelo", name))

    def first_pages(self):
        self.english()
        for _ in range(2):                             # Next, Next
            self.tap(120, 282)

    def settings(self):                                # from Home
        self.drag(120, 280, 120, 60)
        self.tap(120, 260)

    def map_page(self):                                # from the top of Settings
        self.drag(120, 280, 120, 200)
        self.tap(120, 235)

    def prepare(self):                                 # from the top of Settings; leaves the result on the screen
        for _ in range(2):
            self.drag(120, 280, 120, 60)
        self.tap(120, 300)                             # System
        self.tap(120, 99)                              # Prepare the storage
        self.press(120, 195)                           # Prepare


def page(raw): return raw[g.W * 2 * 26:]               # without the status bar: the clock moves on
def home(raw): return g.px(raw, 40, 150)[2] > 25 and g.px(raw, 40, 150)[0] < 16   # the blue card of the first activity
def warned(raw): return sum(1 for y in range(40, 310) for x in range(240)      # the red icon of a warning
                            if (lambda c: c[0] > 23 and c[1] < 20 and c[2] < 12)(g.px(raw, x, y))) > 60


def kept(s):
    s.first_pages()
    s.settings()
    s.map_page()
    before = page(s.step())
    s.tap(120, 99)                                     # Directions: Off
    s.tap(120, 93)
    s.key(LEFT)
    s.tap(200, 151)                                    # Town sign: off
    s.wait(10)
    changed = page(s.step())
    assert changed != before, "the map settings did not change"
    assert not s.has(""), "openvelo/ made without asking"
    s.key(LEFT)
    s.drag(120, 100, 120, 300)
    s.prepare()
    s.until("the settings on the card", lambda r: s.has("config/settings-a.bin"))
    s.wait(10)
    s.restart()
    s.until("Home, not the first pages", home, 10)
    s.settings()
    s.map_page()
    assert page(s.step()) == changed, "the map settings were not kept"


def not_saved(s):
    s.first_pages()
    s.settings()
    s.prepare()
    s.until("the folder", lambda r: s.has("LAYOUT"))
    s.until("the warning", warned, 15)


def run(case, small_files, bad):
    s = Sim(small_files)
    try:
        case(s)
        print("ok:", case.__name__)
    except Exception as e:
        g.png(s.step(), os.path.join(g.APP, "first_run_page_%s.png" % case.__name__))
        bad.append("%s: %s (screen in build/appsim/first_run_page_%s.png)" % (case.__name__, e, case.__name__))
    finally:
        s.close()


if __name__ == "__main__":
    bad = []
    runs = [threading.Thread(target=run, args=(c, small, bad)) for c, small in ((kept, False), (not_saved, True))]
    for t in runs:
        t.start()
    for t in runs:
        t.join()
    if bad:
        sys.exit("\n".join(bad))
    print("first run pages: ok")
