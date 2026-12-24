#!/usr/bin/env python3
"""Drives the firmware simulator on a card that is not prepared yet: after the language the first start asks to
prepare the storage, with a way out only when that fails. Settings > System > "Prepare the storage" must keep what was set
before it, without a restart, and say so when it cannot.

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
RIDE = 2                                               # the ride key
SMALL = 30                                             # bytes: LAYOUT fits in a file this long, the settings do not
NOTHING = 5                                            # not even LAYOUT fits


class Sim(p.Sim):
    def __init__(self, limit=0):                        # an empty card: no openvelo/
        self.tmp = tempfile.TemporaryDirectory()
        self.track = os.path.join(self.tmp.name, "track.txt")
        with open(self.track, "w") as f:
            f.write("45.6940 9.6600\n45.7040 9.6700\n")
        self.after = limit or resource.RLIM_INFINITY
        self.start()

    def start(self):
        self.p = g.subprocess.Popen([os.path.join(g.APP, "sim_app"), self.tmp.name, self.track], stdin=g.subprocess.PIPE,
                                    stdout=g.subprocess.PIPE, stderr=g.subprocess.DEVNULL, cwd=g.ROOT,
                                    restore_signals=False)   # a write over the limit fails, it does not kill
        self.cmd("t 1")
        self.wait(50)                                  # boot screen

    def limit(self, size): resource.prlimit(self.p.pid, resource.RLIMIT_FSIZE, (size, resource.RLIM_INFINITY))

    def restart(self):
        self.p.stdin.close()
        self.p.terminate()
        self.p.wait()
        self.start()

    def has(self, name): return os.path.exists(os.path.join(self.tmp.name, "openvelo", name))

    def store_page(self):                              # first start: English, Next
        self.english()
        self.tap(120, 282)
        assert not has_skip(self.step()), "a way out before any error"

    def first_pages(self):                             # to Home, the storage not prepared: it cannot be, then it can
        self.limit(NOTHING)
        self.store_page()
        self.tap(120, 282)                             # Prepare: fails
        self.until("the way out", has_skip, 20)
        self.tap(120, SKIP_Y)
        assert home(self.step()), "not on Home"
        assert not self.has(""), "a half-made openvelo/ was left"
        self.limit(self.after)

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


SKIP_Y = 171
def has_skip(raw): return dark(raw, SKIP_Y - 8, SKIP_Y + 8) > 40     # "Go on without saving" under the text
def dark(raw, y0, y1): return sum(1 for y in range(y0, y1) for x in range(20, 220) if g.px(raw, x, y)[1] < 20)


def first_start(s):                                    # prepared at the first start: nothing is asked again
    s.store_page()
    asked = page(s.step())
    assert not s.has(""), "openvelo/ made without asking"
    s.key(RIDE)
    s.wait(10)
    assert page(s.step()) == asked, "the ride key left the page"
    s.key(LEFT)
    s.wait(5)
    assert page(s.step()) != asked, "the left key does not go back to the language"
    s.tap(120, 282)
    assert page(s.step()) == asked
    s.press(120, 282)                                  # Prepare
    s.until("Storage ready", green, 15)
    assert s.has("config/settings-a.bin"), "the language was not stored at once"
    s.wait(25)
    data = page(s.step())
    s.key(RIDE)
    s.wait(10)
    assert page(s.step()) == data, "the ride key left the data"
    s.tap(120, 112)                                    # Sex: a page over the data
    choice = page(s.step())
    assert choice != data, "the choice did not open"
    s.key(RIDE)
    s.wait(10)
    assert page(s.step()) == choice, "the ride key left the choice"
    s.key(LEFT)
    s.wait(5)
    assert page(s.step()) == data, "not back on the data"
    s.key(LEFT)                                        # from the data back to the language, not to the page just done
    s.wait(5)
    s.tap(120, 282)
    s.tap(120, 282)
    assert home(s.step()), "not on Home"
    s.restart()
    s.until("Home, not the first pages", home, 10)


def first_not_saved(s):                                # the folder is made, the settings are not: told, and saved at the end
    s.limit(SMALL)
    s.store_page()
    s.press(120, 282)                                  # Prepare
    s.until("the warning", warned, 15)
    assert s.has("LAYOUT")
    s.wait(25)
    assert not has_skip(s.step()), "still on the storage page"
    s.limit(resource.RLIM_INFINITY)
    s.tap(120, 282)                                    # Next, from the data
    assert home(s.step()), "not on Home"
    s.restart()
    s.until("Home, not the first pages", home, 10)


def not_ours(s):                                       # a folder that is not ours: no question, nothing touched
    os.makedirs(os.path.join(s.tmp.name, "openvelo"))
    s.restart()
    s.until("Home", home, 10)
    assert os.listdir(os.path.join(s.tmp.name, "openvelo")) == []


def green(raw): return sum(1 for y in range(100, 220) for x in range(240)      # the green icon of a good result
                           if (lambda c: c[1] > 2 * max(c[0], c[2]) + 10)(g.px(raw, x, y))) > 30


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


def run(case, limit, bad):
    s = Sim(limit)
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
    runs = [threading.Thread(target=run, args=(c, size, bad))
            for c, size in ((first_start, 0), (first_not_saved, 0), (not_ours, 0), (kept, 0), (not_saved, SMALL))]
    for t in runs:
        t.start()
    for t in runs:
        t.join()
    if bad:
        sys.exit("\n".join(bad))
    print("first run pages: ok")
