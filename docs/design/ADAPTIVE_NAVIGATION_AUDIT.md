# Adaptive navigation: the application audit

The audit behind DS §68 (Amendment AY, proposed 2026-12-07): every app in the
shell's registry, in portrait (568 × 1232) and landscape (1232 × 568), as it
was on master `39d37076` and as it is on this branch. Simulator only; nothing
here was run on a unit.

## What was wrong, and where

One cause, in `ui/shell/shell.c` `app_open`: every app got the same 72 px
header row and the same body padding (24 px top, 20 px foot) in both
orientations, whatever the app was. In landscape that is 116 px of 568 before
the app draws anything. The status bar itself was already gone (DS §36); the
header was the last fixed row.

The shell already had two ways round it, each written by hand per app: an
app-drawn top row in landscape (`POCKETOS_HEADER_NONE_LANDSCAPE`: RIFT,
PacketShark, Video, each with its own back slab) and an app-requested whole
body (`pocketos_shell_set_fullscreen`: the card tables, Rotor Terror, Relay
Nine in play, Terminal's FOCUS, RetroAmp's picture - each with its own way
out). Neither could be had by declaration, and neither kept the shell's back
corner.

## What was added

Two declarations on the existing `header` field, resolved by the shell before
the app is created (`ui/shell/chrome.[ch]`), and the one back corner (DS §48)
in all of them:

- **INTEGRATED** (landscape): the header row carries the back corner and the
  app's own toolbar or tabs, built by the app in `pocketui_nav()->slot`.
- **IMMERSIVE** (landscape, or both): no header row, no body padding; the
  back corner floats over the body's top-left.

No new framework: the same `header` field, the same resolver file as the
status chrome, the same back slab built by one function for both places.

## How it was measured

- **Viewport**: the body's content box from `shell.info` (`chrome.header`),
  held to `chrome_nav_viewport()` by `tests/adaptive_nav_shell_test.sh`.
  Landscape: STANDARD 1192 × 452, INTEGRATED 1192 × 460, IMMERSIVE 1232 × 568
  (1132 × 544 clear of every corner square).
- **What the app did with it**: the size of the thing the app is for - a
  scope, a board row, a page - read from the app's own layout rule and
  checked against the capture.
- **Captures**: every app, both orientations, before and after
  (`docs/design/shots/adaptive-nav/`), compared pixel by pixel. An app marked
  *identical* differs from master only in the status cluster's clock digits
  or in content that is random or timed (a deal, a spinner, the free-space
  figure).

## The matrix

Previous navigation is the same in both orientations unless it says
otherwise. "STANDARD" is the shell's 72 px header.

| App | Previous navigation | Portrait | Landscape | Changes | Usable viewport, landscape | Validation (host) |
| --- | --- | --- | --- | --- | --- | --- |
| Radar | STANDARD | STANDARD | **IMMERSIVE** | declaration; frame starts beside the corner | body 1192 × 452 → 1232 × 568; scope 442 → 520 px (+38 % area; 520 is its frame-cost cap, DS §29 H1) | nav test, audit clean S/M/L, `radar_app_test`, `radar_shell_test`, `radar_lint`, captures |
| Fleet | STANDARD, back one level in app | STANDARD | **IMMERSIVE** | declaration; frame starts under the corner (the board and its two 280 px columns need the full width); status line in the band beside the corner | board rows 40 → 44 px (+10 %); side panels 434 → 474 px tall | nav test, audit clean S/M/L, `fleet_app_test`, `fleet_shell_test`, `fleet_lint`, captures (start, battle) |
| 2048 | STANDARD | STANDARD | **IMMERSIVE** | declaration; root pads itself, board beside the corner | tiles 100 → 121 px; board +46 % area | nav test, audit clean S/M/L, `g2048_app_test`, `g2048_shell_test`, captures |
| DeskBuddy | STANDARD | STANDARD | **IMMERSIVE** | declaration; root pads itself, face beside the corner | Pip's scene 452 → 544 px (+45 % area); settings list one row taller | nav test, audit clean S/M/L, `deskbuddy_app_test`, `deskbuddy_shell_test`, captures (Pip, settings) |
| RetroAmp | STANDARD; own bar in its picture view (`set_fullscreen`) | STANDARD | **IMMERSIVE**; picture view unchanged | declaration; name strip beside the corner, display under it | skin 1192 × 452 → 1232 × 568; visualiser and playlist 436 → 528 px tall | nav test, audit clean S/M/L, `mp3_shell_test` (runs `mp3_app_test`), captures |
| Clock | STANDARD | STANDARD | **INTEGRATED** | declaration; tab row built in the header slot; hidden with the main screen | face and panes 368 → 460 px tall (+25 %) | nav test, audit clean S/M/L, `clock_app_test`, `clock_shell_test`, captures |
| Browser | STANDARD | STANDARD | **INTEGRATED** | declaration; address bar built in the header slot | page 353 → 433 px tall (+23 %) | nav test, audit clean S/M/L, `browser_shell_test`, captures |
| Zabbix | STANDARD | STANDARD | **INTEGRATED** | declaration; tab strip built in the header slot | pages 72 px taller | nav test, audit clean S/M/L, `zabbix_shell_test`, captures |
| RIFT | STANDARD portrait; own top row with its own back slab in landscape | STANDARD | app's own row | none | already optimized (DS §37.2, §51) | nav test, identical |
| PacketShark | as RIFT | STANDARD | app's own row | none | already optimized (DS §59; its back reach was fixed on the unit) | nav test, identical |
| Video | as RIFT | STANDARD | app's own row | none | player already fills the display; see findings | nav test, identical |
| Solitaire | whole body, own chevron (`ui/cards`) | fullscreen | fullscreen | none | already the display | nav test, identical |
| Blackjack | as Solitaire | fullscreen | fullscreen | none | already the display | nav test, identical |
| Poker | as Solitaire; portrait only | fullscreen | (portrait only) | none | already the display | nav test (portrait), identical |
| Rotor Terror | whole body, own DOORS key | fullscreen | fullscreen | none | already the display | nav test, identical |
| Relay Nine | STANDARD on its menu; whole body in play | STANDARD | STANDARD menu, fullscreen in play | none | play already fills the display; the menu is three keys and fits | nav test, identical |
| Timber | STANDARD; portrait only | STANDARD | (portrait only) | none | portrait: 6 % of the height | nav test (portrait), identical |
| Terminal | STANDARD; FOCUS and landscape-with-keyboard take the whole display | STANDARD | STANDARD | none | FOCUS already gives the grid the display | nav test, identical |
| Wave | STANDARD | STANDARD | STANDARD | none | - | nav test, identical |
| Calculator | STANDARD | STANDARD | STANDARD | none | - | nav test, identical |
| Calendar | STANDARD | STANDARD | STANDARD | none | - | nav test, identical |
| Notes | STANDARD | STANDARD | STANDARD | none | - | nav test, identical |
| Files | STANDARD | STANDARD | STANDARD | none | - | nav test, identical |
| Recorder | STANDARD | STANDARD | STANDARD | none | - | nav test, identical |
| Radio | STANDARD | STANDARD | STANDARD | none | - | nav test, identical |
| Settings | STANDARD, back one level in app | STANDARD | STANDARD | none | - | nav test, identical |
| System | STANDARD, back to Settings | STANDARD | STANDARD | none | - | nav test, identical |
| Camera | STANDARD | STANDARD | STANDARD | none | deferred, see below | nav test, identical |
| Vision | STANDARD | STANDARD | STANDARD | none | deferred, see below | nav test, identical |
| Photo | STANDARD | STANDARD | STANDARD | none | deferred, see below | nav test, identical |
| Library | STANDARD | STANDARD | STANDARD | none | not in the default build; shares Browser's code and can take its declaration when it is built | not rendered |

Portrait: no app changed. The header is 72 of 1232 px there, every portrait
layout was accepted on the unit with it, and the captures are identical.

## Why the unchanged apps are unchanged

- **Settings, System** - the header is the page title (`pocketos_shell_set_title`)
  and its slab goes one page back. That is what a persistent header is for.
- **Wave** - the header's hint is MIC ON, on every tab. A state about the
  microphone stays where it is always in view. Its landscape layout was
  accepted on the unit in the WAVE redesign.
- **Terminal** - the grid's first line starts in the top-left, where a
  floating corner would cover output, and FOCUS already gives the grid the
  whole display (by itself in landscape with the touch keyboard up).
- **Calculator, Calendar** - both fit their landscape body with every key and
  day at 64 px or more and nothing scrolled or clipped. Neither has a row to
  integrate, and the keypad and the grid stand at the top-right, under the
  status cluster both apps show.
- **Notes, Files, Recorder, Radio** - lists and forms that scroll, with room
  to spare in landscape. Notes and Recorder use the hint for storage and
  device errors. Files' toolbar is a candidate for INTEGRATED; its right-hand
  detail panel would then start beside the cluster, which is a layout change
  of its own and was left out.
- **Camera, Vision, Photo** - a viewfinder would gain the most from
  IMMERSIVE (the preview would grow from about 785 × 442 to about 967 × 544),
  and for that reason were not touched: the preview's size is the size of
  the picture the camera helper sends, and what that costs on the K230 cannot
  be measured in the simulator. Next candidates, with a unit.
- **RIFT, PacketShark, Video** - already draw their own top row in landscape,
  accepted on the unit with their own back slabs.
- **The card tables, Rotor Terror, Relay Nine** - already the whole display
  with their own way out, by design of each game.
- **Timber, Poker** - portrait only.

## Findings left open

1. **Video's list in landscape** starts 62 px down: its full-display frame
   takes the 50 px corner squares off its top (the rule for a box in a
   column, DS §22.2). The same content would start at 12 px under the
   immersive rule. Left as it is because Video's layout was accepted with
   its player on the unit; it is the first candidate for INTEGRATED.
2. **Notes' empty-list glyph** draws as a missing-glyph box in the simulator
   on master as well. Not navigation; noted only because the captures show it.
3. **Files in landscape** is a candidate for INTEGRATED (above).

## Hardware validation still required

None was performed. DS §68.9 lists the gate: the floating corner under the
glass on each immersive app, accidental exits in play, content at the full
height between the corners, Radar's frame rate at a 520 px scope, RetroAmp's
visualiser at the larger size while playing, the integrated rows under a
finger, the display modes and text sizes, and rotation with one of the eight
open.
