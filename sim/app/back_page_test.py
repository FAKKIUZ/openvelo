#!/usr/bin/env python3
"""Leaves the route in the firmware simulator and checks the yellow card of the way back: the arrow and the words go together.

    make back-page-test      (builds build/appsim first; not part of `make check`)

Made-up roads, no map: the route goes north; the rider takes a side road east, then a road beside the route, which comes back to
it further on. First the way back is behind, then ahead with its turn far away, then the turn is near. Standard library only.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import array
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [HERE, os.path.join(HERE, "..", "..", "tools")]
import editor_page_test as e
import gen_roads
import guide_shots as g
import turn_page_test as t

LAT, WEST, EAST = 45.6940, 9.6600, 9.66385             # the two roads are 300 m apart
LEAVE, REJOIN, END = LAT + 0.0018, LAT + 0.0090, LAT + 0.0225   # 200 m, 1 km and 2.5 km from the start
ROUTE = ((LAT, WEST), (END, WEST))
RIDE = ((LAT, WEST), (LEAVE, WEST), (LEAVE, EAST), (REJOIN, EAST), (REJOIN, WEST), (END, WEST))
POINTS = ((LAT, WEST), (LEAVE, WEST), (REJOIN, WEST), (END, WEST), (LEAVE, EAST), (REJOIN, EAST))
WAYS = ((0, 1, 2, 3), (1, 4), (4, 5), (5, 2))


def roads(path):                                      # with a point every 50 m or less: the rider is looked for at the points
    at, ways = list(POINTS), []
    for w in WAYS:
        way = [w[0]]
        for a, b in zip(w, w[1:]):
            (y0, x0), (y1, x1) = POINTS[a], POINTS[b]
            n = int(max(abs(y1 - y0) / 0.00045, abs(x1 - x0) / 0.00064)) + 1
            for k in range(1, n):
                at.append((y0 + (y1 - y0) * k / n, x0 + (x1 - x0) * k / n))
                way.append(len(at) - 1)
            way.append(b)
        ways.append((way, gen_roads.ROAD, 0))
    lat, lon = (array.array("i", (round(q[i] * 1e6) for q in at)) for i in (0, 1))
    with open(path, "wb") as f:
        f.write(gen_roads.build(lat, lon, ways))


def amber(raw, x, y):
    r, gr, b = g.px(raw, x, y)
    return r > 22 and 34 < gr < 48 and b < 8


def card(raw): return amber(raw, 12, 38) and amber(raw, 52, 78) and not amber(raw, 62, 60)   # the square of the arrow; a strip is all amber


def ink(raw, x0, x1, y0, y1): return sum(1 for y in range(y0, y1) for x in range(x0, x1) if g.px(raw, x, y)[1] < 20)


def arrow(raw):                                        # by where the drawing is in its square, x 9-57, y 35-83
    if ink(raw, 11, 20, 42, 76) == 0 and ink(raw, 46, 55, 42, 76) == 0:
        return "straight"
    if ink(raw, 10, 22, 60, 82) > 20:                  # the head low at the left
        return "round"
    if ink(raw, 10, 22, 36, 58) > 20 and ink(raw, 10, 22, 64, 82) == 0:
        return "left"
    return "other"


def words(raw):                                        # by their width
    x = [x for x in range(64, 230) if any(g.px(raw, x, y)[1] < 36 for y in range(66, 80))]
    n = x[-1] - x[0] if x else 0
    return "round" if 84 < n < 98 else "line" if 140 < n < 165 else "left" if 50 < n < 70 else "other %d" % n


def main():
    popen = g.subprocess.Popen

    def with_roads(args, **kw):                        # the card and the ride of this test, before the simulator reads them
        maps = os.path.join(args[1], "openvelo/maps")
        os.makedirs(maps)
        roads(os.path.join(maps, "test.ovroads"))
        with open(args[2], "w") as f:
            f.write("".join("%f %f\n" % q for q in RIDE))
        return popen(args, **kw)

    g.subprocess.Popen = with_roads
    try:
        s = t.Sim(route=ROUTE)
    finally:
        g.subprocess.Popen = popen
    seen = []
    try:
        e.open_page(s, 95)
        s.cmd("k 2 0")
        s.cmd("r")
        s.cmd("v 60")
        end = time.monotonic() + 110
        last = None
        while time.monotonic() < end and (not seen or seen[-1] != ("left", "left")):
            raw = s.step()
            now = (arrow(raw), words(raw)) if card(raw) else None
            if now and now == last and (not seen or seen[-1] != now):   # twice: not a picture half drawn
                seen.append(now)
                g.png(raw, os.path.join(g.APP, "back_page_%d_%s.png" % (len(seen), now[0])))
            last = now
            time.sleep(0.1)
    finally:
        s.close()
    want = [("round", "round"), ("straight", "line"), ("left", "left")]
    if seen != want:
        sys.exit("arrow and words of the card, in order: %s (pictures in build/appsim/back_page_*.png)" % seen)
    print("ok:", seen)


if __name__ == "__main__":
    main()
