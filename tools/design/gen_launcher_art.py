#!/usr/bin/env python3
# Copyright (c) 2026 Doors authors.
# SPDX-License-Identifier: Apache-2.0
"""Draw the launcher's door tiles (DS §69, Launcher 2.0).

    gen_launcher_art.py            draw, render and crop every tile
    gen_launcher_art.py --svg      write the sheet SVG only (no browser)
    gen_launcher_art.py --sizes    print "<name> <w> <h>" for every tile
    gen_launcher_art.py --sheet    also write the labelled contact sheet

One tile per registered app, one per folder, the empty favorite's, and a
wide "hero" tile for the four essentials. Every picture is drawn here as
vector art - nothing is traced, bought or taken from a stock set - on the
same recipe, so thirty-odd tiles read as one family:

    a room    a dark ground in the app's own colour, lit from above
    a subject one object from the app, flat shapes in three tones, lit from
              the top left, standing in the upper two thirds
    a floor   a soft pool of the subject's light under it
    a foot    the lower third fades to black: the shell writes the app's
              name there, live, in its own type

The games keep the pictures of their Games Hub posters (DS §60):
tools/design/gen_games_hub.py's art, set in the same tile.

Corners are square in the files; the shell rounds them against whatever
ground the theme gives it (ui/shell/tile.c), so one file serves every theme
and both orientations.

The whole family is one SVG sheet, rendered once by a headless
Chromium-family browser (Microsoft Edge or Chrome; MOCKUP_BROWSER overrides)
and cut at each tile's rectangle:

    docs/design/launcher/art/tile-<id>.png     168 x 220     (committed)
    docs/design/launcher/art/hero-<id>.png     258 x 220     (committed)
    docs/design/launcher/art/sheet.svg                       (committed)

tools/design/gen_doors_ui.py (standard library only) turns each PNG into
ui/assets/doors/<name>.bin, RGB565, dithered, with its MANIFEST.txt row.

The game art sets a few characters (card ranks, 21, 2048) in IBM Plex Sans
(SIL OFL 1.1), fetched from Google Fonts as gen_games_hub.py does; the sheet
carries the same marker, and a render whose fonts did not load is refused.
Nothing else here uses a typeface: digits and signs are drawn as shapes.
"""
import math
import os
import pathlib
import shutil
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_games_hub as hub  # noqa: E402
from pngstrict import read_png  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parents[2]
ART = ROOT / "docs/design/launcher/art"

TILE = (168, 220)     # ui/shell/tile.h TILE_W, TILE_H
HERO = (258, 220)     # ui/shell/tile.h TILE_HERO_W
GAP = 8               # between tiles on the sheet
COLS = 6

_defs = []
_n = [0]


def uid(p="l"):
    _n[0] += 1
    return "%s%d" % (p, _n[0])


def lin(c1, c2, kind="v", mid=None):
    """A two- or three-stop gradient; returns its paint."""
    i = uid("g")
    a = {"v": 'x1="0" y1="0" x2="0" y2="1"', "h": 'x1="0" y1="0" x2="1" y2="0"',
         "d": 'x1="0" y1="0" x2="1" y2="1"'}[kind]
    stops = [(0, c1)] + ([(.5, mid)] if mid else []) + [(1, c2)]
    _defs.append('<linearGradient id="%s" %s>%s</linearGradient>'
                 % (i, a, "".join('<stop offset="%s" stop-color="%s"/>' % s for s in stops)))
    return "url(#%s)" % i


def rad(c, o1=.5, o2=0):
    i = uid("r")
    _defs.append('<radialGradient id="%s"><stop offset="0" stop-color="%s" stop-opacity="%s"/>'
                 '<stop offset="1" stop-color="%s" stop-opacity="%s"/></radialGradient>' % (i, c, o1, c, o2))
    return "url(#%s)" % i


def R(x, y, w, h, fill, rx=0, extra=""):
    return '<rect x="%s" y="%s" width="%s" height="%s" rx="%s" fill="%s" %s/>' % (x, y, w, h, rx, fill, extra)


def C(cx, cy, r, fill, extra=""):
    return '<circle cx="%s" cy="%s" r="%s" fill="%s" %s/>' % (cx, cy, r, fill, extra)


def E(cx, cy, rx, ry, fill, extra=""):
    return '<ellipse cx="%s" cy="%s" rx="%s" ry="%s" fill="%s" %s/>' % (cx, cy, rx, ry, fill, extra)


def P(d, fill="none", stroke=None, w=0, extra=""):
    s = ' stroke="%s" stroke-width="%s" stroke-linecap="round" stroke-linejoin="round"' % (stroke, w) if stroke else ""
    return '<path d="%s" fill="%s"%s %s/>' % (d, fill, s, extra)


def polar(cx, cy, r, deg):
    a = math.radians(deg)
    return cx + r * math.sin(a), cy - r * math.cos(a)


def arc(cx, cy, r, a0, a1):
    """A circular arc from a0 to a1 degrees, clockwise from 12 o'clock."""
    x0, y0 = polar(cx, cy, r, a0)
    x1, y1 = polar(cx, cy, r, a1)
    return "M%.2f %.2f A%s %s 0 %d 1 %.2f %.2f" % (x0, y0, r, r, 1 if abs(a1 - a0) > 180 else 0, x1, y1)


# Seven-segment digits, for the displays that show one: a, b, c, d, e, f, g.
SEG = {"0": "abcdef", "1": "bc", "2": "abged", "3": "abgcd", "4": "fgbc", "5": "afgcd", "6": "afgedc",
       "7": "abc", "8": "abcdefg", "9": "abcdfg", "-": "g"}


def seg(text, x, y, h, fill, gap=None, dim=None):
    """Digits h tall from (x, y); ':' is two dots. Returns (svg, width)."""
    w = h * .52
    t = h * .13
    gap = gap if gap is not None else h * .2
    o = []
    for ch in text:
        if ch == ":":
            o.append(R(x, y + h * .28, t, t, fill) + R(x, y + h * .64, t, t, fill))
            x += t + gap
            continue
        bars = {"a": (x + t * .6, y, w - t * 1.2, t), "g": (x + t * .6, y + (h - t) / 2, w - t * 1.2, t),
                "d": (x + t * .6, y + h - t, w - t * 1.2, t), "f": (x, y + t * .6, t, h / 2 - t * .9),
                "b": (x + w - t, y + t * .6, t, h / 2 - t * .9), "e": (x, y + h / 2 + t * .3, t, h / 2 - t * .9),
                "c": (x + w - t, y + h / 2 + t * .3, t, h / 2 - t * .9)}
        for k, b in bars.items():
            if k in SEG[ch]:
                o.append(R(b[0], b[1], b[2], b[3], fill, t * .3))
            elif dim:
                o.append(R(b[0], b[1], b[2], b[3], dim, t * .3))
        x += w + gap
    return "".join(o), x - gap


# ------------------------------------------------------------------ the family
# Each entry: the room's two tones (top, foot), the colour of the light the
# subject throws, and the subject, drawn in a 200 x 200 box.

def s_terminal():
    amber, dim = "#ffb84a", "#8a6224"
    win = lin("#241a0b", "#0e0a05")
    o = [R(16, 30, 168, 136, "none", 15, 'stroke="%s" stroke-width="2" opacity=".16"' % amber),
         R(20, 34, 160, 128, win, 12, 'stroke="#8a6524" stroke-width="2.5"'),
         P("M21 60 H179", stroke="#5a4218", w=2),
         C(38, 47, 4.5, "#ff6b5a"), C(53, 47, 4.5, amber), C(68, 47, 4.5, "#6ad08a"),
         P("M40 78 L60 92 L40 106", stroke=amber, w=7.5),
         R(70, 98, 30, 9, amber, 1.5),
         R(40, 122, 90, 6, dim, 3), R(40, 138, 52, 6, "#6a4d1c", 3), R(100, 138, 44, 6, "#6a4d1c", 3)]
    return "".join(o)


def s_rift():
    ice, mid, coral = "#b8e4ff", "#5fa8d0", "#ff7a5c"
    n = {"a": (100, 34), "b": (40, 86), "c": (160, 78), "d": (66, 152), "e": (144, 148), "f": (102, 100)}
    o = []
    for p, q in ("ab", "ac", "bf", "cf", "fd", "fe", "bd", "ce", "de", "af"):
        o.append(P("M%s %s L%s %s" % (n[p] + n[q]), stroke=mid, w=3.2, extra='opacity=".9"'))
    o.append(C(102, 100, 34, "none", 'stroke="%s" stroke-width="2" opacity=".28"' % coral))
    o.append(C(102, 100, 23, "none", 'stroke="%s" stroke-width="2.5" opacity=".55"' % coral))
    for k in "abcde":
        o.append(C(n[k][0], n[k][1], 10, "#0c2433", 'stroke="%s" stroke-width="4.5"' % ice))
    o.append(C(102, 100, 13, coral) + C(98, 96, 4, "#ffd2c4", 'opacity=".9"'))
    return "".join(o)


def s_browser():
    sea = lin("#3f86ff", "#1238a6", "d")
    line = "#cfe6ff"
    o = [E(100, 100, 86, 26, "none", 'stroke="#8ec5ff" stroke-width="2" stroke-dasharray="3 8" stroke-linecap="round" '
                                      'opacity=".55" transform="rotate(-18 100 100)"'),
         C(100, 98, 58, sea),
         P("M100 40 V156 M42 98 H158", stroke=line, w=2.5, extra='opacity=".85"'),
         E(100, 98, 27, 58, "none", 'stroke="%s" stroke-width="2.5" opacity=".85"' % line),
         P("M50 70 Q100 86 150 70 M50 126 Q100 110 150 126", stroke=line, w=2.5, extra='opacity=".85"'),
         C(100, 98, 58, "none", 'stroke="#e6f3ff" stroke-width="3.5"'),
         P("M70 62 Q84 50 100 48", stroke="#ffffff", w=4, extra='opacity=".5"'),
         '<g transform="translate(128 112) scale(1.35)"><path d="M0 0 V34 L9 26 L15 40 L21.5 37 L15.5 24 H27 Z" '
         'fill="#ffffff" stroke="#0a1440" stroke-width="2.4" stroke-linejoin="round"/></g>']
    return "".join(o)


def s_settings():
    sand, steel = "#ecd29c", "#8f9aa3"
    o = []
    for i in range(13):
        a = -135 + i * 22.5
        x0, y0 = polar(100, 96, 62, a)
        x1, y1 = polar(100, 96, 72, a)
        o.append(P("M%.1f %.1f L%.1f %.1f" % (x0, y0, x1, y1), stroke=sand if a <= 46 else "#4a525a", w=4))
    o += [C(100, 96, 52, lin("#59626b", "#262b30", "d")),
          C(100, 96, 52, "none", 'stroke="#7b858e" stroke-width="2"'),
          C(100, 96, 38, lin("#2b3136", "#3c444b", "d")),
          P("M100 96 L%.1f %.1f" % polar(100, 96, 30, 45), stroke=sand, w=8),
          C(100, 96, 6, steel),
          R(40, 172, 120, 6, "#3a4147", 3), R(40, 172, 74, 6, sand, 3), C(114, 175, 10, "#fff4d8"),
          C(114, 175, 10, "none", 'stroke="#1b1f22" stroke-width="2" opacity=".5"')]
    return "".join(o)


def s_deskbuddy():
    body, dark, belly = "#b07d4c", "#7d5532", "#e2bf8c"
    o = [C(142, 50, 32, "#f6e6ae"), C(152, 42, 6, "#e3d08f"), C(132, 60, 4, "#e3d08f"), C(148, 62, 3, "#e3d08f"),
         P("M14 164 Q100 150 186 168", stroke="#3c2a1c", w=11),
         P("M150 160 Q166 150 176 138", stroke="#3c2a1c", w=6),
         P("M62 70 L66 38 L88 60 Z", dark), P("M138 70 L134 38 L112 60 Z", dark),
         E(100, 110, 48, 54, body),
         E(58, 118, 13, 34, dark, 'transform="rotate(10 58 118)"'),
         E(142, 118, 13, 34, dark, 'transform="rotate(-10 142 118)"'),
         E(100, 128, 30, 32, belly),
         P("M88 124 l5 5 l5 -5 M102 124 l5 5 l5 -5 M95 138 l5 5 l5 -5", stroke="#b98f5c", w=3),
         C(80, 90, 24, "#f7ebd0"), C(120, 90, 24, "#f7ebd0"),
         C(80, 90, 15, "#f0a53a"), C(120, 90, 15, "#f0a53a"),
         C(80, 90, 9.5, "#1c1309"), C(120, 90, 9.5, "#1c1309"),
         C(76, 86, 3.5, "#ffffff"), C(116, 86, 3.5, "#ffffff"),
         P("M93 102 H107 L100 116 Z", "#f28a2e"),
         P("M82 160 q4 -9 8 0 M110 160 q4 -9 8 0", stroke="#f28a2e", w=5)]
    return "".join(o)


def s_mp3():
    lcd, face = "#4dff88", lin("#343b37", "#171b19")
    o = [R(20, 40, 160, 122, face, 11, 'stroke="#4a544e" stroke-width="2"'),
         R(30, 50, 140, 56, "#051209", 5, 'stroke="#1f3d2a" stroke-width="1.5"')]
    hs = [16, 28, 22, 38, 30, 42, 26, 34, 18, 24, 12]
    for i, h in enumerate(hs):
        x = 38 + i * 11.4
        o.append(R(x, 100 - h, 8, h, lcd, 1, 'opacity="%.2f"' % (.95 if h > 20 else .7)))
        o.append(R(x, 100 - h - 5, 8, 2.2, "#d6ffe4", 1))
    o += [R(30, 114, 140, 5, "#0b1810", 2.5), R(30, 114, 62, 5, "#2f9a55", 2.5), R(86, 110, 13, 13, "#d5dcd7", 3)]
    for i in range(5):
        x = 30 + i * 28.5
        o.append(R(x, 130, 25, 22, lin("#48524c", "#262c29"), 4))
    g = "#c2cdc6"
    o += [P("M38 136 V146 M48 136 L41 141 L48 146 Z", g, g, 1.5),
          P("M67 135 L79 141 L67 147 Z", "#ffc04a", "#ffc04a", 1.5),
          R(96, 136, 3.4, 10, g, 1), R(103, 136, 3.4, 10, g, 1),
          R(124, 136, 10, 10, g, 1.5),
          P("M162 136 V146 M152 136 L159 141 L152 146 Z", g, g, 1.5)]
    return "".join(o)


def s_packetshark():
    fin = lin("#e3ecf2", "#6f8a9a", "d")
    o = [P("M64 140 C74 96 102 54 142 34 C132 72 138 108 154 140 Z", fin),
         P("M142 34 C132 72 138 108 154 140 H132 C124 104 128 70 142 34 Z", "#4d6878", extra='opacity=".55"'),
         P("M0 142 Q14 132 28 142 T56 142 T84 142 T112 142 T140 142 T168 142 T200 142 V200 H0 Z", lin("#0d5f82", "#052a3c")),
         P("M52 139 Q62 131 74 139 M146 139 Q158 131 170 139", stroke="#e9fbff", w=3.5, extra='opacity=".9"')]
    rows = [(154, [(12, 26), (46, 14), (68, 40), (118, 18), (144, 34)], .85),
            (167, [(24, 16), (48, 34), (92, 12), (112, 30), (152, 22)], .55),
            (180, [(10, 30), (50, 12), (70, 22), (104, 38), (150, 14)], .3)]
    for y, runs, op in rows:
        for x, w in runs:
            o.append(R(x, y, w, 4.5, "#47d7ff", 2, 'opacity="%s"' % op))
    return "".join(o)


def s_photo():
    sky = lin("#ffb86b", "#6b3a94", "v", "#ff6f61")
    o = ['<g transform="rotate(-9 100 100)">' + R(34, 46, 116, 104, "#d9d1c3", 5)
         + R(42, 54, 100, 74, "#2a2f55") + "</g>",
         '<g transform="rotate(5 100 100)">' + R(44, 44, 120, 112, "#fdf8ee", 5)
         + R(52, 52, 104, 78, sky)
         + C(128, 82, 12, "#fff3b8")
         + P("M52 130 V112 L82 84 L102 108 L120 94 L156 124 V130 Z", "#3c2356")
         + P("M52 130 V118 L72 106 L98 130 Z", "#28173c")
         + R(60, 140, 44, 5, "#cfc6b4", 2.5) + "</g>"]
    return "".join(o)


def s_radio():
    lime, mast = "#c2f78f", "#e3ecdc"
    o = []
    for r, op in ((30, 1), (50, .6), (70, .3)):
        o.append(P(arc(100, 58, r, 38, 100), stroke=lime, w=6, extra='opacity="%s"' % op))
        o.append(P(arc(100, 58, r, 260, 322), stroke=lime, w=6, extra='opacity="%s"' % op))
    o += [P("M100 62 L76 164 M100 62 L124 164", stroke=mast, w=5),
          P("M94 88 L110 104 L86 120 L116 138 L80 150", stroke=mast, w=3.5, extra='opacity=".85"'),
          P("M62 166 H138", stroke=mast, w=6),
          C(100, 58, 9, lime), C(97, 55, 3, "#f3ffe6")]
    return "".join(o)


def s_video():
    o = [R(26, 46, 148, 104, lin("#6a1f40", "#2c0c1b", "d"), 12, 'stroke="#ff9aa6" stroke-width="3"')]
    for i in range(6):
        o.append(R(38 + i * 22.4, 54, 12, 8, "#ffd9d2", 2, 'opacity=".55"'))
        o.append(R(38 + i * 22.4, 134, 12, 8, "#ffd9d2", 2, 'opacity=".55"'))
    o += [C(100, 98, 28, "#fff3e6"), P("M92 84 L116 98 L92 112 Z", "#c22b4a", "#c22b4a", 3),
          R(26, 164, 148, 5, "#5a2238", 2.5), R(26, 164, 62, 5, "#ff6b6b", 2.5), C(88, 166.5, 8, "#fff3e6")]
    return "".join(o)


def s_vision():
    lav, lime = "#c3b6ff", "#b6ff5c"
    o = [P("M22 100 Q100 34 178 100 Q100 166 22 100 Z", "#0e0a26", lav, 4.5),
         C(100, 100, 33, lin("#9d8aff", "#4530c4", "d")), C(100, 100, 14, "#0a071d"),
         C(91, 90, 6, "#ffffff", 'opacity=".9"'),
         P("M56 64 V52 H68 M132 52 H144 V64 M144 136 V148 H132 M68 148 H56 V136", stroke=lime, w=4.5),
         R(56, 34, 40, 13, lime, 2), R(61, 38.5, 18, 4, "#1c2a05", 2), R(82, 38.5, 9, 4, "#1c2a05", 2)]
    return "".join(o)


def s_wave():
    hs = [14, 30, 54, 84, 112, 84, 54, 30, 14]
    cols = ["#ff7ad9", "#f77fe0", "#e488ea", "#c994f2", "#a9a3f8", "#8fb6fb", "#7fc9fd", "#74d9fe", "#6fe3ff"]
    o = []
    for i, h in enumerate(hs):
        o.append(R(34 + i * 15.4, 98 - h / 2, 9, h, cols[i], 4.5))
    for r, op in ((84, .5), (98, .25)):
        o.append(P(arc(100, 98, r, 62, 118), stroke="#6fe3ff", w=4, extra='opacity="%s"' % op))
        o.append(P(arc(100, 98, r, 242, 298), stroke="#ff7ad9", w=4, extra='opacity="%s"' % op))
    return "".join(o)


def s_zabbix():
    red, bone = "#ff5a52", "#d8cbc7"
    o = [R(24, 42, 152, 104, "#160b0d", 10, 'stroke="%s" stroke-width="3.5"' % bone),
         R(90, 146, 20, 14, bone), R(64, 158, 72, 7, bone, 3.5),
         C(42, 60, 5, "#6fe08a"), C(58, 60, 5, "#6fe08a"), C(74, 60, 5, "#ffc04a"),
         R(120, 56, 42, 8, "#3a2226", 4),
         P("M38 104 H70 L82 78 L98 130 L111 90 L119 104 H162", stroke=red, w=5.5),
         P("M38 126 H60 M128 126 H162", stroke="#4a2a2e", w=4)]
    return "".join(o)


def s_clock():
    sand, ink = "#f0d9a0", "#1a2040"
    o = [C(56, 44, 17, sand), C(144, 44, 17, sand), R(96, 26, 8, 14, sand, 3),
         P("M62 150 L50 168 M138 150 L150 168", stroke=sand, w=8),
         C(100, 100, 62, sand), C(100, 100, 53, lin("#fbf6ea", "#ddd3bd", "d"))]
    for i in range(12):
        x0, y0 = polar(100, 100, 41 if i % 3 == 0 else 44, i * 30)
        x1, y1 = polar(100, 100, 48, i * 30)
        o.append(P("M%.1f %.1f L%.1f %.1f" % (x0, y0, x1, y1), stroke=ink, w=4 if i % 3 == 0 else 2.2,
                   extra='opacity="%s"' % (1 if i % 3 == 0 else .55)))
    o += [P("M100 100 L%.1f %.1f" % polar(100, 100, 26, -60), stroke=ink, w=7),
          P("M100 100 L%.1f %.1f" % polar(100, 100, 38, 48), stroke=ink, w=5),
          P("M%.1f %.1f L%.1f %.1f" % (polar(100, 100, 10, 0) + polar(100, 100, 42, 180)), stroke="#e2574c", w=2.4),
          C(100, 100, 5.5, "#e2574c")]
    return "".join(o)


def s_calendar():
    red = "#e2574c"
    o = [R(32, 40, 136, 126, "#fbf6ea", 11),
         P("M32 76 V51 Q32 40 43 40 H157 Q168 40 168 51 V76 Z", red),
         R(60, 28, 9, 26, "#e9e2d2", 4.5, 'stroke="#8a2f28" stroke-width="1.5"'),
         R(131, 28, 9, 26, "#e9e2d2", 4.5, 'stroke="#8a2f28" stroke-width="1.5"')]
    for j in range(4):
        for i in range(5):
            x, y = 54 + i * 23, 92 + j * 19
            if (i, j) == (3, 1):
                o.append(C(x, y, 10.5, red))
            elif j == 3 and i > 2:
                continue
            else:
                o.append(R(x - 6, y - 6, 12, 12, "#cfc5ae" if i < 4 else "#e6b9b3", 3))
    return "".join(o)


def s_calculator():
    sand = "#ecd29c"
    o = [R(40, 22, 120, 156, lin("#39444a", "#1b2125"), 14, 'stroke="#55626a" stroke-width="2"'),
         R(52, 34, 96, 34, "#0b1113", 6)]
    d, w = seg("42", 0, 0, 22, sand)
    o.append('<g transform="translate(%.1f 40)">%s</g>' % (142 - w, d))
    for r in range(4):
        for c in range(4):
            x, y = 52 + c * 25, 78 + r * 23.5
            op = c == 3
            fill = sand if (op and r == 3) else "#7d6c48" if op else "#4a565c"
            o.append(R(x, y, 21, 19, fill, 5))
    ink = "#1b1508"
    o += [P("M128.5 87.5 H137.5", stroke="#fff4d8", w=2.6), P("M128.5 111 H137.5 M133 106.5 V115.5", stroke="#fff4d8", w=2.6),
          P("M129.5 130.5 L136.5 137.5 M136.5 130.5 L129.5 137.5", stroke="#fff4d8", w=2.6),
          P("M128.5 155 H137.5 M128.5 160 H137.5", stroke=ink, w=2.6)]
    return "".join(o)


def s_notes():
    o = [R(40, 30, 108, 138, "#fff3c4", 9), P("M40 54 V39 Q40 30 49 30 H139 Q148 30 148 39 V54 Z", "#f2b93a")]
    for i in range(5):
        o.append(C(56 + i * 19, 42, 3.4, "#7a5a12"))
    for k, w in enumerate((80, 80, 62, 80, 40)):
        o.append(R(54, 70 + k * 18, w, 5, "#cdb56c", 2.5))
    o.append('<g transform="rotate(38 142 122)">' + R(133, 62, 18, 92, "#ff8f4d", 2) + R(133, 62, 6, 92, "#ffb07a")
             + R(133, 50, 18, 14, "#ff9ab0", 3) + R(133, 62, 18, 6, "#d8d2c8")
             + P("M133 154 H151 L142 176 Z", "#f6e3c0") + P("M138.5 166 H145.5 L142 176 Z", "#2a2218") + "</g>")
    return "".join(o)


def s_files():
    o = [P("M28 62 Q28 52 38 52 H78 L92 66 H162 Q172 66 172 76 V150 Q172 160 162 160 H38 Q28 160 28 150 Z", "#c18e27"),
         '<g transform="rotate(-4 100 90)">' + R(46, 58, 108, 70, "#fbf6ea", 4) + R(58, 72, 60, 5, "#cfc5ae", 2.5)
         + R(58, 84, 84, 5, "#cfc5ae", 2.5) + "</g>",
         '<g transform="rotate(3 100 90)">' + R(50, 68, 104, 70, "#efe6d2", 4) + R(62, 82, 70, 5, "#c8bda3", 2.5) + "</g>",
         P("M22 96 Q21 88 30 88 H170 Q179 88 178 96 L170 152 Q169 160 160 160 H40 Q31 160 30 152 Z",
           lin("#ffdc7c", "#eeb133")),
         R(86, 116, 28, 7, "#b9821e", 3.5, 'opacity=".7"')]
    return "".join(o)


def s_recorder():
    chrome = lin("#f4f0ea", "#9c958c", "h", "#d8d2c9")
    c = uid("c")
    _defs.append('<clipPath id="%s"><rect x="72" y="24" width="56" height="92" rx="28"/></clipPath>' % c)
    o = [R(72, 24, 56, 92, chrome, 28)]
    lines = "".join(P("M68 %s H132" % y, stroke="#5e5850", w=2.6, extra='opacity=".75"') for y in range(40, 104, 11))
    o.append('<g clip-path="url(#%s)">%s%s</g>' % (c, lines, R(72, 100, 56, 20, "#3a342d", 0, 'opacity=".35"')))
    o += [P("M54 90 A46 46 0 0 0 146 90", stroke="#e9e4dc", w=6.5),
          P("M100 136 V160", stroke="#e9e4dc", w=6.5), P("M70 164 H130", stroke="#e9e4dc", w=8),
          C(156, 40, 17, "#ff4d4d", 'opacity=".28"'), C(156, 40, 10, "#ff4d4d")]
    return "".join(o)


def s_camera():
    o = [R(66, 40, 50, 24, "#2b3237", 7), R(134, 48, 24, 12, "#ff6b5a", 5),
         R(22, 56, 156, 108, lin("#4a545b", "#1e2428"), 15, 'stroke="#65717a" stroke-width="2"'),
         R(22, 82, 156, 8, "#151a1d", 0, 'opacity=".5"'),
         R(36, 68, 22, 11, "#f6e7b4", 3.5),
         C(100, 114, 43, "#0c1013", 'stroke="#d5dde2" stroke-width="4.5"'),
         C(100, 114, 32, lin("#2a8a94", "#08242a", "d")), C(100, 114, 17, "#051014"),
         C(100, 114, 32, "none", 'stroke="#5fe0d0" stroke-width="1.5" opacity=".6"'),
         P(arc(100, 114, 24, 292, 340), stroke="#eafffb", w=4.5, extra='opacity=".85"'),
         C(110, 124, 3.5, "#bff5ee", 'opacity=".6"')]
    return "".join(o)


def s_system():
    sand, pin = "#ecd29c", "#a3adb5"
    o = []
    for i in range(5):
        k = 62 + i * 19
        o += [R(k - 3.5, 30, 7, 18, pin, 2), R(k - 3.5, 152, 7, 18, pin, 2),
              R(30, k - 3.5, 18, 7, pin, 2), R(152, k - 3.5, 18, 7, pin, 2)]
    o += [R(44, 44, 112, 112, lin("#3a434a", "#181c20", "d"), 12, 'stroke="#7d8890" stroke-width="2.5"'),
          R(66, 66, 68, 68, "#0c0f11", 7, 'stroke="%s" stroke-width="2.5"' % sand),
          # a door, ajar: the DOORS mark's idea, drawn for this tile
          P("M86 122 V80 H114 V122", stroke=sand, w=4),
          P("M100 82 L114 76 V126 L100 120 Z", sand),
          C(104, 102, 2.2, "#0c0f11"), C(57, 57, 3, sand)]
    return "".join(o)


def s_library():
    o = [P("M24 160 H176", stroke="#d9c7a3", w=8)]
    books = [(34, 62, 22, "#c8553d"), (58, 46, 26, "#e9cf9a"), (86, 72, 20, "#4f8a8b"), (108, 54, 24, "#b98c4a")]
    for x, y, w, c in books:
        o.append(R(x, y, w, 156 - y, c, 3) + R(x + 4, y + 14, w - 8, 4, "#000000", 2, 'opacity=".25"')
                 + R(x + 4, 136, w - 8, 4, "#000000", 2, 'opacity=".25"'))
    o.append('<g transform="rotate(-18 150 156)">' + R(138, 66, 24, 90, "#7a5ab5", 3)
             + R(142, 80, 16, 4, "#000000", 2, 'opacity=".25"') + "</g>")
    return "".join(o)


# ---- the heroes' rooms --------------------------------------------------------
# A hero is ninety pixels wider than a door. Its subject is the same; what
# fills the width is the room: more of the app's own world, faint, behind the
# subject and never competing with it. Drawn in the tile's own pixels (w x h).

def h_terminal(w, h):
    rows = [(14, 44, .16), (14, 26, .11), (22, 52, .13), (14, 34, .09), (22, 22, .12), (14, 48, .08)]
    o = []
    for k, (dx, ln, op) in enumerate(rows):
        y = 26 + k * 19
        o.append(R(dx, y, ln, 5, "#ffb84a", 2.5, 'opacity="%s"' % op))
        o.append(R(w - dx - ln + (k % 2) * 8 - 8, y + 6, ln - 6, 5, "#ffb84a", 2.5, 'opacity="%s"' % (op * .9)))
    return "".join(o)


def h_rift(w, h):
    far = [(18, 34), (44, 104), (10, 150), (w - 20, 44), (w - 46, 120), (w - 12, 96), (w - 30, 168), (34, 176)]
    links = [(0, 1), (1, 2), (3, 5), (4, 5), (4, 6), (1, 7)]
    o = []
    for a, b in links:
        o.append(P("M%s %s L%s %s" % (far[a] + far[b]), stroke="#5fa8d0", w=1.6, extra='opacity=".28"'))
    for x, y in ((62, 66), (w - 62, 60), (60, 132), (w - 58, 134)):
        o.append(P("M%s %s L%s %s" % (x, y, w / 2 + (x - w / 2) * .55, h * .43 + (y - h * .43) * .55), stroke="#5fa8d0", w=1.4,
                   extra='opacity=".2" stroke-dasharray="2 6"'))
    for x, y in far:
        o.append(C(x, y, 4.2, "#0c2433", 'stroke="#8fcdf0" stroke-width="2" opacity=".45"'))
    return "".join(o)


def h_browser(w, h):
    import random
    rnd = random.Random(11)
    o = [E(w / 2, h * .43, w * .56, 30, "none", 'stroke="#8ec5ff" stroke-width="1.5" opacity=".22" '
                                                'transform="rotate(-18 %s %s)"' % (w / 2, h * .43))]
    for _ in range(26):
        x, y = rnd.uniform(6, w - 6), rnd.uniform(6, h * .62)
        if abs(x - w / 2) < 70 and abs(y - h * .43) < 66:
            continue
        o.append(C(round(x, 1), round(y, 1), rnd.choice((1, 1.2, 1.6)), "#cfe6ff", 'opacity="%.2f"' % rnd.uniform(.25, .7)))
    return "".join(o)


def h_settings(w, h):
    o = []
    for k, (y, fill, knob) in enumerate(((40, .55, 28), (64, .3, 40), (88, .7, 20))):
        for side in (0, 1):
            x0 = 14 if side == 0 else w - 14 - 46
            o.append(R(x0, y, 46, 4, "#59626b", 2, 'opacity=".5"'))
            o.append(R(x0, y, knob, 4, "#ecd29c", 2, 'opacity="%s"' % (fill * .55)))
            o.append(C(x0 + knob, y + 2, 4.5, "#d8c08e", 'opacity="%s"' % (.35 + fill * .3)))
    return "".join(o)


HERO_ROOM = {"terminal": h_terminal, "rift": h_rift, "browser": h_browser, "settings": h_settings}


def mini(svg, vb, x, y, s, rx=9):
    c = uid("c")
    _defs.append('<clipPath id="%s"><rect x="%s" y="%s" width="%s" height="%s" rx="%s"/></clipPath>' % (c, x, y, s, s, rx))
    return ('<g clip-path="url(#%s)"><svg x="%s" y="%s" width="%s" height="%s" viewBox="0 0 %s %s" '
            'preserveAspectRatio="xMidYMid slice">%s</svg></g>' % (c, x, y, s, s, vb[0], vb[1], svg))


def mosaic(ids):
    """A folder's subject: four of its apps, each in its own room, as a 2 x 2 block."""
    o = []
    for k, i in enumerate(ids):
        x, y = 26 + (k % 2) * 78, 22 + (k // 2) * 78
        if i in hub.ARTS:
            fn, vb = hub.ARTS[i]
            body = fn()
        else:
            top, foot, glow, fn = FAMILY[i]
            vb = (200, 200)
            body = R(0, 0, 200, 200, lin(top, foot)) + E(100, 104, 96, 80, rad(glow, .34)) + fn()
        o.append(mini(body, vb, x, y, 70))
    return "".join(o)


def s_apps():
    return mosaic(["deskbuddy", "mp3", "packetshark", "vision"])


def s_utilities():
    return mosaic(["clock", "calendar", "calculator", "camera"])


def s_games():
    return mosaic(["rotorterror", "relay-nine", "fleet", "radar"])


def s_slot():
    o = [R(36, 14, 128, 176, "none", 14, 'stroke="#5d5b55" stroke-width="2.5" stroke-dasharray="8 10" stroke-linecap="round"'),
         C(100, 102, 27, "#191817", 'stroke="#7d7a72" stroke-width="2.5"'),
         P("M100 90 V114 M88 102 H112", stroke="#cfcabd", w=4.5)]
    return "".join(o)


# id: (room top, room foot, the subject's light, the subject)
FAMILY = {
    "terminal": ("#2a1f0d", "#0b0804", "#ffb84a", s_terminal),
    "rift": ("#123448", "#04121a", "#6fc4f0", s_rift),
    "browser": ("#1a2f7a", "#070c28", "#5a9bff", s_browser),
    "settings": ("#333a40", "#0d0f11", "#ecd29c", s_settings),
    "deskbuddy": ("#33265e", "#0e0920", "#b79cff", s_deskbuddy),
    "mp3": ("#123020", "#040a06", "#4dff88", s_mp3),
    "packetshark": ("#0a3d57", "#020d14", "#47d7ff", s_packetshark),
    "photo": ("#46223a", "#130710", "#ff9a6b", s_photo),
    "radio": ("#24402e", "#07120b", "#c2f78f", s_radio),
    "video": ("#4a1730", "#12050c", "#ff6b8a", s_video),
    "vision": ("#241d56", "#09061b", "#9d8aff", s_vision),
    "wave": ("#33135c", "#0c0420", "#c08cff", s_wave),
    "zabbix": ("#3d1a1f", "#0f0608", "#ff5a52", s_zabbix),
    "clock": ("#172657", "#050919", "#f0d9a0", s_clock),
    "calendar": ("#472f16", "#130c05", "#ff9a7a", s_calendar),
    "calculator": ("#24323a", "#080c0e", "#ecd29c", s_calculator),
    "notes": ("#40380f", "#110f04", "#ffe08a", s_notes),
    "files": ("#37290f", "#0e0a04", "#ffd874", s_files),
    "recorder": ("#45161b", "#110506", "#ff6b6b", s_recorder),
    "camera": ("#1a3742", "#060d11", "#5fe0d0", s_camera),
    "system": ("#232a30", "#08090b", "#ecd29c", s_system),
    "library": ("#33231a", "#0e0906", "#e9cf9a", s_library),
    "apps": ("#2b2b33", "#0a0a0d", "#b8b4ff", s_apps),
    "utilities": ("#33301f", "#0c0b07", "#ecd29c", s_utilities),
    "games": ("#3a2030", "#0e070c", "#ff8a6a", s_games),
    "slot": ("#131312", "#0b0b0a", "#55534d", s_slot),
}
# The games: the app id, and its Games Hub art (gen_games_hub.ARTS). A square
# picture is set whole across the top of the tall tile, over the colour its
# own ground ends in; the two featured games' large pictures are cut to the
# tile: (viewBox x, y, w, h).
GAMES = {
    "fleet": ("fleet", "#071a33"),
    "radar": ("radar", "#03100b"),
    "timber": ("timber", "#0d3a25"),
    "solitaire": ("solitaire", "#08402a"),
    "blackjack": ("blackjack", "#24050a"),
    "poker": ("poker", "#1f0e45"),
    "2048": ("2048", "#f08a2e"),
    "neon-outpost": ("relay-nine", (120, 70, 360, 471)),
    "rotorterror": ("rotorterror", (40, 40, 420, 550)),
}
HEROES = ["terminal", "rift", "browser", "settings"]
# The order of the sheet, and of --sizes.
ORDER = (["terminal", "rift", "browser", "settings", "deskbuddy", "mp3", "packetshark", "photo", "radio", "video",
          "vision", "wave", "zabbix", "clock", "calendar", "calculator", "notes", "files", "recorder", "camera",
          "system", "library"] + list(GAMES) + ["apps", "utilities", "games", "slot"])


def foot(x, y, w, h):
    """The lower third, darkened for the name the shell writes there."""
    i = uid("g")
    _defs.append('<linearGradient id="%s" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#000" stop-opacity="0"/>'
                 '<stop offset=".6" stop-color="#000" stop-opacity=".5"/>'
                 '<stop offset="1" stop-color="#000" stop-opacity=".74"/></linearGradient>' % i)
    return R(x, y + h * .6, w, h * .4, "url(#%s)" % i)


def sheen(x, y, w, h):
    i = uid("g")
    _defs.append('<linearGradient id="%s" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff" stop-opacity=".10"/>'
                 '<stop offset="1" stop-color="#fff" stop-opacity="0"/></linearGradient>' % i)
    return R(x, y, w, h * .3, "url(#%s)" % i)


def tile(i, x, y, w, h):
    """One tile at (x, y), w x h, clipped to its rectangle."""
    c = uid("c")
    _defs.append('<clipPath id="%s"><rect x="%s" y="%s" width="%s" height="%s"/></clipPath>' % (c, x, y, w, h))
    if i in GAMES:
        name, cut = GAMES[i]
        fn, vb = hub.ARTS[name]
        if isinstance(cut, str):
            g = uid("g")
            _defs.append('<linearGradient id="%s" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="%s" '
                         'stop-opacity="0"/><stop offset="1" stop-color="%s" stop-opacity="1"/></linearGradient>' % (g, cut, cut))
            body = (R(x, y, w, h, cut)
                    + '<svg x="%s" y="%s" width="%s" height="%s" viewBox="0 0 %s %s">%s</svg>' % (x, y, w, w, vb[0], vb[1], fn())
                    + R(x, y + w - 40, w, 41, "url(#%s)" % g))
        else:
            body = ('<svg x="%s" y="%s" width="%s" height="%s" viewBox="%s %s %s %s" preserveAspectRatio="xMidYMid slice">'
                    '%s</svg>' % ((x, y, w, h) + cut + (fn(),)))
        return '<g clip-path="url(#%s)">%s%s</g>' % (c, body, foot(x, y, w, h))
    top, floor_c, glow, fn = FAMILY[i]
    wide = w > TILE[0]
    # The subject's 200-unit box: 150 px across in a tile, 172 in a hero,
    # centred, its middle 40 % of the way down.
    k = (172 if wide else 150) / 200.0
    sx, sy = x + w / 2 - 100 * k, y + h * .43 - 100 * k
    cx, cy = x + w / 2, y + h * .43
    o = [R(x, y, w, h, lin(top, floor_c)),
         E(cx, cy, w * .62, h * .40, rad(glow, .30)),
         E(cx, sy + 178 * k, 62 * k, 9 * k, rad(glow, .30)),
         sheen(x, y, w, h),
         '<g transform="translate(%s %s)">%s</g>' % (x, y, HERO_ROOM[i](w, h)) if wide and i in HERO_ROOM else "",
         '<g transform="translate(%.2f %.2f) scale(%.4f)">%s</g>' % (sx, sy, k, fn()),
         foot(x, y, w, h)]
    return '<g clip-path="url(#%s)">%s</g>' % (c, "".join(o))


def layout():
    """name -> (x, y, w, h) on the sheet."""
    out = {}
    x = y = GAP
    for k, i in enumerate(ORDER):
        out["tile-" + i] = (GAP + (k % COLS) * (TILE[0] + GAP), GAP + (k // COLS) * (TILE[1] + GAP), TILE[0], TILE[1])
    y = GAP + ((len(ORDER) + COLS - 1) // COLS) * (TILE[1] + GAP)
    for k, i in enumerate(HEROES):
        out["hero-" + i] = (GAP + k * (HERO[0] + GAP), y, HERO[0], HERO[1])
    return out


def sheet_size(rects):
    return (max(r[0] + r[2] for r in rects.values()) + GAP, max(r[1] + r[3] for r in rects.values()) + GAP)


def sheet_svg():
    _defs.clear()
    _n[0] = 0
    hub._n[0] = 0
    rects = layout()
    w, h = sheet_size(rects)
    body = "".join(tile(n.split("-", 1)[1], *r) for n, r in rects.items())
    return ('<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="0 0 %d %d">%s<defs>%s</defs>%s%s</svg>'
            % (w, h, w, h, hub.DEFS, "".join(_defs), R(0, 0, w, h, "#000000"), body))


def main():
    args = sys.argv[1:]
    rects = layout()
    if "--sizes" in args:
        for n, r in rects.items():
            print("%s %d %d" % (n, r[2], r[3]))
        return 0
    ART.mkdir(parents=True, exist_ok=True)
    doc = sheet_svg()
    (ART / "sheet.svg").write_text(doc, encoding="utf-8", newline="\n")
    if "--svg" in args:
        print("sheet.svg")
        return 0
    browser = hub.find_browser()
    if not browser:
        raise SystemExit("no Edge or Chrome found (set MOCKUP_BROWSER); --svg writes the vector source only")
    w, h = sheet_size(rects)
    tmp = tempfile.mkdtemp(prefix="launcher-art-")
    try:
        shot = pathlib.Path(tmp) / "sheet.png"
        hub.shoot(browser, tmp, (hub.WRAP % doc).replace(hub.BG, "#000000"), shot, w, h)
        png = read_png(str(shot))
        if (png.width, png.height) != (w, h):
            raise SystemExit("rendered %dx%d, wanted %dx%d" % (png.width, png.height, w, h))
        px = png.rgba
        if tuple(px[4:7]) != (0, 255, 0):
            raise SystemExit("the fonts did not load (marker %r); the render is refused" % (tuple(px[4:7]),))
        for n, (x, y, tw, th) in rects.items():
            rgb = bytearray()
            for row in range(y, y + th):
                line = px[(row * w + x) * 4:(row * w + x + tw) * 4]
                for k in range(0, len(line), 4):
                    rgb += line[k:k + 3]
            hub.write_png(ART / (n + ".png"), tw, th, bytes(rgb))
            print("%-28s %3d x %3d" % (n + ".png", tw, th))
        if "--sheet" in args:
            shutil.copyfile(shot, ART / "contact-sheet.png")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
