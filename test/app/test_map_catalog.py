"""openvelo: tools/maps/catalog.py on synthetic files. SPDX-License-Identifier: GPL-3.0-or-later"""
import hashlib, json, pathlib, re, subprocess, sys, tempfile

TOOL = pathlib.Path(__file__).parents[2] / "tools/maps/catalog.py"


def run(root, tag="maps-2026-12", date="2026-12-16"):
    return subprocess.run([sys.executable, "-B", "-I", TOOL, root, tag, date], capture_output=True).returncode


with tempfile.TemporaryDirectory() as t:
    root = pathlib.Path(t)
    it = root / "europe/italy"
    assert run(t) != 0, "no folder"
    it.mkdir(parents=True)
    assert run(t) != 0, "no regions"
    for r in ("veneto", "lombardia"):
        (it / r).mkdir()
        (it / r / f"{r}.map").write_bytes(r.encode())
        (it / r / f"{r}.ovroads").write_bytes(b"roads")
        (it / r / f"{r}.ovtowns").write_bytes(b"towns")
    assert run(t) == 0
    c = json.loads((root / "catalog.json").read_text())
    assert [r["id"] for r in c["regions"]] == ["lombardia", "veneto"]
    f = c["regions"][0]["files"][0]
    assert f == {"name": "lombardia.map", "size": 9, "sha256": hashlib.sha256(b"lombardia").hexdigest()}
    assert c["regions"][0]["path"] == "europe/italy/lombardia"
    assert [f["name"] for f in c["regions"][0]["files"]] == ["lombardia.map", "lombardia.ovroads", "lombardia.ovtowns"]
    assert "shared" not in c
    assert c["base"].endswith("/maps-2026-12/")
    assert run(t, tag="../x") != 0, "bad tag"
    assert run(t, date="ieri") != 0, "bad date"
    (it / "veneto/veneto.ovroads").write_bytes(b"")
    assert run(t) != 0, "empty file"
    (it / "veneto/veneto.ovroads").unlink()
    assert run(t) != 0, "missing file"
    (it / "veneto/veneto.ovroads").write_bytes(b"roads")
    si = root / "europe/slovenia"
    si.mkdir()
    (si / "slovenia.map").write_bytes(b"m")
    (si / "slovenia.ovroads").write_bytes(b"r")
    (si / "slovenia.ovtowns").write_bytes(b"t")
    assert run(t) == 0
    c = json.loads((root / "catalog.json").read_text())
    assert [r["path"] for r in c["regions"]] == ["europe/italy/lombardia", "europe/italy/veneto", "europe/slovenia"]
    ch = root / "europe/switzerland/switzerland"
    ch.mkdir(parents=True)
    for k in ("map", "ovroads", "ovtowns"):
        (ch / f"switzerland.{k}").write_bytes(b"c")
    assert run(t) == 0
    c = json.loads((root / "catalog.json").read_text())
    assert c["regions"][-1]["path"] == "europe/switzerland/switzerland" and c["regions"][-1]["name"] == "Switzerland"
    (root / "europe/atlantide").mkdir()
    assert run(t) != 0, "unknown country"
    (root / "europe/atlantide").rmdir()
    (it / "altrove").mkdir()
    assert run(t) != 0, "unknown region"
    (it / "altrove").rmdir()
    act = root / "oceania/australia/australian-capital-territory-ehpxq"
    act.mkdir(parents=True)
    for k in ("map", "ovroads", "ovtowns"):
        (act / f"{act.name}.{k}").write_bytes(b"a")
    assert run(t) == 0
    last = json.loads((root / "catalog.json").read_text())["regions"][-1]
    assert last["path"] == f"oceania/australia/{act.name}" and last["name"] == "Canberra 35.5S 149.0E"
    for path, name in (("central-america/mainland/ca-panama", "Panama"), ("central-america/caribbean/carib-jamaica", "Jamaica"),
                       ("south-america/guianas/sa-guyane-hkkmf", "Guyane 4.0N 53.1W")):
        d = root / path
        d.mkdir(parents=True)
        for k in ("map", "ovroads", "ovtowns"):
            (d / f"{d.name}.{k}").write_bytes(b"c")
        assert run(t) == 0
        found = {r["path"]: r["name"] for r in json.loads((root / "catalog.json").read_text())["regions"]}
        assert found.get(path) == name

# every continent folder of the catalog has a name on the device, or it is shown untranslated
continents = re.findall(r'"([a-z-]+)"', re.search(r"for continent in \((.*?)\)", TOOL.read_text(encoding="utf-8")).group(1))
pages = (TOOL.parents[2] / "app/main/ov_mappages.inc").read_text(encoding="utf-8")
known = re.findall(r'\{ "([a-z-]+)", "[^"]+" \}', re.search(r"known\[\]\[2\] = \{(.*?)\};", pages, re.S).group(1))
assert "oceania" in continents and not set(continents) - set(known), set(continents) - set(known)
assert {"mainland", "caribbean"} <= set(known), "the folders of central-america need a name on the device"

# release.py: the checks before a release goes public, and the index of the countries
REL = TOOL.parent / "release.py"


def rel(*args):
    return subprocess.run([sys.executable, "-B", "-I", REL, *map(str, args)], capture_output=True).returncode


with tempfile.TemporaryDirectory() as t:
    root = pathlib.Path(t) / "out"
    d = root / "europe/italy/molise"
    d.mkdir(parents=True)

    def write(map_size=2_000_000, towns=b"OVTN" + bytes(10_000), roads=b"OVRD\x01\x00".ljust(300_000, b"r")):
        (d / "molise.map").write_bytes(b"mapsforge binary OSM".ljust(map_size, b"x"))
        (d / "molise.ovroads").write_bytes(roads)
        (d / "molise.ovtowns").write_bytes(towns)
        assert run(root) == 0

    write()
    assert rel("check", root) == 0
    before = pathlib.Path(t) / "before.json"
    before.write_bytes((root / "catalog.json").read_bytes())
    assert rel("check", root, before) == 0
    write(map_size=700_000)
    assert rel("check", root) == 0
    assert rel("check", root, before) != 0, "map shrank to a third"
    write(map_size=300_000)
    assert rel("check", root) != 0, "map too small even for a first release"
    write(roads=b"x" * 300_000)
    assert rel("check", root) != 0, "not a roads file"
    write(towns=b"nope" + bytes(100))
    assert rel("check", root) != 0, "not a town file"
    write(towns=b"OVTN" + bytes(3 << 20))
    assert rel("check", root) == 0, "a large town file is fine: the firmware reads only the towns nearby"
    write()
    (d / "molise.map").write_bytes(b"y" * 1000)
    assert rel("check", root) != 0, "file differs from the catalog"
    out = pathlib.Path(t) / "few-towns"   # areas with almost no municipal boundaries: a tiny town file is right there, and only there
    d = out / "central-america/caribbean/carib-jamaica"
    d.mkdir(parents=True)
    (d / "carib-jamaica.map").write_bytes(b"mapsforge binary OSM".ljust(2_000_000, b"x"))
    (d / "carib-jamaica.ovroads").write_bytes(b"OVRD\x01\x00".ljust(300_000, b"r"))
    (d / "carib-jamaica.ovtowns").write_bytes(b"OVTN" + bytes(100))
    assert run(out) == 0 and rel("check", out) == 0
    (d / "carib-jamaica.ovroads").write_bytes(b"OVRD\x01\x00")
    assert run(out) == 0 and rel("check", out) != 0, "a tiny roads file is still a broken build"
    d = root / "europe/italy/molise"
    write(towns=b"OVTN" + bytes(100))
    assert rel("check", root) != 0, "few towns elsewhere is a broken build"
    index = pathlib.Path(t) / "index.json"
    assert rel("index", index, "europe/italy", "europe-italy-1", "2026-12-16") == 0
    assert rel("index", index, "europe/france", "europe-france-1", "2026-12-17") == 0
    assert rel("index", index, "europe/italy", "europe-italy-2", "2027-03-16") == 0
    i = json.loads(index.read_text())["countries"]
    assert [c["path"] for c in i] == ["europe/france", "europe/italy"]
    assert i[1]["date"] == "2027-03-16" and i[1]["catalog"].endswith("/europe-italy-2/catalog.json")
    assert rel("index", index, "../x", "t", "2026-12-16") != 0, "bad path"
    limit = [int(re.search(p, (TOOL.parents[2] / f).read_text(encoding="utf-8"), re.M).group(1)) for f, p in (
        ("app/main/ov_mapdl.h", r"^#define OV_MAPDL_COUNTRIES (\d+)"), ("tools/maps/release.py", r"^MAX_COUNTRIES = (\d+)"))]
    assert limit[0] == limit[1], "the firmware and release.py hold the same number of countries"
    full = json.dumps({"version": 1, "countries": [{"path": f"africa/c{n}", "date": "2026-12-16", "catalog": "u"} for n in range(limit[0])]})
    index.write_text(full)
    assert rel("index", index, "europe/italy", "europe-italy-1", "2026-12-16") != 0, "one country more than the firmware holds"
    assert index.read_text() == full
    assert rel("index", index, "africa/c0", "africa-c0-2", "2027-03-16") == 0, "a country already there can be updated"
print("PASS: map catalog")
