# DS §66. Amendment AW — Calculator 2.0 [ACCEPTED — final]


**Accepted 2026-12-04, and final the same day.** The product owner accepted every decision in this section, first with visual quality, motion timing provisional pending Unit A. The combined build 62eb9531 (this section's pull request with its two companions, on master d85e058f) was installed on Unit A, and the owner then accepted the practical evaluation of Calendar, Calculator and Clock, which makes the provisional points final. What that evaluation did and did not cover is 66.9.

Section 66 of the Doors Design System (`POCKETOS-DS-v0.1.md`), kept in a
file of its own with §65 (Calendar 2.0) and §67 (Clock 2.0): three sections
appended to the end of one file by three pull requests would conflict with
each other, so each lives beside the main document and is pointed to from the
section it amends. Folding them in once all three are merged is mechanical.

**Proposed 2026-12-04** with the Calculator 2.0 pull request. It amends §22
(Amendment F, Calculator in landscape), which stands: the shape chosen from
the body's size, the two shapes and the short one, the keypad's rectangles,
the corner clearance from the platform, the objects built once. Nothing is
renumbered. The app is described in `docs/apps/POCKETCALCULATOR.md`. What was
validated, and what was not, is 66.7.

**Why.** The calculator was correct and plain: a bordered panel that was
mostly empty, a number at 48 px on a 1232 px screen, and nothing to do with a
result but read it. And two things people reach for on a pocket calculator -
percent, and the last few results - had been left out on purpose. This
amendment brings those two in, says exactly what percent means, and draws the
number the way an instrument would. It has no palette of its own: it wears
the active theme.

## 66.1 Scope: two additions, and where the line now is

The v0.0.10 scope excluded percent and any history. **Both exclusions are
lifted, and nothing else is.** Still out: memory keys, parentheses,
functions, anything scientific, graphing, unit and currency conversion,
settings, and any storage - `tests/calculator_lint.sh` holds each. No new
expression parser: percent is a property of an operand, resolved when the
operand is committed, and evaluation is the pass it always was.

**No copy.** Doors has no platform clipboard, so there is nothing to copy a
result to, and an app-private one would be a second, hidden store. Reuse is
the tape (66.3).

## 66.2 Percent

Normative; the doc's "Percent" section has the examples and
`tests/calc_engine_test.c` the cases.

1. `%` applies to the number being typed. Alone, or when the pending
   operator is × or ÷, the operand is the number over a hundred.
2. When the pending operator is + or −, the operand is that many hundredths
   of the value of the expression to the left of that operator, evaluated
   with `=`'s precedence.
3. The typed number keeps its `%` in the expression. It is complete: no
   further digit, point or `%`. Backspace removes the `%`.
4. On a result, and on a number recalled from the tape, there is no typed
   number to mark: `%` is applied at once (rules 1 and 2) and the number
   shown is the converted one.
5. `%` with no number typed does nothing. In the error state it clears the
   error and is not applied.
6. The hundred is removed as decimal places of the typed digits, so a typed
   percent is exact wherever a typed number is.

## 66.3 The tape

- Up to twenty results of this opening of the app, in memory only. Never
  written; gone when the app closes. Errors are not kept.
- Rows are keys of the touch minimum (64 px) across the display: the
  expression in the META role over the result in VALUE. A tap recalls the
  result at full precision as the number being entered.
- The calculation still shown on the two live lines is not repeated on the
  tape.
- Clear history is the tape's first row. No confirmation: nothing but this
  session's tape is lost, and nothing is stored.
- In the short shape (§22) the tape has no room and is not shown.

## 66.4 The number

- Drawn in the display numerals (the environment's clock digits) at 96 px
  when it fits, else 64 px, else the label's own HERO_48 - which also draws
  exponents and the words of an error. One line of 112 px in every case.
- The whole part is grouped in threes by a gap (14 px at 96, 9 px at 64). No
  separator character is drawn, so no locale is implied; the fraction is
  never grouped. Grouping is presentation only.
- The point is a drawn dot on the baseline; a `%` is HERO type in the accent.
- An error is words in `status_error` with a one-line hint. Colour is not
  alone: the words say it.
- Display numerals do not follow the text size (§46.4).

## 66.5 Keys and motion

- Twenty keys; `%` joins C and ⌫ in the top row, ± moves to the bottom left,
  and `0` is one column wide. `=` stays bottom right.
- Four kinds, each a different shape of key and not only a colour: digit
  (slab), operator (raised slab, accent sign), editing (outline), equals
  (primary). Keycap radius 18 px - a calculator's keys, where §7's 6 px is
  for controls in a form.
- Pressed is immediate. One animation: a result's two lines come up from
  40 % in 140 ms; none with reduced motion (§12).

## 66.6 Shared code

None changed. No new style role, token or font. Colours read by name in the
draw callback (`pos_theme_color`, `pos_theme_watch`) and put on single
objects (`pos_obj_paint`, §61.2), repainted on `pos_event_theme_changed`.

## 66.7 Validation

Host and simulator only.

- `calc_engine_test` 444 (every pre-existing case unchanged and passing),
  `calc_view_test` 237, `calc_history_test` 39, `calculator_lint.sh` 76,
  `calc_app_test` 522, `style_lint.sh`: pass.
- `calculator_shell_test.sh`: passes but for three launcher-count checks
  that fail identically on master.
- Layout audit (§46.6) at Small, Medium and Large, both orientations: clean.
- Simulator captures in Normal, Night and Outdoor, three themes, Large text:
  `docs/design/shots/calculator2/`.
- Not run: the full `make test`; anything on a unit.

Open on hardware: see the doc's Hardware section - the numerals and the
drawn point on the panel, the tape row under a thumb, the narrower `0`, the
key styles in Night and Outdoor, `%` on the physical keyboard.

## 66.8 Decided by the owner (2026-12-04: all accepted)

1. **Percent's meaning after + and −** is "of everything to its left"
   (66.2 rule 2) - the pocket-calculator convention, made exact about
   precedence. The alternative (always the number over a hundred) makes
   `200 + 15 %` come to 200.15.
2. **The history ends when the app is closed.** It could instead last until
   the shell restarts; that would keep results on screen for whoever opens
   the app next, and was not chosen.
3. **`0` is one column wide**, so that ± keeps a key of its own.
4. **No copy**, because there is no clipboard (66.1).
5. **Thousands grouped by a gap** in the main number only.

## 66.9 Unit A (2026-12-04)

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
