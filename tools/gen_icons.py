#!/usr/bin/env python3
"""Renders the interface icons (SVG files in assets/ui-icons/) to 8-bit alpha masks and writes
app/main/ov_icons.c and ov_icons.h. Needs Inkscape and Pillow on the PC; the firmware needs neither.
The masks live in flash (no RAM) and are tinted at run time with the image recolor style.
SPDX-License-Identifier: GPL-3.0-or-later

    python3 tools/gen_icons.py
"""
import os
import subprocess
import tempfile

from PIL import Image

# Interface icons are SVG files in assets/ui-icons/ (two-tone, currentColor); name -> file. Only the alpha is kept.
UI_FILES = {
    "gps": "satellite", "sens": "broadcast", "bt": "bluetooth", "wifi": "wifi-high", "wifi_low": "wifi-low", "wifi_mid": "wifi-medium", "wifi_off": "wifi-off", "back": "chevron-left", "chev": "chevron-right",
    "phone": "device-phone", "phone_wifi": "device-phone-wifi", "play": "play", "pause": "pause", "stop": "square", "trash": "trash", "route": "route",
    "routeoff": "route-off", "goal": "target", "clock": "history", "lock": "lock", "unlock": "unlock", "map": "map",
    "flag": "flag-triangle-end", "heart": "heart", "speaker": "volume-high", "mute": "volume-off", "mount": "mountain", "globe": "globe",
    "sun": "sun", "brightness": "brightness", "moon": "moon", "themeauto": "dark-mode", "power": "power", "user": "user",
    "nav": "navigation", "usb": "usb-port", "refresh": "refresh", "batt": "battery", "keys": "field-button", "gear": "settings", "bike": "bicycle", "bell": "bell-notification",
    "arrow_fill": "arrow-fill", "arrow_stroke": "arrow-stroke", "arrow_halo": "arrow-halo",
    "plus": "plus", "minus": "minus", "bolt": "bolt", "bolt_halo": "bolt-halo", "backspace": "backspace",
    "pin": "pin", "pinoff": "pin-off", "check": "check", "info": "info", "warn": "warning-triangle", "sdcard": "sd-card", "undo": "undo",
    "edit": "edit", "resize": "resize", "move": "move",
    "bottle": "bottle", "cookie": "cookie", "note": "sticky-note",
}
# Arrows of the turns (app/main/ov_nav.c), drawn to the right; the firmware mirrors and shrinks them. One size, thick lines
# to be read while riding, each drawing in the middle of its square.
TURNS = ("0", "45", "90", "135", "180")
TURN_SIZE = 72
TURN_STROKE = 'stroke-width="3"'
# Bike icons are the owner's own SVGs (assets/bike-icons/, filled shapes in currentColor); name -> file
BIKE_FILES = {"road": "strada", "gravel": "gravel", "mtb": "mtb", "trek": "cicloturismo"}
# (name, pixel size): one mask per use
ICONS = [("usb", 48), ("refresh", 22), ("nav", 14), ("pause", 48), ("gps", 14), ("chev", 17), ("back", 22), ("phone", 22), ("play", 22), ("trash", 22), ("stop", 22), ("sens", 17), ("route", 17), ("routeoff", 17), ("keys", 17), ("road", 17), ("mtb", 17), ("trek", 17),
         ("road", 96), ("gravel", 96), ("mtb", 96), ("trek", 96),
         ("goal", 17), ("clock", 17), ("gear", 17), ("road", 30), ("gravel", 30), ("mtb", 30),
         ("trek", 30), ("lock", 17), ("unlock", 30),
         ("pause", 17), ("map", 17), ("map", 30), ("gps", 22), ("bike", 17), ("gravel", 17), ("flag", 17), ("bt", 17), ("wifi", 17), ("phone_wifi", 17), ("heart", 17), ("speaker", 17), ("speaker", 22), ("mute", 22), ("mount", 17), ("globe", 17), ("brightness", 17), ("brightness", 22), ("sun", 22), ("moon", 22), ("themeauto", 22), ("lock", 22), ("wifi", 22), ("power", 22), ("power", 17), ("user", 17), ("batt", 17), ("bell", 17),
         ("trash", 32), ("undo", 32), ("check", 32), ("warn", 32), ("info", 32), ("sdcard", 32), ("flag", 32), ("warn", 22),
         ("plus", 22), ("minus", 22), ("bolt", 14), ("bolt_halo", 14), ("backspace", 22), ("check", 17), ("pin", 22), ("pinoff", 22), ("route", 22), ("sens", 22), ("edit", 22), ("resize", 22), ("move", 22),
         ("bottle", 48), ("cookie", 48), ("note", 17),
         ("arrow_fill", 30), ("arrow_stroke", 30), ("arrow_halo", 30),
         ("poi_water", 18), ("poi_bar", 18), ("poi_bike", 18), ("poi_wc", 18), ("poi_shop", 18), ("poi_bed", 18), ("poi_pharm", 18), ("poi_restaurant", 18), ("poi_train", 18)]

# Status bar: groups of icons that share one crop (the Wi-Fi states must not move the icons next to them) and the height
# in pixels. Cut to the drawing, so that the gaps of the bar are the real ones; thicker lines than at the larger sizes.
BAR = [(("gps",), 12), (("sens",), 10), (("bt",), 12), (("lock",), 12), (("wifi", "wifi_low", "wifi_mid", "wifi_off"), 12)]
BAR_STROKE = 'stroke-width="2"'


def svg_source(name, size):
    if name.startswith("poi_"):
        here = os.path.dirname(os.path.abspath(__file__))
        with open(os.path.join(here, "..", "assets", "poi-icons", name[4:] + ".svg")) as f:
            t = f.read()
        return t.replace('width="1em" height="1em"', 'width="%d" height="%d"' % (size, size), 1)
    if name in BIKE_FILES:
        here = os.path.dirname(os.path.abspath(__file__))
        with open(os.path.join(here, "..", "assets", "bike-icons", BIKE_FILES[name] + ".svg")) as f:
            t = f.read().replace("currentColor", "#fff")
        return t.replace("<svg ", '<svg width="%d" height="%d" ' % (size, size), 1)
    here = os.path.dirname(os.path.abspath(__file__))
    with open(os.path.join(here, "..", "assets", "ui-icons", UI_FILES[name] + ".svg")) as f:
        t = f.read().replace("currentColor", "#fff")
    return t.replace('width="1em" height="1em"', 'width="%d" height="%d"' % (size, size), 1)


def render(name, size):
    svg = svg_source(name, size)
    with tempfile.TemporaryDirectory() as d:
        src, dst = os.path.join(d, "i.svg"), os.path.join(d, "i.png")
        with open(src, "w") as f:
            f.write(svg)
        subprocess.run(["inkscape", src, "-o", dst, "-w", str(size * 4), "-h", str(size * 4)], check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        big = Image.open(dst).convert("RGBA").split()[3]
    return big.resize((size, size), Image.LANCZOS).tobytes()


def render_bar(names, height):
    big = []
    for name in names:
        svg = svg_source(name, 24).replace('stroke-width="1.5"', BAR_STROKE)
        with tempfile.TemporaryDirectory() as d:
            src, dst = os.path.join(d, "i.svg"), os.path.join(d, "i.png")
            with open(src, "w") as f:
                f.write(svg)
            subprocess.run(["inkscape", src, "-o", dst, "-w", "384", "-h", "384"], check=True,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            big.append(Image.open(dst).convert("RGBA").split()[3])
    boxes = [b.getbbox() for b in big]
    box = (min(b[0] for b in boxes), min(b[1] for b in boxes), max(b[2] for b in boxes), max(b[3] for b in boxes))
    width = round((box[2] - box[0]) * height / (box[3] - box[1]))
    return [("ov_icon_%s_bar" % n, width, height, b.crop(box).resize((width, height), Image.LANCZOS).tobytes())
            for n, b in zip(names, big)]


def render_turn(name):
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "ui-icons", "turn-" + name + ".svg")) as f:
        svg = f.read().replace("currentColor", "#fff")
    if svg.count('stroke-width="1.5"') != 1:
        raise SystemExit("turn-%s.svg: one stroke-width=\"1.5\" expected" % name)
    with tempfile.TemporaryDirectory() as d:
        src, dst = os.path.join(d, "i.svg"), os.path.join(d, "i.png")
        with open(src, "w") as f:
            f.write(svg.replace('stroke-width="1.5"', TURN_STROKE))
        side = TURN_SIZE * 8
        subprocess.run(["inkscape", src, "-o", dst, "-w", str(side), "-h", str(side)], check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        big = Image.open(dst).convert("RGBA").split()[3]
    box = big.getbbox()
    mid = Image.new("L", big.size)
    mid.paste(big.crop(box), ((side - box[2] + box[0]) // 2, (side - box[3] + box[1]) // 2))
    return mid.resize((TURN_SIZE, TURN_SIZE), Image.LANCZOS).tobytes()


# Boot logo; (width, height) of tools/logo.svg (tracked) on screen
LOGO = (170, 66)
# Christmas boot screen: (mask, tracked file in tools/, width, height); the three hat masks lie on each other
XMAS = [("xmas_hat_halo", "xmas-hat-halo", 50, 38), ("xmas_hat_red", "xmas-hat-red", 50, 38), ("xmas_hat_white", "xmas-hat-white", 50, 38)]
XMAS += [("xmas_flake_%d" % s, "xmas-flake", s, s) for s in (14, 17, 22, 30)]


def render_tracked(name, w, h):
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)), name + ".svg")
    with tempfile.TemporaryDirectory() as d:
        dst = os.path.join(d, "i.png")
        subprocess.run(["inkscape", src, "-o", dst, "-w", str(w * 4), "-h", str(h * 4)], check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        big = Image.open(dst).convert("RGBA").split()[3]
    return big.resize((w, h), Image.LANCZOS).tobytes()


def main():
    here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "app", "main")
    c = ['/* Generated by tools/gen_icons.py: do not edit. SPDX-License-Identifier: GPL-3.0-or-later */',
         '#include "ov_icons.h"', ""]
    h = ['/* Generated by tools/gen_icons.py: do not edit. SPDX-License-Identifier: GPL-3.0-or-later\n'
         ' * Own icons as 8-bit alpha masks in flash. Tint with lv_obj_set_style_image_recolor(). */',
         "#pragma once", '#include "lvgl.h"', ""]
    masks = [("ov_icon_%s_%d" % (n, s), s, s, render(n, s)) for n, s in ICONS]
    for names, height in BAR:
        masks += render_bar(names, height)
    masks += [("ov_icon_turn_%s_%d" % (n, TURN_SIZE), TURN_SIZE, TURN_SIZE, render_turn(n)) for n in TURNS]
    masks.append(("ov_icon_logo",) + LOGO + (render_tracked("logo", *LOGO),))
    masks += [("ov_icon_" + n, w, ht, render_tracked(f, w, ht)) for n, f, w, ht in XMAS]
    for sym, w, ht, data in masks:
        rows = ",\n".join("    " + ",".join("0x%02x" % b for b in data[i:i + 16]) for i in range(0, len(data), 16))
        c.append("static const uint8_t %s_px[%d] = {\n%s\n};" % (sym, len(data), rows))
        c.append("const lv_image_dsc_t %s = {\n    .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, "
                 ".w = %d, .h = %d, .stride = %d},\n    .data_size = %d,\n    .data = %s_px,\n};\n"
                 % (sym, w, ht, w, len(data), sym))
        h.append("extern const lv_image_dsc_t %s;" % sym)
    with open(os.path.join(here, "ov_icons.c"), "w") as f:
        f.write("\n".join(c))
    with open(os.path.join(here, "ov_icons.h"), "w") as f:
        f.write("\n".join(h) + "\n")


if __name__ == "__main__":
    main()
