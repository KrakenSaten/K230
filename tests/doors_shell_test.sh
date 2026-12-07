#!/bin/bash
# The DOORS experience in the running simulator shell (DS §31):
#
#   1. the lock screen under a real pointer and the input stream
#      (shell_lock_test, built beside the shell), and PocketUI's tile, which
#      apps still use (pocketui_tile_test);
#   2. boot -> lock -> open -> home -> app -> home over shell.*: a cold start
#      is locked, the lock draws its photograph, opening shows the launcher
#      on its own ground in the theme's bg (DS §69.6; the home photograph is
#      Controls'), relocking and reopening twenty times ends as
#      it started and holds no more art, the door sequence runs and ends,
#      shell.open and shell.home open the device, every app opens and comes
#      home, Controls opens and closes;
#   3. the launcher in both orientations: every app has a cell, every cell
#      is a door tile whose picture is drawn exactly where shell.info says,
#      from its own art - a hero's for the essentials (DS §69);
#   4. with no art installed the shell still starts, locks, opens and draws
#      every app as a drawn tile, and says so in shell.info; with one picture
#      installed that place alone has its picture;
#   5. a rotation restart keeps the lock as it was - locked stays locked and
#      open stays open, through repeated restarts and whatever the argv says;
#      a mark from an older build starts as a cold start; a fresh start locks
#      again; the lock_screen=0 setting starts open.
#
# Requires SHELL_BIN (the CMake-built pocketos-shell) and pos (make all).
# SHOTS_DIR=<dir> keeps the screenshots.
set -u
SHELL_BIN=${SHELL_BIN:?set SHELL_BIN to the pocketos-shell binary}
POS=${POS:-tools/pos/pos}
cd "$(dirname "$0")/.." || exit 1
export SDL_VIDEODRIVER=dummy
OUT=$(mktemp -d)
failed=0
check() { if [ "$2" = "1" ]; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }
yes_if() { if "$@"; then echo 1; else echo 0; fi; }

fresh() {
    export POCKETOS_RUNTIME_DIR=$(mktemp -d -p "$OUT") POCKETOS_LOG_DIR=$(mktemp -d -p "$OUT")
    export POCKETOS_CONFIG_DIR=$(mktemp -d -p "$OUT") POCKETOS_STATE_DIR=$(mktemp -d -p "$OUT")
}
start_shell() { # [args]
    "$SHELL_BIN" --theme ice --mode normal "$@" >"$POCKETOS_LOG_DIR/run.log" 2>&1 &
    SP=$!
    for _ in $(seq 1 60); do [ -S "$POCKETOS_RUNTIME_DIR/shell.sock" ] && break; sleep 0.1; done
    sleep 0.4
}
stop_shell() { kill "$SP" 2>/dev/null; wait "$SP" 2>/dev/null; }
info() { "$POS" shell info 2>/dev/null; }
field() { # <json path in python syntax, e.g. ["lock"]["locked"]>
    info | python3 -c "import json,sys; d=json.load(sys.stdin); print(json.dumps(d$1))" 2>/dev/null
}
call() { "$POS" call shell "$@" >/dev/null 2>&1; }
shot() { "$POS" shell screenshot "$1" >/dev/null 2>&1; }

# art <png> <art-name> <x> <y>: how many of the art's pixels are drawn at
# (x, y) in the screenshot. Only fully opaque art pixels are compared - they
# must be exactly the art's colour, whatever is behind them - so the answer
# is "<matched> <opaque>", and a wrong image, place or colour is a mismatch.
art() {
    python3 - "$@" <<'PY'
import struct, sys
sys.dont_write_bytecode = True
sys.path.insert(0, "docs/design/timber-art/tools")
from pngio import read_png
png, name, x0, y0 = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
d = open("ui/assets/doors/%s.bin" % name, "rb").read()
_, cf, _, w, h, _, _ = struct.unpack("<BBHHHHH", d[:12])
W, H, rows = read_png(png)
def c565(v):
    return ((v >> 11) & 31) * 255 / 31, ((v >> 5) & 63) * 255 / 63, (v & 31) * 255 / 31
matched = opaque = 0
step = 1 if cf == 0x14 else 7          # icons whole, backgrounds sampled
for y in range(0, h, step):
    for x in range(0, w, step):
        i = y * w + x
        a = d[12 + w * h * 2 + i] if cf == 0x14 else 255
        if a != 255 or not (0 <= x0 + x < W and 0 <= y0 + y < H):
            continue
        opaque += 1
        want = c565(struct.unpack_from("<H", d, 12 + i * 2)[0])
        got = rows[y0 + y][x0 + x][:3]
        if all(abs(got[k] - want[k]) <= 4 for k in range(3)):
            matched += 1
print(matched, opaque)
PY
}
# region_is <png> <art> <x0> <y0> <x1> <y1>: every sampled pixel of a region
# of the screen is the background art's own pixel there.
region_is() {
    python3 - "$@" <<'PY'
import struct, sys
sys.dont_write_bytecode = True
sys.path.insert(0, "docs/design/timber-art/tools")
from pngio import read_png
png, name = sys.argv[1], sys.argv[2]
x0, y0, x1, y1 = (int(v) for v in sys.argv[3:7])
d = open("ui/assets/doors/%s.bin" % name, "rb").read()
_, _, _, w, h, _, _ = struct.unpack("<BBHHHHH", d[:12])
W, H, rows = read_png(png)
ok = n = 0
for y in range(y0, y1, 5):
    for x in range(x0, x1, 5):
        v = struct.unpack_from("<H", d, 12 + (y * w + x) * 2)[0]
        want = (((v >> 11) & 31) * 255 / 31, ((v >> 5) & 63) * 255 / 63, (v & 31) * 255 / 31)
        n += 1
        ok += all(abs(rows[y][x][k] - want[k]) <= 4 for k in range(3))
print(1 if n and ok == n else 0, ok, n)
PY
}

# tile_art <png> <art-name> <x> <y>: how many of a door tile's pixels are
# drawn at (x, y) in the screenshot, as "<matched> <compared>". Every third
# pixel of the picture above its foot and inside its rounded corners: the
# name is written on the foot and the corners are the ground's.
tile_art() {
    python3 - "$@" <<'PY'
import struct, sys
sys.dont_write_bytecode = True
sys.path.insert(0, "docs/design/timber-art/tools")
from pngio import read_png
png, name, x0, y0 = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
try:
    d = open("ui/assets/doors/%s.bin" % name, "rb").read()
except OSError:
    print(0, 0)
    sys.exit(0)
_, cf, _, w, h, _, _ = struct.unpack("<BBHHHHH", d[:12])
W, H, rows = read_png(png)
matched = n = 0
for y in range(16, 150, 3):
    for x in range(16, w - 16, 3):
        if not (0 <= x0 + x < W and 0 <= y0 + y < H):
            continue
        v = struct.unpack_from("<H", d, 12 + (y * w + x) * 2)[0]
        want = (((v >> 11) & 31) * 255 / 31, ((v >> 5) & 63) * 255 / 63, (v & 31) * 255 / 31)
        n += 1
        matched += all(abs(rows[y0 + y][x0 + x][k] - want[k]) <= 4 for k in range(3))
print(matched, n, w, h)
PY
}
# ground_is <png> <theme> <mode> <x0> <y0> <x1> <y1>: every sampled pixel of
# a region is the theme's bg (docs/design/themes.json).
ground_is() {
    python3 - "$@" <<'PY'
import json, sys
sys.dont_write_bytecode = True
sys.path.insert(0, "docs/design/timber-art/tools")
from pngio import read_png
png, theme, mode = sys.argv[1:4]
x0, y0, x1, y1 = (int(v) for v in sys.argv[4:8])
bg = json.load(open("docs/design/themes.json", encoding="utf-8"))["themes"][theme]["modes"][mode]["bg"]
want = tuple(int(bg[i:i + 2], 16) for i in (1, 3, 5))
W, H, rows = read_png(png)
ok = n = 0
for y in range(y0, y1, 5):
    for x in range(x0, x1, 3):
        n += 1
        ok += all(abs(rows[y][x][k] - want[k]) <= 8 for k in range(3))   # RGB565's steps
print(1 if n and ok == n else 0, ok, n, bg)
PY
}

# ---- 1. unit tests built beside the shell -------------------------------------
for t in shell_lock_test pocketui_tile_test; do
    BIN=$(dirname "$SHELL_BIN")/$t
    if [ -x "$BIN" ]; then
        log=$("$BIN" 2>&1); rc=$?
        printf '%s\n' "$log" | grep -E '^FAIL|^[a-z_]+_test:'
        check "$t passes" "$([ "$rc" = 0 ] && echo 1 || echo 0)"
    else
        check "$t binary present ($BIN)" 0
    fi
done

# ---- 2. the path through the shell ----------------------------------------------
fresh
start_shell --rotation portrait
check "a cold start is locked" "$([ "$(field '["lock"]["locked"]')" = true ] && echo 1 || echo 0)"
check "and says why in the log" "$(yes_if grep -q 'lock: engaged (start)' "$POCKETOS_LOG_DIR/shell.log")"
shot "$OUT/p-lock.png"
set -- $(region_is "$OUT/p-lock.png" bg-lock-portrait 0 90 568 150)
check "the lock draws its photograph below the bar ($2 of $3 sampled pixels)" "${1:-0}"
check "while locked the shell is home: nothing opened" "$([ "$(field '["current"]')" = '"home"' ] && echo 1 || echo 0)"
held_locked=$(field '["art"]["bytes_held"]')
call shell.unlock
sleep 0.3
check "shell.unlock opens it at once" "$([ "$(field '["lock"]["locked"]')" = false ] && echo 1 || echo 0)"
shot "$OUT/p-home.png"
# Sampled in the left gutter, beside the wall (DS §69.2: 20 px margins),
# where nothing of the launcher is drawn: its own opaque ground, the theme's
# bg, not the photograph the shell keeps behind it.
set -- $(ground_is "$OUT/p-home.png" ice normal 0 150 18 1200)
check "the launcher's wall stands on its own ground, the theme's bg $4 ($2 of $3 sampled pixels in its left gutter)" "${1:-0}"
set -- $(region_is "$OUT/p-home.png" bg-home-portrait 0 150 18 1200)
check "which is not the home photograph ($2 of $3 sampled pixels are the photograph's)" "$([ "${1:-1}" = 0 ] && echo 1 || echo 0)"
held_open=$(field '["art"]["bytes_held"]')
check "opening released the lock's photograph ($held_locked -> $held_open bytes held)" \
    "$([ -n "$held_open" ] && [ "$held_open" -lt "$held_locked" ] && echo 1 || echo 0)"
for k in $(seq 1 20); do
    call shell.lock
    call shell.unlock
done
check "twenty lock/open rounds end open" "$([ "$(field '["lock"]["locked"]')" = false ] && echo 1 || echo 0)"
check "counted as twenty-one of each" \
    "$([ "$(field '["lock"]["engaged"]')" = 21 ] && [ "$(field '["lock"]["opened"]')" = 21 ] && echo 1 || echo 0)"
check "holding exactly the art it held before ($(field '["art"]["bytes_held"]') bytes)" \
    "$([ "$(field '["art"]["bytes_held"]')" = "$held_open" ] && echo 1 || echo 0)"
call shell.lock
call shell.unlock animate=true
check "an animated open is running" "$([ "$(field '["lock"]["opening"]')" = true ] && echo 1 || echo 0)"
sleep 1.5
check "and ends open" "$([ "$(field '["lock"]["locked"]')" = false ] && [ "$(field '["lock"]["opening"]')" = false ] && echo 1 || echo 0)"
check "having shown the open door (read its photograph)" \
    "$(yes_if grep -q 'art: bg-open-portrait' "$POCKETOS_LOG_DIR/shell.log")"
call shell.lock
"$POS" app start notes >/dev/null 2>&1
sleep 0.4
check "shell.open while locked opens the device and the app" \
    "$([ "$(field '["lock"]["locked"]')" = false ] && [ "$(field '["current"]')" = '"notes"' ] && echo 1 || echo 0)"
call shell.lock
"$POS" app home >/dev/null 2>&1
sleep 0.3
check "shell.home while locked opens the device at home" \
    "$([ "$(field '["lock"]["locked"]')" = false ] && [ "$(field '["current"]')" = '"home"' ] && echo 1 || echo 0)"
opened=0
for id in rift radio wave zabbix browser notes calendar clock calculator deskbuddy fleet radar timber solitaire \
          blackjack poker 2048 settings system terminal files camera recorder vision mp3 video photo; do
    "$POS" app start "$id" >/dev/null 2>&1 && sleep 0.4 &&
        [ "$(field '["current"]')" = "\"$id\"" ] && opened=$((opened + 1))
    "$POS" app home >/dev/null 2>&1; sleep 0.2
done
check "every one of the twenty-seven apps opens and comes home ($opened)" "$([ "$opened" = 27 ] && echo 1 || echo 0)"
check "and the shell is home again" "$([ "$(field '["current"]')" = '"home"' ] && echo 1 || echo 0)"
call shell.controls
sleep 0.3
check "shell.controls opens Controls" "$([ "$(field '["launcher"]["controls"]')" = true ] && echo 1 || echo 0)"
shot "$OUT/p-controls.png"
# Controls takes the launcher's place over the shell's home photograph.
set -- $(region_is "$OUT/p-controls.png" bg-home-portrait 0 150 24 1200)
check "Controls lies on the home photograph, as before ($2 of $3 sampled pixels in its left gutter)" "${1:-0}"
call shell.controls show=false
check "and show=false closes it" "$([ "$(field '["launcher"]["controls"]')" = false ] && echo 1 || echo 0)"
call shell.controls
"$POS" app start radio >/dev/null 2>&1; sleep 0.3
check "opening an app from Controls leaves Controls" "$([ "$(field '["launcher"]["controls"]')" = false ] && echo 1 || echo 0)"
"$POS" app home >/dev/null 2>&1; sleep 0.2
check "no fault logged on the way" "$(yes_if eval '! grep -qE " ERROR |assert" "$POCKETOS_LOG_DIR/shell.log" "$POCKETOS_LOG_DIR/run.log"')"
stop_shell

# ---- 3. the launcher's icons, both orientations ---------------------------------
for o in portrait landscape; do
    fresh
    start_shell --rotation "$o" --no-lock
    info > "$OUT/$o-info.json"
    shot "$OUT/$o-launcher.png"
    stop_shell
    python3 - "$OUT/$o-info.json" > "$OUT/$o-cells.txt" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
fold = d["display"]["height"]
for c in d["launcher"]["cells"]:
    # A cell below the fold is not on the screenshot; it is counted apart.
    if c["y"] + c["h"] > fold:
        print("below", c["id"], c["y"])
        continue
    print(c["id"], c["x"], c["y"], c["w"], c["h"])
print("apps", d["launcher"]["apps"], d["launcher"]["icons_art"], d["launcher"]["icons_fallback"],
      json.dumps(d["launcher"]["scrolls"]), len(d["apps"]), d["launcher"]["home_cells"],
      d["launcher"]["home_cells"] - d["launcher"]["folder_cells"])
PY
    set -- $(grep '^apps' "$OUT/$o-cells.txt")
    # DS §47: the favorites, Terminal, RIFT, Browser and Settings, and the
    # Apps, Utilities and Games folders - every other app is in a folder and
    # System is Settings' page - so neither orientation scrolls any more
    # (DS §31.3 keeps the right to: the layout grows rather than shortening
    # anything). The counts are the shell's own: every registered app is the
    # launcher's, and every place on its page is drawn from its art.
    check "$o: every registered app is the launcher's, every place on its page has its picture from the art, none is a drawn tile, no scroll ($2 of $6 apps, $3 pictures for $7 places, $4 drawn, scrolls $5)" \
        "$([ "$2" = "$6" ] && [ "$2" -gt 0 ] && [ "$3" = "$7" ] && [ "$4" = 0 ] && [ "$5" = false ] && echo 1 || echo 0)"
    app_cells=$8
    below=$(grep -c '^below ' "$OUT/$o-cells.txt")
    good=0
    while read -r id x y w h; do
        [ "$id" = apps ] && continue
        [ "$id" = below ] && continue
        # The essentials are heroes (258 wide), with the hero's picture.
        kind=tile; [ "$w" = 258 ] && kind=hero
        set -- $(tile_art "$OUT/$o-launcher.png" "$kind-$id" "$x" "$y")
        if [ "${1:-0}" = "${2:--1}" ] && [ "${2:-0}" -gt 2000 ] && [ "${3:-0}" = "$w" ] && [ "${4:-0}" = "$h" ]; then
            good=$((good + 1))
        else
            echo "     $o: $id $kind at ($x, $y): ${1:-0} of ${2:-0} pixels match, art ${3:-?} x ${4:-?} for a $w x $h cell"
        fi
        [ "$h" = 220 ] && { [ "$w" = 168 ] || [ "$w" = 258 ]; } || echo "     $o: $id cell $w x $h is not a door or a hero"
    done < "$OUT/$o-cells.txt"
    check "$o: every app's own picture is drawn in its tile, pixel for pixel, each tile a whole door or hero, none below the fold ($good of $app_cells)" \
        "$([ "$good" = "$app_cells" ] && [ "$below" = 0 ] && [ "$good" -ge 4 ] && echo 1 || echo 0)"
done

# ---- 4. no art installed --------------------------------------------------------
fresh
mkdir -p "$OUT/noart"
POCKETOS_ART_DIR="$OUT/noart" start_shell --rotation portrait
check "with no art the shell starts, locked" "$([ "$(field '["lock"]["locked"]')" = true ] && echo 1 || echo 0)"
check "and says it has no background" "$([ "$(field '["art"]["background"]')" = false ] && echo 1 || echo 0)"
check "every place is a drawn tile" \
    "$([ "$(field '["launcher"]["icons_fallback"]')" = "$(field '["launcher"]["home_cells"]')" ] &&
       [ "$(field '["launcher"]["icons_art"]')" = 0 ] && echo 1 || echo 0)"
shot "$OUT/noart-lock.png"
call shell.unlock
sleep 0.2
shot "$OUT/noart-home.png"
check "it still opens" "$([ "$(field '["lock"]["locked"]')" = false ] && echo 1 || echo 0)"
"$POS" app start clock >/dev/null 2>&1; sleep 0.3
check "and apps still open" "$([ "$(field '["current"]')" = '"clock"' ] && echo 1 || echo 0)"
check "the missing files are logged as warnings, not faults" \
    "$(yes_if eval 'grep -q "art: .*No such file" "$POCKETOS_LOG_DIR/shell.log" && ! grep -qE " ERROR |assert" "$POCKETOS_LOG_DIR/shell.log"')"
stop_shell
# One picture installed - RIFT's hero - and nothing else: that tile has its
# picture where shell.info puts it, every other place is a drawn tile on the
# theme's surface, and all of them are still whole doors.
fresh
mkdir -p "$OUT/oneart"
cp ui/assets/doors/hero-rift.bin "$OUT/oneart/"
POCKETOS_ART_DIR="$OUT/oneart" start_shell --rotation portrait --no-lock
shot "$OUT/oneart.png"
python3 - "$(info)" > "$OUT/one.txt" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
l = d["launcher"]
for c in l["cells"]:
    print(c["id"], c["x"], c["y"], c["w"], c["h"])
print("counts", l["icons_art"], l["icons_fallback"], l["home_cells"])
PY
set -- $(grep '^counts' "$OUT/one.txt")
check "with one picture installed, one place has its picture and the other six are drawn ($2 pictured, $3 drawn of $4)" \
    "$([ "$2" = 1 ] && [ "$3" = 6 ] && [ "$4" = 7 ] && echo 1 || echo 0)"
set -- $(grep '^rift ' "$OUT/one.txt")
set -- $(tile_art "$OUT/oneart.png" hero-rift "$2" "$3")
check "RIFT's hero is drawn in its tile ($1 of $2 pixels)" "$([ "${1:-0}" = "${2:--1}" ] && [ "${2:-0}" -gt 2000 ] && echo 1 || echo 0)"
set -- $(grep '^terminal ' "$OUT/one.txt")
set -- $(tile_art "$OUT/oneart.png" hero-rift "$2" "$3")
check "and Terminal's tile beside it is not RIFT's picture: a drawn tile, the same size ($1 of $2 pixels)" \
    "$([ "${1:-0}" -lt 200 ] && grep -q '^terminal [0-9]* [0-9]* 258 220$' "$OUT/one.txt" && echo 1 || echo 0)"
"$POS" app start terminal >/dev/null 2>&1; sleep 0.3
check "a drawn tile's app opens" "$([ "$(field '["current"]')" = '"terminal"' ] && echo 1 || echo 0)"
stop_shell

# ---- 5. restarts ------------------------------------------------------------------
# A rotation restarts the shell in place and is the same session: the lock
# comes back exactly as it was. Every check reads shell.info, so a shell that
# does not answer after a restart fails them rather than slipping through.
turn() { # <portrait|landscape>: ask for it and wait until the restarted shell shows it
    call shell.rotation mode="$1"
    for _ in $(seq 1 50); do
        [ "$(field '["display"]["orientation"]')" = "\"$1\"" ] && return 0
        sleep 0.2
    done
    return 1
}
restarts() { grep -c 'restarting in place' "$POCKETOS_LOG_DIR/shell.log" 2>/dev/null; true; }
locked_is() { [ "$(field '["lock"]["locked"]')" = "$1" ]; }

fresh
# Automatic with no keyboard: portrait. No --rotation here, or the restart
# (which keeps the arguments) would keep it.
start_shell
pid1=$SP
check "the session starts locked" "$(yes_if locked_is true)"
check "locked -> rotation: the shell restarts in place, landscape" \
    "$(turn landscape && kill -0 "$pid1" 2>/dev/null && [ "$(restarts)" = 1 ] && echo 1 || echo 0)"
check "and comes back locked, not on an open launcher" "$(yes_if locked_is true)"
check "the log says it locked again because it was locked" \
    "$(yes_if grep -q 'lock: engaged (rotation restart, locked before it)' "$POCKETOS_LOG_DIR/shell.log")"
ok=1
for o in portrait landscape portrait; do
    turn "$o" && locked_is true || ok=0
done
check "locked through three more restarts in a row ($(restarts) in all)" \
    "$([ "$ok" = 1 ] && [ "$(restarts)" = 4 ] && kill -0 "$pid1" 2>/dev/null && echo 1 || echo 0)"

call shell.unlock
check "shell.unlock opens it" "$(yes_if locked_is false)"
check "open -> rotation: comes back open, a rotation is not a new session" \
    "$(turn landscape && locked_is false && echo 1 || echo 0)"
check "the log says why it did not lock" "$(yes_if grep -q 'lock: not engaged at start (rotation restart)' "$POCKETOS_LOG_DIR/shell.log")"
ok=1
for o in portrait landscape; do
    turn "$o" && locked_is false || ok=0
done
check "open through repeated restarts ($(restarts) in all)" \
    "$([ "$ok" = 1 ] && [ "$(restarts)" = 7 ] && echo 1 || echo 0)"
call shell.lock
check "locked again by hand -> rotation: locked" \
    "$(locked_is true && turn portrait && locked_is true && echo 1 || echo 0)"
stop_shell
start_shell
check "a fresh start after that locks again" "$(yes_if locked_is true)"
stop_shell

# The restart keeps its argv, so the mark must decide before the arguments do:
# a bench shell started --no-lock and locked since stays locked when it turns.
fresh
start_shell --no-lock
check "--no-lock starts open" "$(yes_if locked_is false)"
call shell.lock
check "--no-lock, locked since -> rotation: still locked" \
    "$(turn landscape && locked_is true && echo 1 || echo 0)"
stop_shell

# A mark the shell does not understand - "1" is what builds before this one
# left - is no continuation it can vouch for: it starts as a cold start.
fresh
export DOORS_SHELL_RESUMED=1
start_shell
unset DOORS_SHELL_RESUMED
check "an old-style resume mark starts locked, as a cold start" "$(yes_if locked_is true)"
check "and says the mark was not understood" \
    "$(yes_if grep -q "resume mark '1' not understood" "$POCKETOS_LOG_DIR/shell.log")"
stop_shell
fresh
printf 'lock_screen=0\n' > "$POCKETOS_CONFIG_DIR/settings.conf"
start_shell
check "lock_screen=0 starts open" "$([ "$(field '["lock"]["locked"]')" = false ] && echo 1 || echo 0)"
stop_shell

if [ -n "${SHOTS_DIR:-}" ]; then
    mkdir -p "$SHOTS_DIR"
    cp "$OUT"/*.png "$SHOTS_DIR"/
fi
rm -rf "$OUT"
echo "doors_shell_test: $failed failure(s)"
exit $((failed > 0))
