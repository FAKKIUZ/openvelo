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


FIELD = re.compile(r"%[-+0-9.]*(?:l|ll|z)?[diucsfx%]")
keys = [r[0] for r in rows]
assert len(keys) == len(set(keys)), "key twice"
for row in rows:
    for lang, v in zip(LANGS, row[1:]):
        assert FIELD.findall(row[0]) == FIELD.findall(v), f"{lang}: fields of {row[0]!r}"
        if lang != "RU":   # Latin-1 is all the fonts have
            assert all(ord(c) <= 0xFF for c in unescape(v)), f"{lang}: no glyph in {v!r}"
print(f"PASS: {len(rows)} translations, {len(LANGS)} languages")
