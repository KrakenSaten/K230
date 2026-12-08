#!/bin/bash
# The DOORS shell's runtime art (ui/assets/doors, ui/pocketui/pos_glyphs.[ch];
# tools/design/gen_doors_ui.py, DS §31.6):
#
#   1. the door tiles and glyphs are exactly what their sources make today
#      (regenerated in memory and compared; the backgrounds take a minute to
#      dither, so for them the manifest below stands in);
#   2. MANIFEST.txt names every art file with the hash it has and the hash of
#      the source it was made from, and both still hold - so neither the art
#      nor its source can change without the other being regenerated;
#   3. the environment's palette (pos_styles.c) is the package's;
#   4. only runtime art is in the runtime directory - no PNG, no SVG, no
#      source - and it stays inside its size budget;
#   5. the Games Hub's posters (DS §60) are what gen_doors_ui.py makes from
#      their PNGs, there is one for every tile of ui/shell/hub_layout.c in
#      both orientations, and each is exactly its tile's size, RGB565;
#   6. the launcher's door tiles (DS §69): gen_launcher_art.py draws one for
#      every app the shell can register (shell.c), for every app and folder
#      of the launcher's table (home_layout.c) and for the empty favorite,
#      and a hero for each essential, at the sizes ui/shell/tile.h gives
#      them; each has its PNG, its .bin of that size in RGB565, and nothing
#      is drawn for an app that does not exist.
#
# Standard library python3 only. Run from anywhere; make test runs it.
set -u
cd "$(dirname "$0")/.." || exit 1
failed=0
check() { if [ "$2" = "1" ]; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }
A=ui/assets/doors

# ---- 1. regenerated -------------------------------------------------------------
out=$(python3 tools/design/gen_doors_ui.py --check --only tiles 2>&1); rc=$?
[ -n "$out" ] && echo "$out"
check "the launcher's door tiles are what gen_doors_ui.py makes from their PNGs" "$([ $rc = 0 ] && echo 1 || echo 0)"
out=$(python3 tools/design/gen_doors_ui.py --check --only glyphs 2>&1); rc=$?
[ -n "$out" ] && echo "$out"
check "pos_glyphs.c/.h are what gen_doors_ui.py makes from the package's glyphs" "$([ $rc = 0 ] && echo 1 || echo 0)"

out=$(python3 tools/design/gen_doors_ui.py --check --only hub 2>&1); rc=$?
[ -n "$out" ] && echo "$out"
check "the Games Hub posters are what gen_doors_ui.py makes from their PNGs" "$([ $rc = 0 ] && echo 1 || echo 0)"
if [ -x tests/hub_layout_test ]; then
    tiles=$(./tests/hub_layout_test --art)
    drawn=$(python3 tools/design/gen_games_hub.py --sizes)
    check "gen_games_hub.py draws every poster at the rectangle hub_layout.c gives it"         "$([ -n "$tiles" ] && [ "$tiles" = "$drawn" ] && echo 1 || echo 0)"
    bad=$(printf '%s
' "$tiles" | while read -r name w h _; do
        python3 - "$A/$name.bin" "$w" "$h" <<'PY'
import struct, sys
try:
    b = open(sys.argv[1], "rb").read()
    magic, cf, _, w, h, stride, _ = struct.unpack("<BBHHHHH", b[:12])
    ok = (magic, cf, w, h, stride) == (0x19, 0x12, int(sys.argv[2]), int(sys.argv[3]), int(sys.argv[2]) * 2)         and len(b) == 12 + w * h * 2
except OSError:
    ok = False
if not ok:
    print(sys.argv[1])
PY
    done)
    check "a poster for each of the twenty tiles, each its tile's size in RGB565${bad:+ (not: $bad)}"         "$([ "$(printf '%s
' "$tiles" | wc -l)" = 20 ] && [ -z "$bad" ] && echo 1 || echo 0)"
else
    check "tests/hub_layout_test is built (make tests/hub_layout_test)" 0
fi

# ---- 2..4 ----------------------------------------------------------------------
py=$(python3 - <<'PY'
import hashlib, os, re, sys
sys.dont_write_bytecode = True
A = "ui/assets/doors"
res = []
def check(what, ok):
    res.append(("ok   " if ok else "FAIL ") + what)
sha = lambda p: hashlib.sha256(open(p, "rb").read()).hexdigest()

rows = [l.split() for l in open(A + "/MANIFEST.txt", encoding="utf-8") if l.strip() and not l.startswith("#")]
listed = {r[1] for r in rows}
present = {A + "/" + n for n in os.listdir(A) if n.endswith(".bin")}
check("MANIFEST.txt lists every art file, and only those (%d)" % len(present), listed == present)
bad_out = [r[1] for r in rows if not os.path.isfile(r[1]) or sha(r[1]) != r[0]]
check("every art file has the hash MANIFEST.txt records%s" % (" (not: %s)" % bad_out if bad_out else ""), not bad_out)
bad_src = [r[3] for r in rows if not os.path.isfile(r[3]) or sha(r[3]) != r[2]]
check("every source still has the hash it had when the art was made%s" % (" (changed: %s)" % bad_src if bad_src else ""),
      not bad_src)
check("every Games Hub poster comes from docs/design/games-hub/art",
      all(r[3].startswith("docs/design/games-hub/art/hub-") for r in rows if "/hub-" in r[1])
      and sum("/hub-" in r[1] for r in rows) == 20)
check("every background comes from the approved package's device exports",
      all(r[3].startswith("docs/design/brand/doors-visual-pack-v1/device/backgrounds/") for r in rows if "/bg-" in r[1]))

# 3. the environment's palette vs the package
gen = open("tools/design/gen_doors_ui.py", encoding="utf-8").read()
layout_c = open("ui/shell/home_layout.c", encoding="utf-8").read()
# The apps, and the folders (app groups): each has a door tile (6. below).
table = {i: h.lower() for i, h in re.findall(r'\{ "([\w-]+)", HOME_GROUP_\w+, HOME_HUE_(\w+), HOME_FOLDER_\w+ \}',
                                              layout_c)}
folders = {i: h.lower() for i, h in re.findall(r'\] = \{ "(\w+)", "[^"]*", HOME_HUE_(\w+) \}', layout_c)}
check("the launcher's table names thirty apps and three folders", len(table) == 30 and
      folders == {"games": "games", "utilities": "tools", "apps": "apps"})
palette = re.search(r"PALETTE = \{(.*?)\}", gen, re.S).group(1)
pal = dict(re.findall(r'"(\w+)": "#([0-9a-f]{6})"', palette))
styles = open("ui/pocketui/pos_styles.c", encoding="utf-8").read()
hues = re.findall(r"0x([0-9a-f]{6})", re.search(r"env_hues\[POS_HUE_COUNT\] = \{(.*?)\};", styles, re.S).group(1))
order = ["radio", "mesh", "network", "tools", "ai", "games", "settings", "files", "apps"]
check("the environment's hues are the package's b_ui_layout.json colours, in pos_env_hue order",
      hues == [pal[k] for k in order])
import json
b = json.load(open("docs/design/brand/doors-visual-pack-v1/reference/layout/b_ui_layout.json", encoding="utf-8"))
check("and the generator's palette is b_ui_layout.json's", {k: "#" + v for k, v in pal.items()} == b["colors"])

# 4. what the runtime directory may hold, and how much
others = [n for n in os.listdir(A) if not n.endswith(".bin") and n != "MANIFEST.txt"]
check("the runtime directory holds only .bin art and its manifest%s" % (" (also: %s)" % others if others else ""),
      not others)
total = sum(os.path.getsize(p) for p in present)
# 9 MiB before the Games Hub; its twenty posters are 2.05 MB (DS §60.6). The
# launcher's door tiles are 3.04 MB and replace 0.91 MB of portal icons (DS §69.8).
check("the art is %d bytes, inside the 14 MiB budget" % total, total <= 14 * 1024 * 1024)

# 6. the launcher's door tiles
import struct, subprocess
tile_h = open("ui/shell/tile.h", encoding="utf-8").read()
TW, TH, HW = (int(re.search(r"#define %s (\d+)" % n, tile_h).group(1)) for n in ("TILE_W", "TILE_H", "TILE_HERO_W"))
drawn = {}
for line in subprocess.run([sys.executable, "tools/design/gen_launcher_art.py", "--sizes"], capture_output=True,
                           text=True).stdout.split("\n"):
    if line.strip():
        n, w, h = line.split()
        drawn[n] = (int(w), int(h))
shell_c = open("ui/shell/shell.c", encoding="utf-8").read()
syms = set(re.findall(r"&app_(\w+)", re.search(r"static const struct pocketos_app \*const apps\[\] = \{(.*?)\};", shell_c,
                                                 re.S).group(1)))
syms |= set(re.findall(r"#define OPTIONAL_\w+ , &app_(\w+)", shell_c))
ids = set()
sources = {}
for root, _, names in os.walk("apps"):
    for nm in names:
        if nm.endswith((".c", ".h")):
            sources[os.path.join(root, nm)] = open(os.path.join(root, nm), encoding="utf-8", errors="replace").read()
for sym in syms:
    hit = None
    for text in sources.values():
        # .id = "rift", or .id = RIFT_APP_ID with the name defined in apps/
        m = re.search(r"const struct pocketos_app app_%s\s*=\s*\{.*?\.id\s*=\s*(\"[\w-]+\"|[A-Z_0-9]+)" % sym, text, re.S)
        if m and m.group(1).startswith('"'):
            hit = m.group(1).strip('"')
        elif m:
            for other in sources.values():
                d = re.search(r"#define\s+%s\s+\"([\w-]+)\"" % m.group(1), other)
                if d:
                    hit = d.group(1)
    if hit:
        ids.add(hit)
    else:
        res.append("FAIL app_%s: no id found in apps/" % sym)
check("the shell's registry is read: %d apps, the optional ones included" % len(ids), len(ids) == len(syms) and len(ids) >= 31)
want_tiles = {"tile-" + i for i in ids | set(table) | set(folders)} | {"tile-slot"}
essentials = [i for i, g in re.findall(r'\{ "([\w-]+)", (HOME_GROUP_\w+),', layout_c) if g == "HOME_GROUP_ESSENTIALS"]
want = want_tiles | {"hero-" + i for i in essentials}
check("the essentials are Terminal, RIFT, Browser and Settings", essentials == ["terminal", "rift", "browser", "settings"])
missing = sorted(want - set(drawn))
extra = sorted(set(drawn) - want)
check("a door tile is drawn for every registered app, every folder and the empty favorite, a hero for each essential"
      "%s" % (" (missing: %s)" % missing if missing else ""), not missing)
check("and none for anything that is no app or folder%s" % (" (extra: %s)" % extra if extra else ""), not extra)
bad = [n for n, sz in drawn.items() if sz != ((HW if n.startswith("hero-") else TW), TH)]
check("the generator draws doors %d x %d and heroes %d x %d, tile.h's sizes%s" % (TW, TH, HW, TH, " (not: %s)" % bad if bad else ""),
      not bad and (TW, TH, HW) == (168, 220, 258))
def bin_ok(n):
    try:
        b = open("%s/%s.bin" % (A, n), "rb").read()
        magic, cf, _, w, h, stride, _ = struct.unpack("<BBHHHHH", b[:12])
        return (magic, cf, w, h, stride) == (0x19, 0x12, drawn[n][0], drawn[n][1], drawn[n][0] * 2) and len(b) == 12 + w * h * 2
    except OSError:
        return False
bad = sorted(n for n in drawn if not bin_ok(n) or not os.path.isfile("docs/design/launcher/art/%s.png" % n))
check("every tile has its PNG and its .bin, exactly its size in RGB565%s" % (" (not: %s)" % bad if bad else ""), not bad)
stray = sorted(n[:-4] for n in os.listdir(A) if n.startswith(("tile-", "hero-")) and n[:-4] not in drawn)
check("no tile is shipped that the generator does not draw%s" % (" (%s)" % stray if stray else ""), not stray)
check("every door tile comes from docs/design/launcher/art",
      all(r[3] == "docs/design/launcher/art/%s.png" % os.path.basename(r[1])[:-4] for r in rows
          if os.path.basename(r[1]).startswith(("tile-", "hero-")))
      and sum(os.path.basename(r[1]).startswith(("tile-", "hero-")) for r in rows) == len(drawn))
print("\n".join(res))
PY
)
printf '%s\n' "$py"
oks=$(printf '%s\n' "$py" | grep -c '^ok')
failed=$((failed + $(printf '%s\n' "$py" | grep -c '^FAIL')))
check "the manifest, colour, budget and door tile checks ran" "$([ "$oks" -ge 17 ] && echo 1 || echo 0)"
echo "doors_ui_assets_test: $failed failure(s)"
exit $((failed > 0))
