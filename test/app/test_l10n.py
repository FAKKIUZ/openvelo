"""openvelo: l10n_it.inc and l10n_ru.inc: keys, fields, empty or unprintable texts. SPDX-License-Identifier: GPL-3.0-or-later"""
import pathlib, re

MAIN = pathlib.Path(__file__).parents[2] / "app/main"
S = r'"((?:[^"\\]|\\.)*)"'
FIELD = re.compile(r"%[-+0-9.]*(?:l|ll|z)?[diucsfx%]")
RU_ONLY = {"mi", "mph", "ft", "ft/h"}   # imperial units: Italian keeps the English text
NOT_FORMAT = {"%LTHR"}                  # field label, not a printf format
CZECH = re.search(r'^EXTRA = .* in "(.*)"\]', (MAIN.parents[1] / "tools/gen_latin_font.py").read_text(encoding="utf-8"), re.M).group(1)
NO_GLYPH = ("\u2013", "\u2265")   # en dash, >=: not in the font; other characters are not checked


def load(name):
    text = (MAIN / name).read_text(encoding="utf-8")
    rows = re.findall(rf"^T\({S}, {S}\)$", text, re.M)
    declared = sum(1 for line in text.splitlines() if line.startswith("T("))
    assert len(rows) == declared, f"{name}: a row does not parse"
    keys = [k for k, _ in rows]
    assert len(keys) == len(set(keys)), f"{name}: key twice"
    for k, v in rows:
        assert v.strip(), f"{name}: empty translation of {k!r}"
        assert not any(c in v for c in NO_GLYPH), f"{name}: no glyph in {v!r}"
        if k not in NOT_FORMAT:
            assert FIELD.findall(k) == FIELD.findall(v), f"{name}: fields of {k!r}"
    return dict(rows)


enum = re.search(r"typedef enum \{(.*?)\} language_t", (MAIN / "l10n.h").read_text()).group(1)
codes = [n.lower() for n in re.findall(r"LANG_(\w+)", enum) if n not in ("EN", "COUNT")]
tables = {c: load(f"l10n_{c}.inc") for c in codes}
it = tables["it"]
for code, t in tables.items():
    extra = RU_ONLY if code == "ru" else set()
    assert set(it) - set(t) == set(), f"missing in {code}: {sorted(set(it) - set(t))}"
    assert set(t) - set(it) == extra, f"{code} only: {sorted(set(t) - set(it))}"
    if code != "ru":   # Latin-1 is all the fonts have, and the Czech letters
        for v in t.values():
            plain = re.sub(rb"\\x([0-9A-Fa-f]{2})", lambda m: bytes([int(m[1], 16)]), v.encode()).decode()
            assert all(ord(c) <= 0xFF or (code == "cs" and c in CZECH) for c in plain), f"{code}: no glyph in {v!r}"

# the Czech letters of the generator are those of the fonts and of ov_czech.h, which cleans notifications and names
czech = [ord(c) for c in CZECH]
assert czech and czech == sorted(set(czech)), "EXTRA: not ascending"
body = re.search(r"static inline bool ov_czech\(.*?\{ (.*?) \};", (MAIN / "ov_czech.h").read_text(encoding="utf-8"), re.S).group(1)
assert [int(x, 16) for x in re.findall(r"0x\w+", body)] == czech, "ov_czech.h: not the Czech letters of the fonts"
fonts = sorted(MAIN.glob("font_latin_*.c"))
assert fonts, "no fonts"
for f in fonts:
    src = f.read_text(encoding="utf-8")
    offsets = re.search(r"unicode_list_1\[\] = \{(.*?)\}", src, re.S).group(1)
    start = int(re.findall(r"\.range_start = (\d+)", src)[1])
    assert [start + int(x, 16) for x in re.findall(r"0x\w+", offsets)] == czech, f"{f.name}: run tools/gen_latin_font.py"

# the C tables: a language missing in the middle would compile and leave an empty entry
l10n_c = (MAIN / "l10n.c").read_text(encoding="utf-8")
for code in codes:
    assert f'#include "l10n_{code}.inc"' in l10n_c, f"l10n.c does not include l10n_{code}.inc"
every = [c.upper() for c in codes] + ["EN"]
for file, table, need in (("l10n.c", "k_table", [c.upper() for c in codes]), ("l10n.c", "k_name", every),
                          ("fields.c", "k_agg_after", every), ("fields.c", "k_dir", every)):
    body = re.search(rf"\b{table}\[[^=]*=\s*\{{(.*?)\}};", (MAIN / file).read_text(encoding="utf-8"), re.S).group(1)
    missing = [c for c in need if f"[LANG_{c}]" not in body]
    assert not missing, f"{file} {table}: no entry for {missing}"
print("PASS: " + ", ".join(f"{len(t)} {c.upper()}" for c, t in tables.items()))
