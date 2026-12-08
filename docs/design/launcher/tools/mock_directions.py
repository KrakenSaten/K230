#!/usr/bin/env python3
# Copyright (c) 2026 Doors authors.
# SPDX-License-Identifier: Apache-2.0
"""Render the three Launcher 2.0 direction studies (docs/design/launcher/README.md).

    mock_directions.py          writes ../mockups/<direction>-<orientation>.png

Design-time only: HTML pages built from the tile art in ../art, shot by a
headless Edge or Chrome at the panel's size. These are studies, not the
shell: what is built is shown by ../captures.
"""
import pathlib
import shutil
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
ART = HERE.parent / "art"
OUT = HERE.parent / "mockups"
EDGE = [r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
        r"C:\Program Files\Microsoft\Edge\Application\msedge.exe",
        r"C:\Program Files\Google\Chrome\Application\chrome.exe"]

NAMES = {"terminal": "Terminal", "rift": "RIFT", "browser": "Browser", "settings": "Settings",
         "deskbuddy": "DeskBuddy", "mp3": "RetroAmp", "packetshark": "PacketShark", "photo": "Photo",
         "radio": "Radio", "video": "Video", "vision": "Vision", "wave": "Wave", "zabbix": "Zabbix",
         "clock": "Clock", "calendar": "Calendar", "calculator": "Calculator", "notes": "Notes", "files": "Files",
         "recorder": "Recorder", "camera": "Camera", "fleet": "Fleet", "radar": "Radar", "timber": "Timber",
         "solitaire": "Solitaire", "blackjack": "Blackjack", "poker": "Poker", "neon-outpost": "Relay Nine",
         "rotorterror": "RotorTerror", "2048": "2048", "apps": "Apps", "utilities": "Utilities", "games": "Games"}
ESS = ["terminal", "rift", "browser", "settings"]
FAV = ["vision", "packetshark", "deskbuddy"]
APPS = ["deskbuddy", "mp3", "packetshark", "photo", "radio", "video", "vision", "wave", "zabbix"]
UTIL = ["clock", "calendar", "calculator", "notes", "files", "recorder", "camera"]
GAMES = ["rotorterror", "neon-outpost", "fleet", "radar", "timber", "solitaire", "blackjack", "poker", "2048"]

CSS = """
html,body{margin:0;background:#0b0b0a;overflow:hidden}
body{font-family:'IBM Plex Sans',sans-serif;color:#eeeae2;position:relative}
.t{position:absolute;border-radius:14px;overflow:hidden;background-size:cover;background-position:center top}
.t b{position:absolute;left:12px;bottom:10px;font-weight:600;font-size:20px;letter-spacing:.1px}
.t.h b{font-size:24px;left:14px;bottom:12px}
.t i{position:absolute;right:12px;bottom:13px;font:14px 'IBM Plex Mono',monospace;font-style:normal;color:#c3c0b9}
.cap{position:absolute;font:14px 'IBM Plex Mono',monospace;letter-spacing:1.5px;color:#a8a399}
.clock{position:absolute;font-weight:600;font-size:64px;letter-spacing:-1px;line-height:64px}
.date{position:absolute;font-size:20px;color:#c3c0b9}
.chip{position:absolute;right:30px;top:14px;width:87px;height:44px;border:1px solid #36332e;border-radius:4px;background:#161513}
.btn{position:absolute;height:64px;border:1px solid #36332e;border-radius:4px;background:#161513;
     display:flex;align-items:center;justify-content:center;font-size:20px}
.row{position:absolute;display:flex;align-items:center}
.row .ic{width:88px;height:88px;border-radius:22px;background-size:168px 220px;background-position:center -22px}
.row .n{margin-left:16px;font-weight:600;font-size:22px}
.row .d{margin-left:16px;font:14px 'IBM Plex Mono',monospace;color:#a8a399;margin-top:4px}
.fade{position:absolute;top:0;bottom:0;width:60px;background:linear-gradient(90deg,transparent,#0b0b0a)}
"""


def tile(i, x, y, w=168, h=220, hero=False, count=None):
    src = (ART / (("hero-" if hero else "tile-") + i + ".png")).as_uri()
    return ('<div class="t%s" style="left:%dpx;top:%dpx;width:%dpx;height:%dpx;background-image:url(%s)"><b>%s</b>%s</div>'
            % (" h" if hero else "", x, y, w, h, src, NAMES.get(i, ""), "<i>%s</i>" % count if count else ""))


def cap(text, x, y):
    return '<div class="cap" style="left:%dpx;top:%dpx">%s</div>' % (x, y, text)


def head(x, y, small=False):
    if small:
        return ('<div class="clock" style="left:%dpx;top:%dpx;font-size:40px;line-height:44px">13:49</div>'
                '<div class="date" style="left:%dpx;top:%dpx">Wednesday 25 November</div>' % (x, y, x + 122, y + 12))
    return ('<div class="clock" style="left:%dpx;top:%dpx">13:49</div><div class="date" style="left:%dpx;top:%dpx">'
            'Wednesday 25 November</div>' % (x, y, x + 2, y + 70))


def btn(text, x, y, w):
    return '<div class="btn" style="left:%dpx;top:%dpx;width:%dpx">%s</div>' % (x, y, w - 2, text)


# ---- A: the Door Wall ------------------------------------------------------
def a_portrait():
    o = [head(20, 14), '<div class="chip"></div>']
    y = 124
    for k, i in enumerate(ESS):
        o.append(tile(i, 20 + (k % 2) * 270, y + (k // 2) * 232, 258, 220, True))
    y += 2 * 232 + 6
    o.append(cap("FAVORITES", 20, y))
    y += 24
    for k, i in enumerate(FAV):
        o.append(tile(i, 20 + k * 180, y))
    y += 220 + 14
    o.append(cap("COLLECTIONS", 20, y))
    y += 24
    for k, (i, n) in enumerate((("apps", 9), ("utilities", 7), ("games", 9))):
        o.append(tile(i, 20 + k * 180, y, count=n))
    y += 220 + 16
    o.append(btn("Lock", 20, y, 258) + btn("Controls", 290, y, 258))
    return "".join(o)


def a_landscape():
    o = [head(82, 14, True), '<div class="chip"></div>',
         btn("Lock", 760, 6, 150).replace("height:64px", "height:56px"),
         btn("Controls", 920, 6, 150).replace("height:64px", "height:56px")]
    x, y = 82, 84
    for k, i in enumerate(ESS):
        o.append(tile(i, x + (k % 2) * 270, y + (k // 2) * 232, 258, 220, True))
    x += 2 * 270 + 12
    for k, i in enumerate(FAV):
        o.append(tile(i, x + k * 180, y))
    for k, (i, n) in enumerate((("apps", 9), ("utilities", 7), ("games", 9))):
        o.append(tile(i, x + k * 180, y + 232, count=n))
    return "".join(o)


# ---- B: the Corridor ---------------------------------------------------------
def b_portrait():
    o = [head(20, 14), '<div class="chip"></div>']
    y = 122
    for name, ids in (("FAVORITES", FAV), ("ESSENTIALS", ESS), ("APPS · 9", APPS), ("UTILITIES · 7", UTIL)):
        o.append(cap(name, 20, y))
        for k, i in enumerate(ids[:4]):
            o.append(tile(i, 20 + k * 180, y + 24))
        y += 24 + 220 + 14
    o.append('<div class="fade" style="right:0"></div>')
    return "".join(o)


def b_landscape():
    o = [head(30, 14, True), '<div class="chip"></div>', cap("ESSENTIALS", 30, 78), cap("APPS · 9", 760, 78)]
    ids = ESS + APPS
    for k, i in enumerate(ids[:7]):
        x = 30 + k * 180 + (20 if k >= 4 else 0)
        o.append(tile(i, x, 100, 168, 220))
    o.append(cap("FAVORITES", 30, 330) + cap("UTILITIES · 7", 580, 330))
    for k, i in enumerate(FAV + UTIL[:4]):
        x = 30 + k * 180 + (10 if k >= 3 else 0)
        o.append(tile(i, x, 352, 168, 220))
    o.append('<div class="fade" style="right:0"></div>')
    return "".join(o)


# ---- C: the Index ------------------------------------------------------------
DESC = {"terminal": "SHELL", "rift": "MESH MESSAGES", "browser": "WEB", "settings": "DEVICE", "vision": "CAMERA AI",
        "packetshark": "PACKETS", "deskbuddy": "COMPANION", "apps": "9 APPS", "utilities": "7 TOOLS", "games": "9 GAMES",
        "mp3": "MUSIC", "photo": "PICTURES", "radio": "LORA", "video": "PLAYER", "wave": "SOUND LINK", "zabbix": "MONITOR"}


def row(i, x, y, w):
    src = (ART / ("tile-" + i + ".png")).as_uri()
    return ('<div class="row" style="left:%dpx;top:%dpx;width:%dpx"><div class="ic" style="background-image:url(%s)"></div>'
            '<div><div class="n">%s</div><div class="d">%s</div></div></div>' % (x, y, w, src, NAMES[i], DESC.get(i, "")))


def c_portrait():
    o = [head(20, 14), '<div class="chip"></div>']
    y = 128
    for name, ids in (("FAVORITES", FAV), ("ESSENTIALS", ESS), ("COLLECTIONS", ["apps", "utilities", "games"])):
        o.append(cap(name, 20, y))
        y += 26
        for k, i in enumerate(ids):
            o.append(row(i, 20 + (k % 2) * 270, y + (k // 2) * 100, 258))
        y += ((len(ids) + 1) // 2) * 100 + 12
    o.append(btn("Lock", 20, 1130, 258) + btn("Controls", 290, 1130, 258))
    return "".join(o)


def c_landscape():
    o = [head(30, 14, True), '<div class="chip"></div>']
    x = 30
    for name, ids in (("FAVORITES", FAV), ("ESSENTIALS", ESS), ("COLLECTIONS", ["apps", "utilities", "games"])):
        o.append(cap(name, x, 84))
        cols = 2 if len(ids) > 3 else 1
        for k, i in enumerate(ids):
            o.append(row(i, x + (k // (4 if cols == 1 else 2)) * 290, 110 + (k % (4 if cols == 1 else 2)) * 104, 280))
        x += cols * 290 + 20
    return "".join(o)


PAGES = {"a-door-wall": (a_portrait, a_landscape), "b-corridor": (b_portrait, b_landscape),
         "c-index": (c_portrait, c_landscape)}


def main():
    browser = next((e for e in EDGE if pathlib.Path(e).exists()), None)
    if not browser:
        raise SystemExit("no Edge or Chrome found")
    OUT.mkdir(parents=True, exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="launcher-mock-")
    try:
        for name, fns in PAGES.items():
            for orient, fn, (w, h) in (("portrait", fns[0], (568, 1232)), ("landscape", fns[1], (1232, 568))):
                html = ('<!doctype html><html><head><meta charset="utf-8"><link href="https://fonts.googleapis.com/css2?'
                        'family=IBM+Plex+Sans:wght@400;600&family=IBM+Plex+Mono&display=block" rel="stylesheet">'
                        '<style>%s</style></head><body style="width:%dpx;height:%dpx">%s</body></html>' % (CSS, w, h, fn()))
                page = pathlib.Path(tmp) / ("%s-%s.html" % (name, orient))
                page.write_text(html, encoding="utf-8")
                png = OUT / ("%s-%s.png" % (name, orient))
                p = subprocess.Popen([browser, "--headless=new", "--disable-gpu", "--hide-scrollbars",
                                      "--force-device-scale-factor=1", "--user-data-dir=" + str(pathlib.Path(tmp) / "p"),
                                      "--virtual-time-budget=8000", "--window-size=%d,%d" % (w, h),
                                      "--screenshot=" + str(png), page.as_uri()],
                                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                try:
                    p.wait(timeout=60)
                except subprocess.TimeoutExpired:
                    p.kill()
                print(png.name)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
