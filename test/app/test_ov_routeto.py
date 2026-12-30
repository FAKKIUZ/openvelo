#!/usr/bin/env python3
"""Builds two road nets with tools/gen_roads.py and runs the C test on them. SPDX-License-Identifier: GPL-3.0-or-later
    test_ov_routeto.py TEST_BINARY OUT_DIR
"""
import array
import os
import random
import subprocess
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
import gen_roads  # noqa: E402

LAT, LON = 45600000, 9800000


def write(name, points, ways):
    path = os.path.join(sys.argv[2], name)
    lat, lon = array.array("i", (p[0] for p in points)), array.array("i", (p[1] for p in points))
    with open(path, "wb") as f:
        f.write(gen_roads.build(lat, lon, ways))
    return path


# the net of test_ov_router.py
small = write("routeto-small.ovroads",
              [(LAT, LON), (LAT + 10000, LON), (LAT + 30000, LON), (LAT + 10000, LON + 4000), (LAT + 10000, LON + 40000)],
              [([0, 1, 2], gen_roads.ROAD, 0), ([1, 3, 4], gen_roads.ROAD, 0)])

# a grid of 40 x 40 crossings, 5,000 microdegrees apart and a little out of place: roads of every class, some one way, some missing
rnd, N, STEP = random.Random(7), 40, 5000
points = [(LAT + y * STEP + rnd.randint(-900, 900) * (0 < y < N - 1), LON + x * STEP + rnd.randint(-900, 900) * (0 < x < N - 1))
          for y in range(N) for x in range(N)]
ways = []
for y in range(N):
    for x in range(N):
        for to in ([y * N + x + 1] if x + 1 < N else []) + ([(y + 1) * N + x] if y + 1 < N else []):
            edge = y in (0, N - 1) or x in (0, N - 1)
            if edge or rnd.random() > 0.1:
                ways.append(([y * N + x, to], rnd.choice(range(7)), 0 if edge else rnd.choice((0, 0, 0, 1, -1))))
# two short roads apart from the net: one 55 m south of the corner, one 500 m
for south in (500, 5000):
    k = len(points)
    points += [(LAT - south, LON + 1000 * i) for i in range(4)]
    ways.append(([k, k + 1, k + 2, k + 3], gen_roads.ROAD, 0))
big = write("routeto-grid.ovroads", points, ways)

if subprocess.call([sys.argv[1], small, big]):
    sys.exit(1)
for profile in range(4):        # against a second search, on random pairs
    if subprocess.call([sys.argv[1], big, "10", "60", str(profile), "0", str(profile)], stdout=subprocess.DEVNULL):
        sys.exit("test_ov_routeto: not the best way, profile %d" % profile)
