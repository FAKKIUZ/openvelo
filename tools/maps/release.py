#!/usr/bin/env python3
"""openvelo: what the maps repository does between building and publishing. SPDX-License-Identifier: GPL-3.0-or-later

Usage: release.py check <maps-dir> [previous-catalog.json]   fails if the release must not go public
       release.py index <index.json> <country-path> <tag> <YYYY-MM-DD>   points the index at a new release of one country
Format: docs/architecture/map-distribution.md. Downloads and uploads nothing.
"""
import datetime, hashlib, json, pathlib, re, sys

REPO = "https://github.com/FAKKIUZ/openvelo-maps/releases/download"
MAGIC = {".map": b"mapsforge binary OSM", ".ovroads": b"OVRD\x01\x00", ".ovtowns": b"OVTN"}
# smaller than this is a broken build, also the first time, when there is nothing to compare with
FLOOR = {".map": 500_000, ".ovroads": 200_000, ".ovtowns": 5_000}
MIN_OF_BEFORE = 0.7             # a file this much smaller than last time is a broken build
# the far north and the outback have almost no municipal boundaries: a town file with few or no towns is expected there
NO_TOWNS_FLOOR = ("yukon-", "northwest-territories-", "northern-territory-", "western-australia-", "pac-", "carib-", "sa-")


def check(root, previous):
    catalog = json.loads((root / "catalog.json").read_text(encoding="utf-8"))
    before = {}
    if previous:
        for region in json.loads(previous.read_text(encoding="utf-8"))["regions"]:
            for f in region["files"]:
                before[f["name"]] = f["size"]
    bad = []
    names = set()
    for region in catalog["regions"]:
        for f in region["files"]:
            path = root / region["path"] / f["name"]
            names.add(f["name"])
            with path.open("rb") as h:
                head = h.read(32)
                h.seek(0)
                digest = hashlib.file_digest(h, "sha256").hexdigest()
            size, kind = path.stat().st_size, path.suffix
            if size != f["size"] or digest != f["sha256"]:
                bad.append(f"{f['name']}: not the file in the catalog")
            if not head.startswith(MAGIC.get(kind, b"")):
                bad.append(f"{f['name']}: wrong header")
            if size > 2**31 - 1:   # a release asset must stay under 2 GiB
                bad.append(f"{f['name']}: {size} bytes, over the limit")
            exempt = kind == ".ovtowns" and f["name"].startswith(NO_TOWNS_FLOOR)
            if size < FLOOR.get(kind, 0) and not exempt:
                bad.append(f"{f['name']}: only {size} bytes")
            if size < MIN_OF_BEFORE * before.get(f["name"], 0):
                bad.append(f"{f['name']}: {size} bytes, was {before[f['name']]}")
    for name in sorted(set(before) - names):
        bad.append(f"{name}: was published, now missing")
    if bad:
        sys.exit("\n".join(bad))
    print(f"ok: {len(names)} files")


MAX_COUNTRIES = 160   # OV_MAPDL_COUNTRIES: the firmware rejects a longer index


def index(path, country, tag, date):
    if not re.fullmatch(r"[a-z0-9-]+/[a-z0-9-]+", country) or not re.fullmatch(r"[a-z0-9][a-z0-9.-]*", tag):
        sys.exit("bad country or tag")
    datetime.date.fromisoformat(date)
    old = json.loads(path.read_text(encoding="utf-8"))["countries"] if path.exists() else []
    countries = [c for c in old if c["path"] != country]
    countries.append({"path": country, "date": date, "catalog": f"{REPO}/{tag}/catalog.json"})
    countries.sort(key=lambda c: c["path"])
    if len(countries) > MAX_COUNTRIES:
        sys.exit(f"index: {len(countries)} countries, the firmware holds {MAX_COUNTRIES}")
    path.write_text(json.dumps({"version": 1, "countries": countries}, indent=1) + "\n", encoding="utf-8")


if __name__ == "__main__":
    a = sys.argv[1:]
    if a[:1] == ["check"] and len(a) in (2, 3):
        check(pathlib.Path(a[1]), pathlib.Path(a[2]) if len(a) == 3 else None)
    elif a[:1] == ["index"] and len(a) == 5:
        index(pathlib.Path(a[1]), *a[2:])
    else:
        sys.exit(__doc__)
