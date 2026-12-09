#!/usr/bin/env python3
"""Browser 2.0's glyphs (DS §70.3): first-party line icons, A8 masks.

    gen_browser_glyphs.py [--check] [--svg]

Each glyph is drawn here, in the DOORS glyph line language
(docs/design/doors-glyphs/README.md): a 48-unit canvas with the package's
viewBox "0 -6 48 48", round caps and joins. The stroke is 3 units - 2 px at
the 32 px they are drawn at - where the package's own is 2: these sit in a
toolbar and are pressed, they do not label a row (DS §46.7 makes the same
choice for the launcher's glyphs).

Writes apps/browser/browser_glyphs.c and .h (A8, 32 x 32, colourless: a role
style's image_recolor draws them), and with --svg the sources as SVG files
in docs/design/browser/glyphs/ for anyone who wants to look at or edit one.
--check writes nothing and fails when the committed files differ.

No dependency beyond tools/design/svgraster.py: pure Python.

Copyright (c) 2026 PocketOS authors.
SPDX-License-Identifier: Apache-2.0
"""
import os
import sys
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import svgraster as sr  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
OUT_C = "apps/browser/browser_glyphs.c"
OUT_H = "apps/browser/browser_glyphs.h"
SVG_DIR = "docs/design/browser/glyphs"
PX = 32
STROKE = 3.0


def star(cx, cy, r_out, r_in):
    import math
    pts = []
    for i in range(10):
        a = -math.pi / 2 + i * math.pi / 5
        r = r_out if i % 2 == 0 else r_in
        pts.append("%.2f %.2f" % (cx + r * math.cos(a), cy + r * math.sin(a)))
    return "M" + " L".join(pts) + " Z"


STAR = star(24, 18.5, 15, 6.4)

# name: [(kind, data, filled)], kind "path" d | "circle" (cx, cy, r) | "rect" (x, y, w, h, rx)
GLYPHS = {
    # Arrows, not chevrons: the shell's own way back is a chevron, in the corner
    # beside these, and leaves the app; these go through a tab's pages.
    "back": [("path", "M38 18 H10 M21 7 L10 18 L21 29", False)],
    "forward": [("path", "M10 18 H38 M27 7 L38 18 L27 29", False)],
    "reload": [("path", "M36.5 14 A13 13 0 1 0 37 20", False), ("path", "M37 4 V14 H27", False)],
    "close": [("path", "M13 7 L35 29 M35 7 L13 29", False)],
    "search": [("circle", (21, 15, 10.5), False), ("path", "M29 23 L38 32", False)],
    "lock": [("rect", (12, 15, 24, 18, 4), False), ("path", "M17 15 V11 A7 7 0 0 1 31 11 V15", False),
             ("circle", (24, 24, 2.4), True)],
    "warning": [("path", "M24 4 L40 32 H8 Z", False), ("path", "M24 14 V22", False),
                ("circle", (24, 27, 1.9), True)],
    "globe": [("circle", (24, 18, 14), False), ("path", "M10 18 H38", False),
              ("path", "M24 4 C16 9 16 27 24 32 C32 27 32 9 24 4", False)],
    "star": [("path", STAR, False)],
    "star_on": [("path", STAR, True), ("path", STAR, False)],
    "tabs": [("rect", (9, 3, 30, 30, 6), False)],
    "menu": [("circle", (24, 6.5, 2.8), True), ("circle", (24, 18, 2.8), True), ("circle", (24, 29.5, 2.8), True)],
    "plus": [("path", "M24 5 V31 M11 18 H37", False)],
    "bookmarks": [("path", "M14 4 H34 V32 L24 24 L14 32 Z", False)],
    "history": [("circle", (24, 18, 14), False), ("path", "M24 9 V18 L30 23", False)],
    "text": [("path", "M11 31 L24 4 L37 31 M16.5 21 H31.5", False)],
    "image": [("rect", (8, 5, 32, 26, 4), False), ("path", "M9 27 L19 17 L27 25 L31 21 L39 28", False),
              ("circle", (30, 12.5, 2.6), True)],
    "fullscreen": [("path", "M10 13 V4 H19 M29 4 H38 V13 M38 23 V32 H29 M19 32 H10 V23", False)],
    "fullscreen_exit": [("path", "M19 4 V13 H10 M38 13 H29 V4 M29 32 V23 H38 M10 23 H19 V32", False)],
    "private": [("path", "M6 13 C11 9 18 10 22 15 H26 C30 10 37 9 42 13 C42 23 34 28 29 22 L27 19 H21 "
                         "L19 22 C14 28 6 23 6 13 Z", False)],
    "copy": [("rect", (17, 10, 20, 23, 4), False), ("path", "M11 26 V7 A4 4 0 0 1 15 3 H30", False)],
    "up": [("path", "M10 25 L24 11 L38 25", False)],
    "down": [("path", "M10 11 L24 25 L38 11", False)],
    "trash": [("path", "M9 9 H39 M19 9 V4 H29 V9 M13 9 L15 32 H33 L35 9 M21 15 V26 M27 15 V26", False)],
    "edit": [("path", "M10 32 L12 23 L30 5 L37 12 L19 30 Z M26 9 L33 16", False)],
    "check": [("path", "M9 19 L19 29 L39 7", False)],
    "home": [("path", "M7 18 L24 3 L41 18 M12 14 V32 H36 V14", False)],
    "info": [("circle", (24, 18, 14), False), ("path", "M24 16 V26", False), ("circle", (24, 10.5, 1.9), True)],
    "alert": [("circle", (24, 18, 14), False), ("path", "M24 9 V20", False), ("circle", (24, 26, 1.9), True)],
    "link": [("path", "M19 23 L29 13", False), ("path", "M22 11 L25 8 A7.5 7.5 0 0 1 36 19 L33 22", False),
             ("path", "M26 25 L23 28 A7.5 7.5 0 0 1 12 17 L15 14", False)],
    "offline": [("path", "M8 12 C17 3 31 3 40 12", False), ("path", "M14 19 C20 13 28 13 34 19", False),
                ("circle", (24, 27, 2.6), True), ("path", "M8 32 L40 2", False)],
    "sleep": [("path", "M33 23 A13 13 0 1 1 19 5 A10 10 0 0 0 33 23 Z", False)],
}


def subpaths(kind, data):
    if kind == "path":
        return sr.parse_path(data)
    if kind == "circle":
        return sr.ellipse_path(data[0], data[1], data[2], data[2])
    return sr.rect_path(*data)


def alpha(name):
    k = PX / 48.0
    c = sr.Canvas(PX, PX)
    white = sr.solid((255, 255, 255))
    for kind, data, filled in GLYPHS[name]:
        sp = sr.transform(subpaths(kind, data), k, 0.0, 6.0 * k)
        if filled:
            c.fill(sp, white)
        else:
            c.stroke(sp, STROKE * k, white)
    return bytes(int(p[3] * 255 + 0.5) for p in c.px)


def svg(name):
    out = ['<svg xmlns="http://www.w3.org/2000/svg" width="48" height="48" viewBox="0 -6 48 48">',
           '<g fill="none" stroke="#eeeae2" stroke-width="%g" stroke-linecap="round" stroke-linejoin="round">'
           % STROKE]
    for kind, data, filled in GLYPHS[name]:
        paint = ' fill="#eeeae2" stroke="none"' if filled else ""
        if kind == "path":
            out.append('<path d="%s"%s/>' % (data, paint))
        elif kind == "circle":
            out.append('<circle cx="%g" cy="%g" r="%g"%s/>' % (data + (paint,)))
        else:
            out.append('<rect x="%g" y="%g" width="%g" height="%g" rx="%g"%s/>' % (data + (paint,)))
    out.append("</g></svg>")
    return ("".join(out) + "\n").encode()


def build():
    c = ["/* Generated by tools/design/gen_browser_glyphs.py. Do not edit; regenerate.",
         " *",
         " * Browser 2.0's glyphs (DS §70.3) as LVGL A8 masks, %d x %d. Colourless: a" % (PX, PX),
         " * role style's image_recolor draws them. First-party, drawn in the DOORS",
         " * glyph line language; the shapes are the table in the generator.",
         " *",
         " * Copyright (c) 2026 PocketOS authors.",
         " * SPDX-License-Identifier: Apache-2.0",
         " */",
         '#include "browser_glyphs.h"']
    h = ["/* Generated by tools/design/gen_browser_glyphs.py. Do not edit; regenerate. */",
         "#ifndef BROWSER_GLYPHS_H", "#define BROWSER_GLYPHS_H", "", '#include "lvgl.h"', "",
         "/* Browser 2.0's glyphs, A8 %d x %d (browser_glyphs.c). */" % (PX, PX)]
    for name in GLYPHS:
        a = alpha(name)
        sym = "browser_glyph_" + name
        c += ["", "static const uint8_t %s_map[] LV_ATTRIBUTE_MEM_ALIGN = {" % sym]
        for y in range(PX):
            c.append("    " + ",".join("0x%02x" % v for v in a[y * PX:(y + 1) * PX]) + ",")
        c += ["};", "", "const lv_image_dsc_t %s = {" % sym,
              "    .header.magic = LV_IMAGE_HEADER_MAGIC,",
              "    .header.cf = LV_COLOR_FORMAT_A8,",
              "    .header.flags = 0,",
              "    .header.w = %d," % PX, "    .header.h = %d," % PX, "    .header.stride = %d," % PX,
              "    .data_size = sizeof(%s_map)," % sym, "    .data = %s_map," % sym, "};"]
        h.append("extern const lv_image_dsc_t %s;" % sym)
    h += ["", "#endif", ""]
    files = {OUT_C: ("\n".join(c) + "\n").encode(), OUT_H: "\n".join(h).encode()}
    return files


def main():
    files = build()
    if "--svg" in sys.argv or "--check" in sys.argv:
        for name in GLYPHS:
            files["%s/%s.svg" % (SVG_DIR, name)] = svg(name)
    if "--check" in sys.argv:
        bad = [p for p, data in files.items() if not (ROOT / p).is_file() or (ROOT / p).read_bytes() != data]
        for p in bad:
            print("differs: %s" % p)
        print("browser glyphs: %d glyphs, %s" % (len(GLYPHS), "STALE" if bad else "up to date"))
        return 1 if bad else 0
    for p, data in files.items():
        (ROOT / p).parent.mkdir(parents=True, exist_ok=True)
        (ROOT / p).write_bytes(data)
    print("browser glyphs: %d glyphs written" % len(GLYPHS))
    return 0


if __name__ == "__main__":
    sys.exit(main())
