# PocketFleet

A tactical naval game for PocketOS: Battleship on the 568 x 1232 panel,
against the AI, or against another Doors device over the mesh. Multiplayer -
its protocol, its screens and its tests - is docs/apps/FLEET_MULTIPLAYER.md
(ADR-008, Proposed); this document is the game and the single-player app, and
everything it says holds for both.

Status: merged, landscape included (DS §28). **Fleet 2.0** - the start
screen, Quick Play, the sonar-room look, sound and the shorter multiplayer
journey - is described in the next section; DS §63 (**ACCEPTED**
2026-12-03, final after a round played by the owner on Unit A that day) is
its design record, and its §63.6 says what was validated on the host, what
on the unit, and what has not been checked - two units playing each other
first among it. The rules, the AI, the save formats and the multiplayer protocol are
what they were.

## Fleet 2.0

Fleet opens on a **start screen**, not on a form:

| Key | What one press does |
| --- | --- |
| RESUME BATTLE | only when an unfinished single-player match is waiting: back to it |
| QUICK PLAY | a battle, at once: Classic rules, Officer, your fleet set out at random, the board on screen and your shot to fire |
| MULTIPLAYER | the lobby - or straight back into a match in hand |
| CUSTOM GAME | the Command screen: choose the opponent's level, place the fleet yourself |
| SETTINGS | two keys: SOUND, and who sets out a multiplayer fleet (AUTO / MANUAL) |

**Quick Play is the same game every time.** Its terms are fixed and read from
nothing the player set before - the level Custom Game was left on is neither
used nor changed. It is the Deploy screen's own path with two presses taken
out: the fleet is set out by RANDOM's code from the same stream
(`fleet_screen_deploy_auto`), and the match is started and stored as CONFIRM
starts and stores it. A match is still reproduced by `(seed, difficulty,
actions)`.

**An unfinished match is never replaced by one press.** With one waiting,
RESUME stands first; QUICK PLAY's first press starts nothing - the key turns
to `REPLACE SAVED BATTLE?` and says the saved battle would be lost - and only
the same key again replaces it. Any other key disarms. Custom Game's DEPLOY
FLEET is held to the same rule (it used to replace silently).

**Back is one level.** The header's slab and the Back action go from a board,
the lobby, Custom Game or a result to the start screen, and only from the
start screen home (`.back`, `.back_slab_in_app`). Leaving a single-player
board settles the turn in flight, stores it, and offers the match as RESUME.
Leaving a multiplayer board goes to the lobby, where the match is resumed or
forfeited; the match plays on.

**The look** is Fleet's own (DS §63.2): a sonar room on a true black ground,
drawn from a palette of game inks (`pos_fleet_ink`, DS §61.1) that is the
same in every theme, lifted in Outdoor and dimmed in Night. Nothing is an
image file: the five hulls, a shot's flight, a splash, a blast, the reticle
and the scope are drawn by `ui/fleet_art.c` from a few rectangles, triangles
and lines, sized from the box they are given, so one ship is right on the
48 px board, the 51 x 40 one and the 20 px one. The board's geometry, the
tap path and both layouts are untouched: `fleet_grid.c` draws differently
and measures and hits exactly as before.

**What a board may show of the opponent is unchanged, and narrower than it
looks.** A square of the target board is drawn from what a shot at it was
told and nothing else. A hull is drawn there only for a ship that has been
sunk, and only when the reports leave no doubt which squares were hers -
in multiplayer `build_target()` attributes a hull only when it is
unambiguous, and where it is not, each known square carries a cross and no
silhouette is guessed. The water's light (the sweep's afterglow, the swell)
is worked out from a square's place, never its contents. A shot's picture
plays the same flight for a hit and a miss; the square shows its result when
the flight ends, and the sound is timed to that moment.

**Sound** (ten cues, `ui/fleet_sound.c`): a key, an invitation, your turn,
the reticle moving, a gun, a splash, a hit, a ship sunk, won, lost. Fleet
opens no audio device. The cues are ten new entries (17-26) in the
foreground effects service's bank (ADR-014, `core/audio_effects`), and the
service - the one owner of the hardware, with the system volume, the peak
ceiling and route recovery - plays them. What is Fleet's own is the
lifetime: the service is started when a cue is asked for and let go 2.5 s
after the last, so between turns the audio lock is free; a cue that cannot
sound (sound off, system muted, another app playing, no service on the
build, a slow start) is dropped at once, never queued for later and never
waited for. A device whose `pos-audio-effects` predates this build ignores
ids it does not know: Fleet is silent there, and nothing else changes.
Cues follow the match, not the packets: an invitation is announced once a
session id, a shot once a ply, the turn once it becomes yours - a frame sent
again or a resync replayed is heard as nothing. No microphone, no music.

**Multiplayer**, as a journey: MULTIPLAYER, tap a player, INVITE - and when
both are in, a battle. With FLEET · AUTO (the default; the key is on the
lobby beside INVITE and ACCEPT, and in SETTINGS) the fleet is set out from
fresh OS entropy and committed through `fleet_session_deploy()` exactly as
CONFIRM commits it; with FLEET · MANUAL the Deploy screen is shown as
before. Nobody is invited and nothing is accepted without a press. After a
match, REMATCH invites the same opponent - the same key - again: an ordinary
invitation under a new session id, theirs to accept. The protocol, the
commit/reveal, the saves and the airtime rules are untouched
(docs/apps/FLEET_MULTIPLAYER.md, "Fleet 2.0").

Kept in `$POCKETOS_STATE_DIR/fleet/prefs.v1` (text, `sound=0|1`,
`auto_deploy=0|1`): unreadable or absent is the defaults, and nothing in a
match depends on it.

Not done in 2.0, on purpose: music; a scrolling history of shots (the log
line still carries the last exchange); new modes, ranks or progress.

## Layers

```text
apps/fleet/engine/   rules, RNG, AI, save codec, save file. Pure C, no LVGL.
apps/fleet/ui/       view model (no LVGL), local widgets, grid, four screens.
apps/fleet/fleet_app.c   the shell app entry, screen ownership, navigation.
apps/fleet/net/      multiplayer protocol and match state machine. Pure C.
apps/fleet/link/     multiplayer session and links (mesh; virtual opponent).
apps/fleet/fleet_mp.c    multiplayer in the app: the timer, the steering.
```

The dependency runs one way: `fleet_app` → `ui/*` → `fleet_view` → `engine/*`.
The engine never calls up. It is built by the root `Makefile` so it is unit
tested natively, and again by `ui/shell/CMakeLists.txt` into the shell binary.

`tests/fleet_lint.sh` enforces the structure: the engine and the view model
contain no LVGL, `fleet_store.c` is the only file that touches the
filesystem, and `fleet_ai.[ch]` may not include `fleet_rules.h` or name
`struct fleet_board` / `struct fleet_game`.

## The no-cheat contract

The AI is handed its own shots and the results that were announced for them,
and nothing else. The hidden types are not visible in `fleet_ai.h`, so
reading the player's layout is impossible rather than discouraged.
`tests/fleet_ai_test.c` replays every game using only the announcements, with
no board present at all, and requires the shot sequence to match exactly.

Mean shots to clear the fleet, 300 games per level:
Recruit 95.4, Officer 69.5, Commander 51.3, Admiral 46.0.

## Determinism

A match is reproduced by `(seed, difficulty, the ordered list of player
actions)`. Two RNG streams are derived from the seed so the opponent's
decisions do not shift when the player uses auto-deploy. The save carries
both streams and the AI's record, so a resumed match makes exactly the
decisions it would have made.

## Layout

The four screens lay out in a frame that is exactly the body the shell gives
the app, and take their shape from that box's size alone — never from the
orientation, which `tests/fleet_lint.sh` enforces.

```text
TALL   portrait, 528 x 1060: the single column of v0.0.10, boards at 48 px
       cells, the frame scrolling what does not fit.
WIDE   landscape, 1192 x 386 once the foot clears the rounded corners: the
       board at the left, as tall as the height allows and as wide as the
       columns beside it can spare - 51 x 34 cells - the readout and your own
       waters beside it, and FIRE across the foot of both.
```

**Normal landscape Battle gameplay fits in one viewport and requires no
scrolling.** That is the rule the wide Battle screen is derived from, not a
property it happens to have: the board, the square aimed at, what firing would
do, what the last exchange did, your own waters, your fleet's state and FIRE
are all on the display at once, and nothing a turn needs is reached by
scrolling. Where something would not fit, the layout gives - a smaller own
board, a shorter panel - never a scrollbar. DS §28.6 states it;
`tests/fleet_lint.sh` refuses a Battle screen that turns scrolling on or
scrolls anything into view; and `tests/fleet_app_test.c` plays whole matches
out across the page, measuring the screen after every turn, in Normal and
Outdoor type and with both corner shapes.

Deploy may scroll, and does: setting a fleet out is a workflow with an end and
its roster wants the room. Portrait Battle scrolls too, as it has since
v0.0.10 - 528 px of width cannot hold a 48 px board and everything said about
it on one screen. Neither is what the rule is about.

The wide shape is taken when the box is wider than tall, a labelled board fits
it at no finer than `FLEET_CELL_MIN` (32 px), and what is left across it holds
two `FLEET_COL_MIN` (280 px) columns. `fleet_shape_is_wide()` and
`fleet_cell_for_height()` are that rule and nothing else, so a test can ask it
without building anything.

The board's geometry lives in `fleet_grid.c`: `fleet_grid_span_for()` turns a
cell size into the board's side and `fleet_grid_cell_for_span()` turns a side
back into the largest cell that fits. `fleet_grid_set_cell()` resizes a board
in place — one stored cell size drives the drawing and the tap conversion
alike, so a cell can never be drawn at one size and hit at another.

Objects are built once. A change of shape turns boxes, changes sizes and
resizes the boards; it creates and deletes nothing, so a match in progress
survives it untouched. On the unit that never happens — a change of
orientation restarts the shell and comes back on the launcher — but the
guarantee is what lets the same objects serve both shapes, and it is tested.

What stands beside the board, per screen, and what portrait gives up for it
(9 px on Command, 10 px at the foot of a scrolled stack): DS §28.

## Approved deviations

### D1 — dense grid touch target (approved by the product owner, 2026-09-05)

DS §7 requires a 64 px minimum touch target. Ten columns in the 528 px
content width give 48 px cells; 64 px would need 640 px. The approved
interaction is **aim-then-confirm**:

- a tap on the target grid only moves the crosshair, which is harmless and
  correctable;
- the shot is committed by the FIRE button, full width and 64 px tall, and
  by nothing else;
- FIRE is not armed unless the crosshair sits on a square that has not
  already been fired at.

The global 64 px rule is unchanged. On the Deploy screen a tap places the
selected ship directly: placing is reversible, and the irreversible action
there is CONFIRM DEPLOYMENT, which is again a 64 px button.

**Landscape (DS §28.2, approved by the product owner, 2026-09-18).** A row
across the page can never be more
than 38 px: the board is ten rows plus a caption gutter and nine gaps, and the
body is 386 px. D1's 48 px would need a 522 px body. A 34 x 34 cell was tried
and rejected as too small under a thumb, and the answer is not a bigger row,
because there is not one to be had. Instead:

- the cell grows on the axis that has room - the board takes what the two
  columns beside it can spare, up to half as wide again as it is tall, which
  on this panel is **51 x 34**: half as much again in area, and wider than the
  48 px the tall shape draws;
- a press reports the square under it and so does every moment of a drag, so
  the player lands anywhere on the board and slides, reading the square's name
  off the readout beside it;
- and four **one-square nudges**, each a full 64 px target, stand at the foot
  of the readout panel, so every square can be reached without touching the
  board at all. With no crosshair the first press starts in the middle. The
  panel's slack goes to the log line, so they are always on its content edge -
  a control whose position a thumb can learn, rather than one that moves when
  a line wraps.

That is what makes D1's premise true at this size. D1 permits a small target
because a mis-aim is *correctable*; a correction as hard as the original aim
is not a correction. The owner tried a 34 x 34 cell first and ruled it too
small under a thumb; he ruled the 51 x 34 cell with these two ways of aiming
**PASS** on build `0dd9ee1`. Nothing else about D1 changes - aiming still commits
nothing, and FIRE is still the only thing that fires. The mapping stays exact
on both axes and is tested at 48 x 48, 52 x 35 and 51 x 34, at the centre and
all four corners of all 100 cells.

### D2 — app-owned save file (approved by the product owner, 2026-09-05)

PocketOS has no `storage.*` service, and the shell's settings store is for
short non-secret preferences rather than game state. PocketFleet writes
`$POCKETOS_STATE_DIR/fleet/save.v1`, default
`/var/lib/pocketos/fleet/save.v1`, entirely inside `fleet_store.c`. That
`/var/lib` is writable on the K230 is DOCUMENTED from the Buildroot
defconfig and remains ASSUMED until hardware confirms it.

### D3 — no hero type on the Result screen (WITHDRAWN 2026-09-05)

Superseded by the platform: `POS_STYLE_HERO_40` exists, and the Result
heading uses it.

### D4 — disabled buttons are drawn as secondary (WITHDRAWN 2026-09-05)

Superseded by the platform: `POS_STYLE_BUTTON_DISABLED` exists, and
`fleet_button_set_enabled()` swaps the primary role for it.

### D5 — own hulls are outlined, not filled (SUPERSEDED by Fleet 2.0)

Fleet 2.0 draws a hull as a hull (DS §63.2): a steel rim on a dark deck,
which keeps the lit area low for the same reason. The text below is the
v0.0.10 record.

DS §9's segmented meter suggests a bright fill for an "on" block. A ship on
your own grid uses `surface_raised` with a 2 px `text_secondary` border
instead. `surface_raised` is one RGB565 step from `surface` (DS feasibility
H1), so fill alone does not separate a hull from water, and DS §1 limits
large lit areas on the AMOLED. The border does the work.

### D6 — `accent_secondary` is unused (SUPERSEDED by Fleet 2.0)

Fleet 2.0 uses no theme token on its boards at all; yours and theirs are the
inks `SONAR` and `FIRE`/`EMBER`. The text below is the v0.0.10 record.

DS caveat C6 says to keep it for two-series charts and not to invent uses.
PocketFleet does not use it. The two series on the grid are carried by
`radio_tx` and `radio_rx`, which the DS guarantees are distinct hues, never
green or red.

## Colour contract

Fleet's colours are its own inks (`enum pos_fleet_ink`, `ui/pocketui/
pos_theme.h`), written in the theme engine and nowhere else, so
`tests/style_lint.sh` holds in Fleet as everywhere. `tests/fleet_theme_test.c`
states every foreground/ground pair the boards, the art and the
`POS_STYLE_FLEET_` roles draw - 27 of them - and holds the palette to a floor
in Normal, Outdoor and Night. Worst ratios across the three modes (all in
Night, which is below AA by design, DS §13):

| Pair | Inks | Worst |
| --- | --- | --- |
| text on the ground | `TEXT` on `ABYSS` | 6.24 |
| quiet text and grid captions | `TEXT_DIM` on `ABYSS` | 3.39 |
| brass titles; ink on the brass key | `BRASS` / `ABYSS` | 4.76 |
| the reticle on open water | `SONAR` on `SEA` | 4.32 |
| a miss's ring on a spent square | `FOAM` on `DEEP` | 5.85 |
| a hit on open water | `FIRE` on `SEA` | 3.41 |
| a hull's rim on open water | `STEEL` on `SEA` | 3.54 |
| the cross on a wreck | `FLAME` on `EMBER_DIM` | 4.68 |
| open water against a spent square | `SEA` on `DEEP` | 1.06 |

The last row is deliberately near 1, as its predecessor was: a spent square
is told from open water by its ring and its point, never by its fill (DS §2).

Cell language, with a shape behind every colour:

| State | Ground | Mark |
| --- | --- | --- |
| open water | `SEA`, lit a little by the sweep and the swell | - |
| aimed | tinted | four brackets, a centre cross, hairlines along its row and column, its column letter and row number lit on the board's edge |
| spent, nothing there | `DEEP` | a ring and a point |
| a hit (yours or theirs) | ember-tinted | a four-pointed burst, burning |
| a ship sunk | dark ember | a cross on each of her squares, over her wreck where her whole hull is known |
| your ship, afloat | water | her hull: steel rim, dark deck, her own fittings |
| your ship, sunk | dark | her hull gone dark, crossed |

Yours is teal (`SONAR`) and theirs is fire throughout - the frame of the
board the turn is about, the readout's caption, the reticle - and each is
also said in words: `YOUR TURN` / `ENEMY TURN`.

## Persistence behaviour

- The match is stored after every resolved turn and as soon as a deployment
  is confirmed.
- A finished match clears the slot, so Resume only ever offers an engagement
  that can still be played. Starting a new one supersedes the old.
- An absent, unreadable, damaged or rules-impossible save means there is
  nothing to resume: the app opens on a fresh match and logs a warning. The
  file is left in place rather than deleted, matching the settings store's
  fallback policy.
- The first failed write switches persistence off for the session rather
  than retrying every turn. The Command screen then says the engagement
  lasts for the session only, in `status_warn`: the game plays perfectly
  well without persistence, only Resume is gone.
- Writes are atomic (temp file, fsync, rename), so a power loss leaves
  either the previous save or the new one.
- The save holds a board layout and a shot history. Nothing in it is secret.
  Its FNV-1a checksum detects accidental corruption and is not a
  cryptographic digest; the rules validation, not the checksum, is what
  keeps an impossible match out of the game.

## Motion

| Event | Motion | Timing |
| --- | --- | --- |
| a board on show | one timer a board: the sweep, the fires, the reticle's breath, a slow swell | 66 ms a step; the sweep 5°, ~4.8 s a turn |
| a shot | a ring closes on the square, then a splash or a blast; a ship going down takes a blast on each known square in turn | 240 ms flight, 620 ms impact, 90 ms a square |
| a shot with no answer yet (multiplayer) | the ring stays on the square, closing again and again | until the report, 8 s at most |
| the opponent replies (single player) | paced after your own result | 900 ms |
| the last shot of a match | seen to land before Result | 1250 ms |
| the start screen | the scope's sweep, while it is the screen on show | 66 ms |
| the lobby | pulses along the link picture | the multiplayer tick, 100 ms |

Nothing blocks: every pause is a timer, taps keep moving the reticle, and
FIRE is simply not armed while the enemy is firing. Leaving the screen or
closing the app settles a pending reply at once, so a turn is never left
half played. Only the board is invalidated, never the screen; a board not on
show has no timer at all. Multiplayer's packets are pumped by their own
timer and wait for none of this.

With reduced motion there is no sweep, no flight, no blast and no pause: the
whole exchange is one instant state change (DS §12), a sound lands with the
change rather than 240 ms after it, and the start screen and the link
picture are still. The preference comes from the platform accessor
`pocketos_shell_reduced_motion()`, read once when the app opens.

The grids are registered with `pos_theme_watch()`, so the theme engine
repaints them on a mode change; a custom-drawn object is not covered by
`lv_obj_report_style_change`. The app falls back to subscribing to
`pos_event_theme_changed()` itself if the engine's watch table is full,
which is the contract that function documents.

## Development aid

`POCKETFLEET_SCREEN=command|deploy|battle|battle_paced|result|defeat|quick`
opens the app on that screen from a fixed seed (`quick` calls Quick Play
itself; `defeat` is the other ending; unset, it is the start screen), so the simulator can render each one for
review the way the shell's own `--screenshot` does. It is inert unless set.
`battle_paced` takes a shot through the FIRE path so a headless run
exercises the paced reply and its teardown.

## Screenshots

Fleet 2.0, both orientations: `docs/design/shots/fleet2/<screen>-<portrait|
landscape>.png` - start, Quick Play, Custom Game, deploy, battle, result,
defeat, lobby, an invitation, multiplayer battle, waiting, result and chat.
The pictures under `docs/design/shots/fleet-*.png` are of v0.0.10 - v0.5 and
are kept as the record of that design.

Regenerate one with:

```bash
POCKETFLEET_SCREEN=battle pocketos-shell --open fleet --rotation landscape \
    --screenshot docs/design/shots/fleet2/battle-landscape.png --exit-after-ms 900
```

## Tests

| Test | Covers |
| --- | --- |
| `tests/fleet_rng_test` | reproducibility, zero-seed guard, unbiased draws |
| `tests/fleet_rules_test` | deployment, firing, turn order, win, determinism |
| `tests/fleet_ai_test` | no-cheat replay, legality, termination, strategy, strength order |
| `tests/fleet_save_test` | codec round trips, impossible saves, resume equivalence, the file |
| `tests/fleet_theme_test` | the colour contract above: Fleet's inks, 27 pairs by three modes |
| `tests/fleet_compat_e2e_test.sh` | not in `make test`: the Fleet 2.0 app against `fleet_lan_player` built from another tree (master), over two real peerds - invitation both ways, automatic deployment, whole matches, REMATCH. Run 2026-12-03 against master `f2343cd9`: 29 checks, no failure |
| `make fleet-sound-test` | the sound client against the real effects service on ALSA null: started for a cue, a held cue sent when due, dropped at once while the audio is another's, the session and the lock let go when quiet, nothing started while muted, covered or off, recovery after a kill, no child left |
| `tests/fleet_lint.sh` | the structural rules |
| `tests/fleet_shell_test.sh` | persistence and pacing in the running shell, and every screen rendered in landscape |
| `tests/fleet_app_test` | the app under a real pointer device: the shape rule, all four screens in both shapes, every cell of the board hit at its centre and its four corners at three sizes, the gaps and the gutter, aim-then-confirm, and the display turned under a match in progress |

`tests/fleet_app_test` also holds Fleet 2.0 (its section 9): the start screen
whole in view in both shapes with every key a finger's size; one press of
QUICK PLAY to a stored, playable Officer match whatever Custom Game was left
on; a turn played on it; Back to the start screen and RESUME offered;
QUICK PLAY and DEPLOY FLEET over an unfinished match arming and starting
nothing, RESUME continuing the same match, the second press replacing it;
the two settings stored and read back; multiplayer from MULTIPLAYER to a
battle with one INVITE, the Deploy screen never shown and the fleet
committed through the session, twice with two different fleets; an
invitation shown, never accepted for the player, announced once however
often the host repeats it; one report sounded a ply and none again when the
match is looked at or resynced; REMATCH inviting the same key under a new
session. The sections before it are the v0.5 app's, entered through CUSTOM
GAME with the fleet placed by hand, and pass unchanged in what they check.

## Navigation in landscape (DS §68, proposed)

Immersive: no header row and no body padding. The board and its two 280 px columns need the
whole width, so the frame starts under the shell's back corner rather than beside it, and the
band beside the corner carries the status line the header carried (the level and the turn, or
where a multiplayer match stands). Board rows are 44 px where they were 40.
Portrait keeps the shell's header. Simulator only; the hardware gate is DS §68.9.
