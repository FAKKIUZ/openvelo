#!/usr/bin/env python3
# Battery drain from the CSV files of the battery probe (README.md in this folder).
# SPDX-License-Identifier: GPL-3.0-or-later
"""python3 -B -I battery_report.py battery-001.csv [more.csv] [--skip 15] [--ride] [--from-pct 90 --to-pct 70]

One block per file. Rows with the cable in are left out, those with its state unknown are kept and reported; each stretch without the cable is reported by itself.
  --skip N      leave out the first N minutes of each stretch (settling after the charge), default 0
  --ride        only rows recorded with a ride running for the whole minute
  --from-pct / --to-pct   only rows with the charge in this window, to compare runs over the same part of the charge
  --selftest    check the arithmetic on made-up data
"""
import argparse
import contextlib
import csv
import io
import sys

AVG = [("bl_avg", "brightness %"), ("light", "light sensor"), ("off_pct", "screen off %"), ("map_pct", "map page %"),
       ("riding_pct", "riding %"), ("paused_pct", "paused %"), ("renders", "map renders/min"), ("render_ms", "map render ms/min"),
       ("ui_ms", "interface ms/min"), ("idle0_pct", "core 0 idle %"), ("idle1_pct", "core 1 idle %"),
       ("wifi_on_pct", "Wi-Fi on %"), ("bt_on", "Bluetooth switch"), ("bt_link_pct", "phone linked %"), ("fix_pct", "GPS fix %"),
       ("sats", "satellites"), ("rmc", "GPS RMC/min"), ("ant_live", "ANT+ live"), ("ant_search", "ANT+ searching"),
       ("write_ms", "probe write ms")]
GAP_S = 150      # rows further apart than this are not one stretch
MIN_H = 0.5      # shorter: the whole points of the charge say too little


def read(text):
    rows = []
    for r in csv.DictReader(line for line in io.StringIO(text) if not line.startswith("#")):
        try:
            row = {k: float(v) if v else None for k, v in r.items() if k is not None}
        except (TypeError, ValueError):
            continue                      # a line cut by a power loss
        if None in (row.get("up_s"), row.get("mv"), row.get("pct"), row.get("ram_min")) or row["mv"] <= 0:
            continue                      # cut line, or no battery reading yet
        rows.append(row)
    return rows


def stretches(rows, args):
    out, cur = [], []
    for r in rows:
        keep = (r["cable"] != 1 and (not args.ride or r["riding_pct"] >= 100)
                and args.to_pct <= r["pct"] <= args.from_pct)
        if cur and (not keep or not 0 < r["up_s"] - cur[-1]["up_s"] <= GAP_S):
            out.append(cur)
            cur = []
        if keep:
            cur.append(r)
    if cur:
        out.append(cur)
    out = [[r for r in s if r["up_s"] - s[0]["up_s"] >= args.skip * 60] for s in out]
    return [s for s in out if len(s) > 1]


def slope(s, key):
    """Least squares, per hour."""
    n = len(s)
    x = [r["up_s"] / 3600 for r in s]
    y = [r[key] for r in s]
    mx, my = sum(x) / n, sum(y) / n
    return sum((a - mx) * (b - my) for a, b in zip(x, y)) / sum((a - mx) ** 2 for a in x)


def result(s):
    hours = (s[-1]["up_s"] - s[0]["up_s"]) / 3600
    return {"hours": hours, "ends": (s[0]["pct"] - s[-1]["pct"]) / hours, "error": 1 / hours,
            "fit": -slope(s, "pct"), "mv": -slope(s, "mv")}


def report(name, text, args):
    print(f"== {name}")
    for line in text.splitlines()[:1]:
        if line.startswith("#"):
            print("  " + line[1:].strip())
    found = stretches(read(text), args)
    if not found:
        print("  no usable stretch without the cable")
    for s in found:
        r = result(s)
        print(f"  {r['hours']:.2f} h, {s[0]['pct']:.0f} -> {s[-1]['pct']:.0f} %, {s[0]['mv']:.0f} -> {s[-1]['mv']:.0f} mV")
        print(f"    drain {r['ends']:.1f} %/h (+-{r['error']:.1f}), line fit {r['fit']:.1f} %/h, {r['mv']:.0f} mV/h")
        if r["hours"] < MIN_H:
            print("    TOO SHORT: do not use these numbers")
        unknown = sum(x["cable"] not in (0, 1) for x in s)
        if unknown:
            print(f"    WARNING: cable state unknown in {unknown} of {len(s)} rows: if it was in, the drain is wrong")
        for key, label in AVG:
            v = [x[key] for x in s if x.get(key) is not None]
            if v:
                print(f"    {label:20} {sum(v) / len(v):10.1f}   (min {min(v):.1f}, max {max(v):.1f})")


def options(argv):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("files", nargs="*")
    p.add_argument("--skip", type=float, default=0)
    p.add_argument("--ride", action="store_true")
    p.add_argument("--from-pct", type=float, default=100)
    p.add_argument("--to-pct", type=float, default=0)
    p.add_argument("--selftest", action="store_true")
    return p.parse_args(argv)


HEAD = ("up_s,utc,mv,pct,cable,bl_avg,bl_auto,light,off_pct,map_pct,riding_pct,paused_pct,renders,render_ms,ui_ms,"
        "idle0_pct,idle1_pct,wifi_on_pct,wifi_link_pct,bt_on,bt_link_pct,fix_pct,sats,rmc,ant_live,ant_search,write_ms,ram_free,ram_min")


def made_up(minutes, per_h, cable=lambda m: 0, riding=lambda m: 100):
    out = ["# openvelo battery probe 1, firmware test", HEAD]
    for m in range(minutes + 1):
        pct = int(90.5 - per_h * m / 60)
        out.append(f"{60 * (m + 1)},,{4000 - 2 * m},{pct},{cable(m)},50,0,3000,0,100,{riding(m)},0,20,2000,900,"
                   "80,70,0,0,1,100,100,18,60,2.0,0.0,5,90000,80000")
    return "\n".join(out) + "\n"


def selftest():
    a = options([])
    s = stretches(read(made_up(120, 8)), a)
    r = result(s[0])
    assert len(s) == 1 and abs(r["hours"] - 2) < 1e-9 and abs(r["ends"] - 8) <= r["error"], r
    assert abs(r["fit"] - 8) < 0.2 and abs(r["mv"] - 120) < 1e-6, r
    s = stretches(read(made_up(120, 8, cable=lambda m: int(50 <= m < 60))), a)
    assert [len(x) for x in s] == [50, 61], [len(x) for x in s]
    s = stretches(read(made_up(120, 8, riding=lambda m: 100 if m >= 30 else 0)), options(["--ride"]))
    assert [len(x) for x in s] == [91]
    s = stretches(read(made_up(120, 8)), options(["--skip", "15"]))
    assert s[0][0]["up_s"] == 960
    s = stretches(read(made_up(120, 8)), options(["--from-pct", "85", "--to-pct", "80"]))
    assert s[0][0]["pct"] == 85 and s[0][-1]["pct"] == 80
    assert len(read(made_up(3, 8)[:-60])) == 3          # the last line is cut
    assert len(read(made_up(3, 8).replace(",4000,", ",0,"))) == 3   # no reading yet
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        report("a", made_up(60, 8, cable=lambda m: -1 if m < 2 else 0), a)
        report("b", made_up(60, 8), a)
    assert out.getvalue().count("WARNING: cable state unknown in 2 of 61 rows") == 1, out.getvalue()
    print("selftest ok")


def main():
    args = options(sys.argv[1:])
    if args.selftest:
        return selftest()
    if not args.files:
        sys.exit("give at least one CSV file (--help)")
    for f in args.files:
        try:
            with open(f, encoding="ascii", errors="replace") as h:
                text = h.read()
        except OSError as e:
            sys.exit(f"{f}: {e.strerror}")
        report(f, text, args)


if __name__ == "__main__":
    main()
