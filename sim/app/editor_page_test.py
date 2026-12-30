#!/usr/bin/env python3
"""Drives the editor of the data pages in the firmware simulator and checks where each tap leads.

    make editor-page-test      (builds build/appsim first; not part of `make check`)

No maps needed; the cases run at the same time. Standard library only. SPDX-License-Identifier: GPL-3.0-or-later
"""
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import guide_shots as g
import phone_page_test as p


def blue(raw, x0, x1, y0, y1):                         # share of blue (theme day), 0 to 1
    pts = [(x, y) for y in range(y0, y1, 2) for x in range(x0, x1, 2)]
    return sum(1 for x, y in pts if (lambda c: c[2] > 27 and c[0] < 8 and c[1] < 34)(g.px(raw, x, y))) / len(pts)


def dark(raw, x0, x1, y0, y1):                         # number of dark pixels (text, icons)
    return sum(1 for y in range(y0, y1) for x in range(x0, x1) if max(g.px(raw, x, y)[::2]) < 8)


def page(raw): return blue(raw, 138, 164, 286, 312) > 0.35          # the four squares of the strip


# the groups of the data list, two in a row, and the middle of their tiles
RIDE, TRAINING, LAPS, CLIMB, ROUTE, WEATHER, BIKE, DEVICE = [(x, y) for y in (99, 157, 215, 273) for x in (63, 177)]


def picker(raw):                                       # eight tiles with a gap between them, all in sight
    bg = g.px(raw, 120, 72)
    return all(g.px(raw, 120, y) == bg and g.px(raw, x, y - 18) != bg and g.px(raw, x, y + 29) == bg for x, y in (RIDE, LAPS, ROUTE, BIKE, TRAINING, CLIMB, WEATHER, DEVICE))


def used(raw, t): return blue(raw, t[0] - 46, t[0] + 46, t[1] - 22, t[1] + 22) > 0.5   # the group of the data in use
def first(raw): return picker(raw) and not any(used(raw, t) for t in (RIDE, TRAINING, LAPS, CLIMB, ROUTE, WEATHER, BIKE, DEVICE))


def pick(s, group):                                    # a group, then its first row
    s.until("the groups", picker)
    s.tap(*group)
    s.until("the data of the group", lambda r: not picker(r))
    s.tap(120, 97)


def undo(raw): return page(raw) and dark(raw, 72, 108, 282, 316) > 40
def no_undo(raw): return page(raw) and dark(raw, 72, 108, 282, 316) < 10
def is_on(raw): return page(raw) and blue(raw, 192, 206, 290, 306) > 0.5
def is_off(raw): return page(raw) and blue(raw, 188, 234, 286, 310) < 0.05
def widget(raw): return not page(raw) and p.red(raw, 286, 312) > 10     # the strip of the chosen widget: the red bin


def frame(raw, x0, x1, y0, y1):                        # yellow pixels: the frame of the chosen widget
    return sum(1 for y in range(y0, y1) for x in range(x0, x1) if (lambda c: c[0] > 27 and c[1] > 45 and c[2] < 8)(g.px(raw, x, y)))


def rows(raw):                                         # pixels of a line between cells, in the first two rows (first at 77)
    return sum(1 for y in range(70, 84) if all(abs(g.px(raw, x, y)[0] - g.px(raw, 10, 50)[0]) > 1 for x in range(8, 40, 4)))


def open_activity(s, y=110):                           # Settings > Activities > Road (or the one at y), its last rows
    s.cmd("t 1")
    s.wait(50)                                         # boot screen
    s.english()
    for x, y1 in ((120, 282), (120, 282)):             # Next, Next
        s.tap(x, y1)
    s.drag(120, 280, 120, 60)
    s.tap(120, 260)                                    # Settings
    s.tap(120, 211)                                    # Activities
    s.tap(120, y)
    s.drag(120, 280, 120, 60)


def open_page(s, y):                                   # Data pages > the page at y
    open_activity(s)
    s.tap(120, 215)                                    # Data pages
    s.tap(120, y)
    s.until("the page", no_undo)


def free_cell(s):                                      # delete, then "+": a group, its first row, and back on the page
    open_page(s, 95)
    s.tap(60, 200)
    s.until("the widget", widget)
    s.tap(210, 298)
    s.until("the page after Delete", undo)
    s.tap(60, 200)
    s.until("the groups, none in use", first)
    pick(s, RIDE)
    s.until("the page after the choice", page)


def empty_blocks(s):                                   # Gravel, first page: the model Three blocks with its places empty
    open_gravel(s)
    s.tap(150, 298)
    s.tap(45, 130)                                     # Empty
    s.tap(150, 298)
    s.tap(120, 130)                                    # Three blocks: the first is 2x3
    s.until("filled with the usual data", lambda r: undo(r) and dark(r, 60, 180, 40, 170) > 100
            and dark(r, 60, 180, 180, 224) > 40 and dark(r, 60, 180, 230, 274) > 40)
    def clear(b):
        if b[18] != 3 or b[19:23] != bytes((8, 0, 0, 4)):
            raise AssertionError("not three blocks with the speed first: %s" % b[16:31].hex())
        b[19] = b[23] = b[27] = 0                      # FIELD_NONE, as older versions left them
    patch_gravel(s, clear)
    s.until("one place at the top", lambda r: no_undo(r) and dark(r, 119, 121, 40, 60) == 0 and rows(r) == 0)


def model_place(s):                                    # an empty place leads to the list too
    empty_blocks(s)
    s.tap(60, 60)
    s.until("the groups, none in use", first)
    pick(s, RIDE)
    s.until("the page after the choice", undo)
    s.tap(60, 60)
    s.until("a filled place is chosen", widget)


def empty_place(s):                                    # the bin of an empty place frees its cells, without filling it
    empty_blocks(s)
    s.tap(60, 60)
    s.until("the list with the bin", lambda r: first(r) and p.red(r, 34, 62) > 10)
    s.tap(214, 48)
    s.until("free cells at the top", lambda r: undo(r) and rows(r) > 0)


def cells(raw): return [g.px(raw, x, y) for y in range(28, 276, 2) for x in range(0, 240, 2)]   # the page over the strip


def undo_steps(s):                                     # one change at a time, back to the page as it was found
    open_page(s, 95)
    seen = [cells(s.step())]
    s.tap(60, 200)
    s.tap(210, 298)                                    # delete
    s.until("deleted", undo)
    seen.append(cells(s.step()))
    s.tap(60, 200)
    pick(s, DEVICE)                                    # a new widget
    s.until("added", undo)
    seen.append(cells(s.step()))
    s.tap(60, 200)
    s.tap(150, 298)
    s.tap(180, 250)                                    # moved: it changes place
    s.until("moved", lambda r: widget(r) and frame(r, 120, 240, 226, 276) > 200)
    s.cmd("k 1 0")
    s.until("none chosen", undo)
    seen.append(cells(s.step()))
    s.tap(150, 298)
    s.tap(120, 130)                                    # a model
    s.until("the model", undo)
    if any(a == b for a, b in zip(seen, seen[1:] + [cells(s.step())])):
        raise AssertionError("a change that does not show: the test proves nothing")
    while seen:
        s.tap(90, 298)
        was = seen.pop()
        s.until("%d changes left" % len(seen), lambda r: cells(r) == was and (undo(r) if seen else no_undo(r)))


def undo_format(s):                                    # taps in a row on Format are one change, and none when they go round
    open_page(s, 95)
    was = cells(s.step())
    s.tap(120, 60)
    s.until("chosen", widget)
    for _ in range(3):
        s.tap(90, 298)
    s.cmd("k 1 0")
    s.until("another format", lambda r: undo(r) and cells(r) != was)
    s.tap(90, 298)
    s.until("one undo", lambda r: no_undo(r) and cells(r) == was)
    s.tap(120, 60)
    for _ in range(4):                                 # 1x1 2x1 1x2 2x2: 2x3 has no room
        s.tap(90, 298)
    s.cmd("k 1 0")
    s.until("nothing to undo", lambda r: no_undo(r) and cells(r) == was)


def undo_limit(s):                                     # the last eight changes, not the ninth
    open_page(s, 95)
    for i in range(9):
        s.tap(210, 298)
        s.until("change %d" % (i + 1), lambda r: undo(r) and (is_on(r) if i % 2 else is_off(r)))
    for i in range(8):
        s.until("undo %d" % (i + 1), undo)
        s.tap(90, 298)
    s.until("after the first change", lambda r: is_off(r) and no_undo(r))
    s.cmd("k 1 0")
    s.until("the list of pages", lambda r: not page(r))
    s.tap(120, 95)
    s.until("nothing to undo", lambda r: is_off(r) and no_undo(r))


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


def groups(s):                                         # the group of the data in use is marked; back goes one step at a time
    open_page(s, 157)
    s.tap(120, 60)                                     # Time of Day
    s.until("the widget", widget)
    s.tap(30, 298)                                     # Data
    s.until("its group", lambda r: picker(r) and used(r, WEATHER) and not used(r, RIDE))
    s.tap(*WEATHER)
    s.until("its row", lambda r: not picker(r) and blue(r, 200, 224, 86, 110) > 0.2)
    s.cmd("k 1 0")                                     # left key
    s.until("the groups again", lambda r: picker(r) and used(r, WEATHER))
    s.cmd("k 1 0")
    s.until("the widget again", widget)
    s.tap(30, 298)
    s.until("the groups", picker)
    s.tap(*DEVICE)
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


def in_ride(s):                                        # the ride shows the page as it was left in the editor, also without a restart
    open_page(s, 95)
    s.tap(60, 200)
    s.until("chosen", widget)
    s.tap(210, 298)
    s.until("deleted", undo)
    s.cmd("k 2 0")                                     # right key: the ride starts, the menus close
    s.until("a free cell in the ride too", lambda r: not page(r) and p.red(r, 6, 24) > 10 and dark(r, 20, 220, 50, 130) > 200
            and dark(r, 4, 116, 206, 256) == 0 and dark(r, 124, 236, 206, 256) > 20)


def move(s):                                           # Move: the arrow goes back to the widget, a free cell takes it
    open_page(s, 95)
    s.tap(60, 200)
    s.tap(210, 298)                                    # a free cell to move to
    s.tap(60, 250)
    s.tap(150, 298)
    s.until("the lit cells", lambda r: not page(r) and blue(r, 0, 120, 176, 178) > 0.8)
    s.tap(56, 316)
    s.until("the widget again", widget)
    s.tap(150, 298)
    s.tap(60, 200)
    s.until("the widget in its new place", lambda r: widget(r) and frame(r, 0, 120, 176, 228) > 200)


def lit(raw, x0, x1, y0, y1): return blue(raw, x0, x1, y0, y0 + 2) > 0.8 and blue(raw, x0, x1, y1 - 2, y1) > 0.8   # a place to go to


def swap(s):                                           # a full page: a widget changes place with one of its format, not with others
    open_page(s, 95)
    s.tap(60, 200)
    s.until("chosen", widget)
    s.tap(150, 298)
    s.until("lit: its format only", lambda r: not widget(r) and not page(r) and lit(r, 124, 236, 177, 226) and lit(r, 4, 116, 227, 276)
            and blue(r, 0, 240, 28, 30) < 0.1 and frame(r, 0, 120, 176, 228) > 200)
    s.press(120, 60)                                   # another format: told, nothing moves
    s.until("the message", lambda r: dark(r, 36, 204, 172, 190) > 100)
    s.until("still moving", lambda r: not widget(r) and not page(r))
    s.wait(40)
    s.tap(180, 250)
    s.until("chosen in the place of the other", lambda r: widget(r) and frame(r, 120, 240, 226, 276) > 200 and frame(r, 0, 118, 176, 224) == 0)
    s.tap(180, 250)
    s.until("the page changed", undo)
    s.tap(90, 298)                                     # undo
    s.until("as before", no_undo)


def map_at(raw, y0, y1): return blue(raw, 110, 170, y0, y1) > 0.03    # the route of the drawn map


def swap_drawn(s):                                     # the map and the climb profile, drawn in their own way, change place too
    open_activity(s)
    s.tap(120, 269)                                    # Climb page
    s.tap(120, 95)                                     # Edit
    for x, y in ((60, 50), (180, 50), (60, 100), (180, 100)):   # only the profile stays
        s.tap(x, y)
        s.tap(210, 298)
    s.tap(120, 200)
    s.tap(90, 298)                                     # the profile: 2x3 to 2x2
    s.until("2x2", lambda r: widget(r) and frame(r, 0, 240, 126, 226) > 200 and frame(r, 0, 240, 228, 276) == 0)
    s.tap(120, 200)
    s.tap(60, 50)
    s.until("the list", picker)
    pick(s, ROUTE)                                     # the map
    s.until("the map above", lambda r: page(r) and map_at(r, 32, 122) and not map_at(r, 130, 222) and dark(r, 60, 180, 130, 222) > 40)
    s.tap(60, 50)
    s.tap(150, 298)
    s.until("the profile is lit", lambda r: not widget(r) and lit(r, 4, 236, 127, 225))
    s.tap(120, 200)
    s.until("the profile above", lambda r: widget(r) and frame(r, 0, 240, 126, 226) > 200
            and dark(r, 60, 180, 32, 122) > 40 and map_at(r, 130, 222) and not map_at(r, 32, 122))


def stay(s):                                           # its own place: back to the widget, nothing changed and nothing written
    open_page(s, 95)
    before = saved(s)
    s.tap(60, 200)
    s.tap(150, 298)
    s.tap(60, 200)
    s.until("chosen where it was", lambda r: widget(r) and frame(r, 0, 120, 176, 228) > 200)
    s.tap(60, 200)
    s.until("nothing changed", no_undo)
    if saved(s) != before:
        raise AssertionError("written for nothing")


def nowhere(s):                                        # no place to go to: the key is dimmed and does nothing
    open_page(s, 95)
    s.tap(60, 200)
    s.until("a key that works", lambda r: widget(r) and dark(r, 122, 178, 280, 318) > 40)
    s.tap(120, 60)                                     # the only one of its format
    s.until("dimmed", lambda r: widget(r) and dark(r, 122, 178, 280, 318) < 10 and dark(r, 62, 118, 280, 318) > 40)
    s.tap(150, 298)
    s.until("still chosen", widget)


def wide(s):                                           # two columns wide: the whole row is lit, and its right half works too
    open_page(s, 95)
    s.tap(150, 298)
    s.tap(45, 130)                                     # Empty
    s.tap(60, 60)
    pick(s, RIDE)                                      # Speed
    s.tap(60, 60)
    s.until("chosen", widget)
    for _ in range(5):                                 # to 2x1
        r = s.step()
        if frame(r, 122, 240, 28, 78) > 200 and frame(r, 0, 240, 84, 276) == 0:
            break
        s.tap(90, 298)
    s.tap(150, 298)
    s.until("the row is lit", lambda r: not widget(r) and lit(r, 4, 116, 227, 276) and lit(r, 124, 236, 227, 276))
    s.tap(180, 250)
    s.until("moved", lambda r: widget(r) and frame(r, 0, 120, 226, 276) > 200 and frame(r, 122, 240, 226, 276) > 200)


def choose(s):                                         # a tap chooses, a second one or the left key lets it go
    open_page(s, 95)
    s.tap(60, 200)
    s.until("chosen", lambda r: widget(r) and frame(r, 0, 120, 176, 228) > 200)
    s.tap(180, 250)
    s.until("another one", lambda r: widget(r) and frame(r, 120, 240, 226, 276) > 200 and frame(r, 0, 118, 176, 224) == 0)
    s.tap(180, 250)
    s.until("none, nothing changed", no_undo)
    s.tap(60, 200)
    s.until("chosen", widget)
    s.cmd("k 1 0")                                     # left key
    s.until("none, still on the page", no_undo)
    s.cmd("k 1 0")
    s.until("the list of pages", lambda r: not page(r) and not widget(r))


def formats(s):                                        # Format: the next one that fits, round again
    open_page(s, 95)
    s.tap(150, 298)
    s.tap(45, 130)                                     # Empty
    s.tap(60, 60)
    pick(s, RIDE)                                      # Speed, in the format it likes best
    s.tap(60, 60)
    s.until("chosen", widget)
    five_formats(s)


def five_formats(s):                                   # six looks at the chosen widget, five taps on Format between them
    seen = []
    for _ in range(6):
        r = s.step()
        seen.append((frame(r, 0, 240, 28, 276), frame(r, 122, 240, 28, 276) > 0))
        s.tap(90, 298)
    s.until("still chosen", widget)
    if len(set(seen)) != 5 or seen[0] != seen[5]:      # 1x1 2x1 1x2 2x2 2x3
        raise AssertionError("formats: %s" % seen)


def saved(s):                                          # when the settings (two copies) were last written
    d = os.path.join(s.tmp.name, "openvelo/config")
    return max(os.stat(os.path.join(d, f)).st_mtime_ns for f in os.listdir(d) if f.startswith("settings-"))


def saves(s):                                          # quick taps on Format are one write, after the last one or on leaving
    open_page(s, 95)
    s.tap(150, 298)
    s.tap(45, 130)                                     # Empty
    s.tap(60, 60)
    pick(s, RIDE)                                      # Speed
    s.tap(60, 60)
    s.until("chosen", widget)
    before = saved(s)
    for _ in range(4):
        s.press(90, 298)
        s.wait(3)
    if saved(s) != before:
        raise AssertionError("written at every tap")
    s.until("one write after the last tap", lambda r: saved(s) != before)
    once = saved(s)
    s.wait(25)
    if saved(s) != once:
        raise AssertionError("written twice")
    s.press(90, 298)
    s.wait(2)
    s.cmd("k 1 0")                                     # left key twice: none chosen, out of the page
    s.wait(2)
    s.cmd("k 1 0")
    s.wait(2)
    if saved(s) == once:
        raise AssertionError("leaving the page did not save")


def power_off(s):                                      # a format not written yet is written before the power goes
    open_page(s, 95)
    s.tap(120, 150)
    s.tap(210, 298)                                    # room under the first widget
    s.tap(120, 60)
    s.until("chosen", widget)
    before = saved(s)
    s.press(90, 298)
    s.wait(2)
    if saved(s) != before:
        raise AssertionError("written at once: the test proves nothing")
    s.cmd("k 0 1")                                     # power key held, then pressed: off
    s.cmd("k 0 0")
    s.step()
    if saved(s) == before:
        raise AssertionError("not written before the power went")


def open_gravel(s):                                    # Gravel: not in use, its pages are read again from their file
    open_activity(s, 164)
    s.tap(120, 215)                                    # Data pages
    s.tap(120, 95)


def patch_gravel(s, change):                           # the first page, open and already saved, is changed in its file and read again
    d = os.path.join(s.tmp.name, "openvelo/config")
    names = [os.path.join(d, f) for f in os.listdir(d) if f.startswith("pages-gravel-")]
    path = max(names, key=lambda f: struct.unpack_from("<I", open(f, "rb").read(), 4)[0])   # the newest of the two copies
    b = bytearray(open(path, "rb").read())             # magic, seq, len, crc (ov_slot.c); version, enabled, n, widgets
    change(b)
    struct.pack_into("<I", b, 12, zlib.crc32(b[4:12] + b[16:]))
    with open(path, "wb") as f:
        f.write(b)
    s.tap(30, 298)                                     # back, and out of the data pages
    s.cmd("k 1 0")
    s.wait(10)
    s.tap(120, 215)
    s.tap(120, 95)


def old_format(s):                                     # a clock in 2x3, no longer offered, keeps that format among its choices
    open_gravel(s)
    s.tap(120, 150)
    s.tap(210, 298)                                    # room under the first widget
    s.tap(120, 60)
    s.tap(90, 298)                                     # Speed: 2x2 to 2x3
    s.until("2x3", lambda r: widget(r) and frame(r, 0, 240, 160, 178) > 200)
    s.tap(120, 60)
    s.wait(50)                                         # written
    def clock(b):
        if b[19:23] != bytes((8, 0, 0, 4)):
            raise AssertionError("not the speed in 2x3: %s" % b[16:23].hex())
        b[19] = 1                                      # FIELD_TIME_OF_DAY
    patch_gravel(s, clock)
    s.tap(120, 60)
    s.until("the clock in 2x3", lambda r: widget(r) and frame(r, 0, 240, 160, 178) > 200)
    five_formats(s)


def climb_unique(s):                                   # climb page: the profile, one per page, moves to the chosen widget
    open_activity(s)
    s.tap(120, 269)                                    # Climb page
    s.tap(120, 95)                                     # Edit
    for x, y in ((60, 50), (180, 50), (60, 100), (180, 100)):   # only the profile stays
        s.tap(x, y)
        s.tap(210, 298)
    s.tap(60, 100)
    pick(s, RIDE)                                      # Speed, added after the profile: the last of the page
    s.tap(60, 100)
    s.until("chosen", lambda r: widget(r) and frame(r, 0, 120, 77, 127) > 200)
    s.tap(30, 298)                                     # Data
    s.until("the list", picker)
    pick(s, CLIMB)                                     # Climb profile
    s.until("the profile, still chosen", lambda r: widget(r) and frame(r, 122, 240, 77, 180) > 200 and frame(r, 0, 240, 180, 276) == 0)


def newest(s, act):                                    # the newest of the two saved copies of the pages of an activity
    d = os.path.join(s.tmp.name, "openvelo/config")
    files = [open(os.path.join(d, f), "rb").read() for f in os.listdir(d) if f.startswith("pages-%s-" % act)]
    return max(files, key=lambda b: struct.unpack_from("<I", b, 4)[0])


def writes(s, act): return struct.unpack_from("<I", newest(s, act), 4)[0]   # goes up by one at every write


def pages_file(s, act):                                # the five saved pages, as bytes
    b = newest(s, act)[17:]                            # after the header and the version
    n = len(b) // 5
    return [b[i * n:(i + 1) * n] for i in range(5)]


UP, DOWN = 167, 209                                    # the arrows of a row of Reorder


def order_y(i): return 95 + 50 * i                     # the row of page i


def open_order(s):                                     # Data pages of the activity in use > Reorder
    open_activity(s)
    s.tap(120, 215)
    s.drag(120, 280, 120, 60)
    p.at_rest(s)
    s.tap(120, 215)
    s.until("the first page cannot go up, the last not down", lambda r: dark(r, 200, 218, 85, 105) > 5 and dark(r, 158, 176, 85, 105) == 0
            and dark(r, 158, 176, 285, 305) > 5 and dark(r, 200, 218, 285, 305) == 0)


def moved(s, x, i, to):                                # one arrow: the page moves by one and gets the yellow frame
    s.press(x, order_y(i))
    s.until("page %d framed" % (to + 1), lambda r: frame(r, 20, 220, order_y(to) - 26, order_y(to) - 21) > 200)


def check_order(s, act, was, order):
    now = pages_file(s, act)
    if len(set(was)) != 5 or now != [was[i] for i in order]:
        raise AssertionError("order %s, not %s" % ([was.index(b) if b in was else "?" for b in now], order))


def two_columns(raw, y0=56):                           # the line between two cells side by side, at this height
    return all(g.px(raw, 119, y) != g.px(raw, 112, y) or g.px(raw, 120, y) != g.px(raw, 112, y) for y in range(y0, y0 + 10))


def big_figure(raw): return not two_columns(raw) and two_columns(raw, 224) and two_columns(raw, 276)   # wide at the top, pairs at the bottom


def order(s):                                          # Reorder: whole pages move, one write, kept after a restart and in the ride
    open_order(s)
    was = pages_file(s, "road")
    s.tap(UP, order_y(0))                              # dimmed: nothing happens
    s.tap(DOWN, order_y(4))
    s.wait(25)
    check_order(s, "road", was, [0, 1, 2, 3, 4])
    before = writes(s, "road")
    moved(s, UP, 2, 1)
    moved(s, UP, 1, 0)
    moved(s, DOWN, 3, 4)                               # the page that is off moves too
    s.cmd("k 1 0")                                     # left key: out, saved at once
    s.wait(2)
    check_order(s, "road", was, [2, 0, 1, 4, 3])
    if writes(s, "road") != before + 1:
        raise AssertionError("%d writes, not one" % (writes(s, "road") - before))
    s.p.kill()
    s.p.wait()
    s.p = g.subprocess.Popen(s.p.args, stdin=g.subprocess.PIPE, stdout=g.subprocess.PIPE, stderr=g.subprocess.DEVNULL, cwd=g.ROOT)
    s.cmd("t 1")
    s.wait(50)
    check_order(s, "road", was, [2, 0, 1, 4, 3])
    s.cmd("k 2 0")                                     # right key: the ride starts
    s.until("the page of small cells first in the ride", two_columns)
    s.cmd("k 1 0")                                     # left key: the next page
    s.until("then the big figure", big_figure)


def order_off(s):                                      # an order not written yet is written before the power goes
    open_order(s)
    was = pages_file(s, "road")
    moved(s, DOWN, 0, 1)
    check_order(s, "road", was, [0, 1, 2, 3, 4])       # still the old one, or the test proves nothing
    s.cmd("k 0 1")                                     # power key held, then pressed: off
    s.cmd("k 0 0")
    s.step()
    check_order(s, "road", was, [1, 0, 2, 3, 4])


def order_other(s):                                    # an activity not in use: only its pages move
    open_gravel(s)                                     # a change and its undo write the file
    s.tap(210, 298)
    s.tap(210, 298)
    s.wait(5)
    s.tap(30, 298)
    s.wait(5)
    was, road = pages_file(s, "gravel"), pages_file(s, "road")
    s.drag(120, 280, 120, 60)
    p.at_rest(s)
    s.tap(120, 215)
    moved(s, DOWN, 0, 1)
    s.until("saved without leaving", lambda r: pages_file(s, "gravel") != was)
    check_order(s, "gravel", was, [1, 0, 2, 3, 4])
    check_order(s, "road", road, [0, 1, 2, 3, 4])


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
    g.together(run, [(c,) for c in (free_cell, model_place, empty_place, climb_page, groups, strip, in_ride, move, swap, swap_drawn, stay, nowhere, wide, choose, formats, saves, climb_unique, power_off, old_format, undo_steps, undo_format, undo_limit, order, order_off, order_other)], bad)
    sys.exit("\n".join(bad) if bad else 0)
