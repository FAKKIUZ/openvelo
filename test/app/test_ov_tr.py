"""openvelo: every translation keeps the printf fields of its Italian key. SPDX-License-Identifier: GPL-3.0-or-later"""
import pathlib, re, sys

MAIN = pathlib.Path(__file__).parents[2] / "app/main"
enum = re.search(r"typedef enum \{(.*?)\} language_t", (MAIN / "l10n.h").read_text()).group(1)
LANGS = [n for n in re.findall(r"LANG_(\w+)", enum) if n not in ("IT", "COUNT")]   # columns after the Italian key
text = (MAIN / "ov_tr.inc").read_text(encoding="utf-8")
S = r'"((?:[^"\\]|\\.)*)"'
ROW = re.compile(rf"T\({S}(?:, {S}){{{len(LANGS)}}}\)")   # the whole line: "b" "c" would be one string in C
rows = []
for line in text.splitlines():
    if line.startswith("T("):
        assert ROW.fullmatch(line), f"a row does not parse: {line}"
        rows.append(re.findall(S, line))


def unescape(v):   # \xNN are UTF-8 bytes
    return re.sub(rb"\\x([0-9A-Fa-f]{2})", lambda m: bytes([int(m[1], 16)]), v.encode()).decode()


CZECH = re.search(r'^EXTRA = .* in "(.*)"\]', (MAIN.parents[1] / "tools/gen_latin_font.py").read_text(encoding="utf-8"), re.M).group(1)
FIELD = re.compile(r"%[-+0-9.]*(?:l|ll|z)?[diucsfx%]")
keys = [r[0] for r in rows]
assert len(keys) == len(set(keys)), "key twice"
for row in rows:
    for lang, v in zip(LANGS, row[1:]):
        assert FIELD.findall(row[0]) == FIELD.findall(v), f"{lang}: fields of {row[0]!r}"
        if lang != "RU":   # Latin-1 is all the fonts have, and the Czech letters
            assert all(ord(c) <= 0xFF or (lang == "CS" and c in CZECH) for c in unescape(v)), f"{lang}: no glyph in {v!r}"
upload = (MAIN / "ov_upload.c").read_text(encoding="utf-8")
# first argument of refuse() after the status, every literal inside message(...) (also both sides of ?:), and ov_tr("...")
shown = re.findall(rf'refuse\(req, "[^"]*",\s*{S}', upload) + re.findall(rf"ov_tr\({S}\)", upload)
for call in re.findall(r"\bmessage\(([^;]*)\);", upload):
    shown += re.findall(S, call)
assert len(shown) > 20, "the texts of ov_upload.c were not found"
for text_it in shown:
    assert text_it in keys, f"ov_upload.c: no translation of {text_it!r}"
# names kept in tables and switch labels: a missing key shows Italian in every language
SAME = {"VO2", "Wi-Fi", "Bluetooth"}   # the same everywhere
pages, mapview = ((MAIN / f).read_text(encoding="utf-8") for f in ("ov_pages.c", "mapview.c"))
zones = re.findall(r"k_name\[(?:HR|PWR)_ZONES\] = \{(.*?)\};", pages, re.S)
layers = re.findall(r"k_layer_it\[L_COUNT\] = \{(.*?)\};", mapview, re.S)
switches = re.findall(rf"\btog_row\(\w+, {S}", pages)
assert len(zones) == 2 and len(layers) == 1 and len(switches) > 5, "the names were not found"
for text_it in re.findall(S, " ".join(zones + layers)) + switches:
    assert not text_it or text_it in SAME or text_it in keys, f"no translation of {text_it!r}"
print(f"PASS: {len(rows)} translations, {len(LANGS)} languages")
