# DS §65. Amendment AV — Calendar 2.0 [ACCEPTED — final]


**Accepted 2026-12-04, and final the same day.** The product owner accepted every decision in this section, first with visual quality, motion timing provisional pending Unit A. The combined build 62eb9531 (this section's pull request with its two companions, on master d85e058f) was installed on Unit A, and the owner then accepted the practical evaluation of Calendar, Calculator and Clock, which makes the provisional points final. What that evaluation did and did not cover is 65.9.

Section 65 of the Doors Design System (`POCKETOS-DS-v0.1.md`), kept in a
file of its own. It is one of three amendments proposed together - Calendar
2.0 (§65), Calculator 2.0 (§66) and Clock 2.0 (§67) - each with its own pull
request; three sections appended to the end of one file would conflict with
each other whatever order they merged in, so each lives beside the main
document and is pointed to from the section it amends. Folding them into the
main file once all three are in is a mechanical edit.

**Proposed 2026-12-04** with the Calendar 2.0 pull request. It amends §27
(Amendment K, Calendar in landscape): §27's rules stand - the shape chosen
from the body's size and never from the orientation, one set of objects built
once and shaped again when the body changes size, the corner clearance read
from the platform, nothing stored - and its measures are superseded by 65.2.
Nothing is renumbered. The app is described in `docs/apps/POCKETCALENDAR.md`.
What was validated, and what was not, is 65.6.

**Why.** Calendar was correct and looked administrative: forty-two grey
boxes, a line of text in a card, a button. Most of a 568 x 1232 AMOLED panel
was unused, and the things a month view is asked for most - which week is
this, how far off is that day, take me to March - were not there. This
amendment makes it a page, and says what that costs the system. Unlike Fleet
(§63) and Radar (§64) it has no palette of its own: it is a system utility
and wears the active theme.

## 65.1 The month as a page

- **No boxes.** Day numerals sit on the theme's ground; a cell is a touch
  target, not a slab. The pressed state is the system's (`SLAB_PRESSED`).
- **Today is a filled disc, the selected day a ring**, both circles in
  `accent_primary` centred in the cell, the ring outside the disc so one day
  can carry both. Today's numeral is `text_on_accent`. Shape, not only
  colour (§2): a disc and a ring differ in every theme and mode.
- **Every cell is a date.** Days of the neighbouring months fill the cells a
  month does not, in `text_muted`; a tap on one selects it and brings its
  month. Muted text carries no information that is not also in the numbers
  themselves (a 30 before a 1, a 1 after a 31).
- **The weekend is a band**, one `surface` rectangle behind Saturday and
  Sunday from the headings to the last week - not a colour on the numerals.
- **ISO 8601 week numbers** in a 32 px gutter down the left, in the META
  role at the current text size; the current week's in the accent.
- **The title** is the month in HERO_40 and the year in HERO_40 in the
  accent. It is a key (65.3).
- **The selected day, large**: its number in the 96 px display numerals
  (the environment's clock digits, in the theme's ink) beside its weekday
  (TITLE), month and year, "Week n - Day n" (CAPTION), a 4 px meter of the
  year, and its distance from today in the accent. Display numerals do not
  follow the text size (§46.4); everything else does.
- **Today** has three looks: disabled without a date (§9); at rest - the
  secondary key - while the screen is on today with today selected; and the
  one primary key on the screen when it is the way back.

Drawing: the disc, ring, band and week numbers are drawn by the month object
in its own draw callback, in theme tokens by name (`pos_theme_color`,
`pos_theme_watch`), from the record the numerals were painted from. Colours
put on single labels by name (`pos_obj_paint`, §61.2) are put again on
`pos_event_theme_changed`. No colour or font is named in the app
(`tests/style_lint.sh`). No new style role, token, font or shared code.

## 65.2 Measures

These supersede §27.2's.

| | Tall | Wide |
| --- | --- | --- |
| chosen when | otherwise | wider than tall, >= 1008 px across, >= 384 px tall |
| title row | 64 px; round keys 64 px | the same, in a 480 px side column |
| headings | 36 px | 24 px |
| weeks | 92 px, 4 px apart | sharing the height, >= 56 px, 4 px apart |
| cells | share the width behind the 32 px gutter: 66-67 px on the reference panel, never under 64 | about 90 px |
| panel | takes what is left; Today (64 px) at the foot | between the title and Today in the side column |
| too small | under 1000 px tall: the column at its own height, the frame scrolls | under either floor: tall |

A cell narrower than §27's 72 px is the cost of the week gutter. The floor is
§7's 64 px minimum target; the cell is 92 px tall instead of 72, so its area
is larger than before. Whether that holds under a thumb is a unit question
(65.6).

## 65.3 The month and year picker

A tap on the title covers the app's frame (never the shell's chrome) with a
year stepped by two round keys - 1900 to 2199, which is also where browsing
by any other means stops - twelve month keys and Close. A month goes there
and closes; the selection is untouched. Keys are slabs; the month on screen
is the primary fill. Three columns tall, four wide. Built once, hidden; not a
shell overlay and not a modal sheet of the system's.

## 65.4 Motion

One animation: on a month change the month object slides 28 px in from the
side the new month lies on and fades from 30 % to full, 160 ms, ease-out. The
content is already the new month's. Reduced motion (§12): none, the change is
immediate. This lifts §27's "no motion" for this one case; Calendar still has
no timer of its own.

## 65.5 The swipe

A horizontal swipe on the month is previous or next - LVGL's gesture, the
arrows' own step. It selects nothing. It is an addition to the arrows, never
the only way: every month is reachable by tap.

## 65.6 Validation

Host and simulator only.

- `cal_date_test` 197, `cal_view_test` 150, `calendar_lint.sh`, `cal_app_test`
  1,441, `calendar_shell_test.sh`, `style_lint.sh`: pass.
- Layout audit (§46.6) at Small, Medium and Large, both orientations: clean.
- Simulator captures in Normal, Night and Outdoor, in Ice, Brass and Slate,
  at Small and Large: `docs/design/shots/calendar2/`.
- Not run: the full `make test`; a riscv64 build; anything on a unit.

Open on hardware: the smaller-but-taller cells under a thumb; the swipe
threshold on the real touch controller; the page turn's frame rate and cost;
legibility of the muted days, the band and the mono-14 week numbers on the
AMOLED panel in all three modes.

## 65.7 Decided by the owner (2026-12-04: all accepted)

1. **Week numbers cost 6 px of cell width** (72 -> 66-67 px in portrait, in
   exchange for 92 px of height). Accept, or drop the gutter in portrait.
2. **A tap on a neighbouring month's day goes to it.** Before, those cells
   were blank and took no taps.
3. **One animation in an app that had none**, with reduced motion honoured.
4. **Amendments in files of their own** for this batch of three (above), to
   be folded into the main document after merge.

## 65.9 Unit A (2026-12-04)

Installed on Unit A as part of the combined build 62eb9531 (doors-shell
9fd2cd11..., pos-audio-effects a461d264..., Doors 0.5.0 SDK sysroot), replacing
889665cb, with a rollback in /root/rollback-utilities2 (not run). Unit B was not
changed.

- **Done by this project, recorded:** installation with checksums verified;
  a startup smoke test in which Calendar, Calculator and Clock - and Radar,
  Fleet, RetroAmp, WAVE, Terminal, RIFT and PacketShark - opened with no new
  shell errors and no helper left running; the effects service starting;
  captures of the three apps on the panel matching the simulator.
- **Done by the owner:** a practical evaluation of Calendar, Calculator and
  Clock on the unit, accepted. Its individual checks were not recorded item by
  item, so none of the hardware checks listed in the app document is claimed
  here as passed on its own.
- **Not done:** the full `make test`; frame rate, CPU and redraw-cost
  measurements; Unit B.
