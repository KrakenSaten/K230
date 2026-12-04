# PocketCalculator

A simple calculator: the four operations with ordinary precedence, percent,
a decimal point, +/−, backspace and clear, with a tape of this session's
results. It computes and forgets - nothing is stored, nothing is sent
anywhere, and there is no clock in it.

Status: **Calculator 2.0** (DS §66, `docs/design/DS-66-CALCULATOR-2.md`,
ACCEPTED, final) - host and simulator validated; **installed on Unit A as
part of the combined build 62eb9531, and the owner's practical evaluation
accepted (2026-12-04)**, with the hardware checks under Hardware not recorded
individually. It adds
percent and a session history to the scope approved for v0.0.10, redraws the
display and restyles the keypad. The engine's rules for the four operations,
its precision, its formatting, its errors and the keyboard map are the ones
that shipped (unit A smoke 2026-09-13, landscape gate 2026-09-16, end of this
page), and their tests are unchanged and still pass.

## What it is

One screen.

- **A display** with the number at its foot, large: 96 px display numerals
  with the thousands set a sliver apart (`1 234 567`), stepping down to 64 px
  for a longer number and to the 48 px it always had for the longest, for an
  exponent and for the words of an error. Grouping is how the number is
  drawn, never what it is: the expression, the tape and every test read it
  ungrouped.
- **The expression** above it (`12 + 3 ×`, `200 + 15% =`).
- **The tape** above that: the calculations of this opening of the app,
  newest nearest the number. Each row is a key that brings its result back
  (History, below).
- **A keypad** of twenty keys, four columns by five rows:

  ```
  C    ⌫    %    ÷
  7    8    9    ×
  4    5    6    −
  1    2    3    +
  ±    0    .    =
  ```

  `%` took ±'s place in the top row and ± took half of the old two-wide `0`,
  so every key is one column wide and `=` is where it was.

It is fully usable by touch alone and by keyboard alone, and the two can be
mixed within one calculation. In portrait the display is above the keypad; in
landscape it is beside it (Layout, below).

## What it deliberately is not

Not scientific. There are no memory keys, no parentheses, no square root or
other functions, no unit or currency conversion, no graphing, no
repeated-equals constant operation, and no settings. **There is no copy:**
Doors has no platform clipboard to copy to, and the calculator does not
invent one - a result is reused from the tape instead.
`tests/calculator_lint.sh` fails the build if a scientific action, a store, a
clock, file or network I/O, a keyboard, a clipboard, a timer or a second
animation appears under `apps/calculator/`.

Percent and the history were outside the scope approved for v0.0.10 ("no
percent (omitted by the product owner) ... no history or tape"). Calculator
2.0 brings in exactly those two, at the owner's request; DS §66 records the
change.

## The rules

The model is **B: normal operator precedence**, decided by the lead engineer.
Every rule below is pinned by a test in `tests/calc_engine_test.c` unless
stated otherwise.

### Precedence

- × and ÷ bind tighter than + and −. Operators of equal precedence evaluate
  left to right: `2 + 3 × 4 = 14`, `10 − 4 ÷ 2 = 8`, `2 × 3 + 4 × 5 = 26`,
  `8 ÷ 4 ÷ 2 = 1`, `7 − 2 − 1 = 4`.
- Nothing is evaluated before `=`. The expression is kept whole and shown on
  the upper line, and `=` evaluates it in one pass.

### Operators

- An operator commits the current entry as an operand and appears on the
  expression line after it.
- **An operator straight after another operator replaces it**; there is never
  an empty operand. `5 + × 3 =` is `5 × 3 = 15`.
- **An operator pressed first, with nothing typed, uses 0** as the first
  operand: `− 5 =` is `0 − 5 = −5`.

### The entry

- **At most 12 digits.** A zero standing alone in front of the point (`0.5`)
  is not counted; every other digit is, zeros after the point included,
  because each takes a column of the display. Further digits are ignored.
  The longest entry is `-0.123456789012`, 15 characters.
- **Leading zeros collapse**: `0` then `0` stays `0`; `0` then `5` becomes `5`.
- **`.` on an empty entry gives `0.`**, and a second `.` in the same number
  is ignored.
- **Backspace** removes the last character. Removing the last digit returns
  to the empty entry, shown as `0` - which is where the user was before the
  first digit, so an operator pressed next replaces the previous operator as
  it would have then (`5 + 3 ⌫ × 2 =` is `5 × 2`). A minus sign left in
  front of nothing but zeros is dropped (`-0.05 ⌫` is `0.0`).
- **Backspace on an empty entry does nothing**; in particular it never
  deletes the operator before it.
- **+/−** toggles the sign of the entry. On the empty entry, on `0`, or on a
  number that is all zeros (`0.00`) it does nothing: there is no `-0`. To
  enter a negative number after an operator, type it and then press +/−
  (`3 × 2 ± =` is `3 × -2 = -6`).
- **Clear** resets everything. There is no separate clear-entry.

### Equals

- `=` evaluates the whole expression and shows the result; the expression line
  then shows the evaluated expression followed by ` =`.
- **An operator with nothing after it is dropped**: `5 + =` shows `5`, with
  `5 =` above it.
- **`=` with nothing typed at all does nothing.**
- **Repeated `=` is not supported**: a second `=` straight after a result
  changes nothing at all, not a byte of the engine's state (tested with
  `memcmp`).

### After a result

- **A digit or `.` starts a new calculation**; the expression line clears.
- **An operator continues with the result as the first operand**
  (`2 + 3 = × 4 =` is `5 × 4 = 20`). The result is carried at full double
  precision and shown on the expression line rounded, so `1 ÷ 3 = × 3 =` is
  `1`, with `0.333333333333 × 3 =` above it.
- **Backspace does nothing to a result.** (The alternative, clearing it, was
  rejected: a result is not typing, and one stray backspace should not lose
  it.)
- **+/− negates the result in place**, and the expression line clears,
  because the expression above no longer produced the number below it. On a
  zero result it does nothing.

### Percent

`%` belongs to the number being typed, and means exactly this:

| Where | Meaning | Examples |
| --- | --- | --- |
| alone, or after × or ÷ | the number over a hundred | `50 % = 0.5`, `200 × 15 % = 30`, `200 ÷ 25 % = 800` |
| after + or − | that many hundredths **of everything to its left** | `200 + 15 % = 230`, `200 − 15 % = 170` |

- "Everything to its left" is the expression before the pending + or −,
  evaluated with the same precedence as `=`: `50 + 50 × 2 + 10 % = 165`,
  because 10 % of 150 is 15. After × or ÷ the pending operator is that one,
  whatever came earlier: `100 + 200 × 10 % = 120`.
- Each percent takes its own left: `100 + 10 % + 10 % = 121`.
- The typed number keeps its `%` on the expression line - `200 + 15% =` - so
  the line still says what was asked. On the main line it is `15%`, the sign
  in the accent.
- After `%` the number is complete: digits, the point and a second `%` are
  ignored. Backspace takes the `%` off and the number can be typed on. ±
  still turns it (`-15%`).
- `%` with nothing typed - a cleared calculator, or straight after an
  operator - does nothing.
- **On a result** there is no typed number to mark, so `%` is applied at
  once: the result becomes its hundredth and the expression line is cleared,
  as it is when ± changes a result. `6 × 7 = %` shows `0.42`. The same goes
  for a number brought back from the tape, which is converted where it
  stands (after + or −, to hundredths of everything to its left).
- Out of an error `%` clears it like any other key, and is not applied.
- **Exactly.** The hundred comes off as two more decimal places of the typed
  digits, not as a division of a rounded double: `15 %` is 15/100 in one
  correctly rounded step, and `15 %` of 200 is 3000/100, exactly 30.
  `19.99 + 25 % = 24.9875`, `1.1 × 10 % = 0.11`, `7 % × 7 % = 0.0049`.
- A percent that makes a divisor zero is the division by zero it always was:
  `5 ÷ 0 % =`.

### Arithmetic and what is shown

Numbers are IEEE 754 doubles. What reaches the display is decimal, by one
rule, in `calc_format_number()`:

- **Rounded to 12 significant digits, trailing zeros removed, never `-0`.**
  `0.1 + 0.2` shows `0.3`, `1 ÷ 3` shows `0.333333333333`, `2 ÷ 3` shows
  `0.666666666667`, `2.5 × 2` shows `5`.
- **Plain notation** while the rounded value is below 10^12 and its plain
  form, without a sign, is at most 15 characters: `123456789012`,
  `0.0000000000001`, `0.0333333333333`. The sign is left out of that test so
  a number and its negation are always written in the same notation.
- **Scientific notation** otherwise, as compactly as possible: mantissa, `e`,
  exponent, with no `+`, no leading zeros in the exponent, and no trailing
  zeros in the mantissa - `1e12`, `9.99999999998e23`, `3.33333333333e-3`,
  `1e-15`. The whole string is at most **16 characters including the sign**,
  so a negative mantissa gives up a digit and is rounded again to what fits:
  `-1.2345678901e14`, `-3.3333333333e-3`.
- **Cancellation.** `0.1 + 0.2` is 0.30000000000000004 in binary. Rounded for
  the display that is `0.3` - but `0.1 + 0.2 − 0.3` would leave 5.5e-17 and
  show it faithfully as noise. So every + and − is rounded to 15 significant
  digits at the scale of its larger operand, which is below anything the
  display shows and above the error a double carries; what is removed are
  exactly the digits a double never had. `0.1 + 0.2 − 0.3`, `0.3 − 0.1 − 0.2`
  and `1.1 × 1.1 − 1.21` are all `0`; `1 + 0.000000000001 − 1` is
  `0.000000000001`.
- **No locale.** Entries are read as an exact integer scaled by an exact power
  of ten, and results are decomposed from `%e` reading only the digits and the
  exponent. Neither `strtod` nor `%f`/`%g` is used (the lint checks), so a C
  library with a decimal comma cannot change the display.

### Errors

| State | Main line | Expression line |
| --- | --- | --- |
| Division by zero | `Can't divide by 0` | the expression, with ` =` |
| Overflow | `Overflow` | the expression, with ` =` |

- **Division by zero** is looked for before anything is computed, so it is
  reported even when an earlier part of the same expression would have
  overflowed: it is the mistake the user can see and fix.
- **Overflow** is any non-finite value on the way, or a result that rounds to
  1e100 or more. One edge follows from the width rule: `9.99999999999e99`
  fits in 16 characters, but its negation has room for 11 digits, rounds to
  1e100, and so +/− on it is an overflow.
- **Underflow**: a result that rounds below 1e-99 is shown as `0` and carried
  on as exactly 0, never as an invisible remainder.
- **In the error state every key leaves the error.** A digit or `.` then
  starts a new entry; an operator, `=`, +/− and backspace do not take effect,
  and the calculator is simply back at `0` (an operator is not applied to a 0
  the user never typed). Clear and Esc clear, as always.
- The message is drawn in the same hero role and colour as a number. Its words
  carry the meaning (DS §2), and Night mode's `status_error` is below the
  contrast the main readout needs (DS §13).

### Limits

- **32 operands** in one expression. An operator that would start a 33rd is
  ignored; the 32nd operand can still be typed and evaluated, and an operator
  straight after the 31st can still be replaced.
- The expression line's text is at most 32 numbers, 31 operators and ` =`
  (`CALC_EXPRESSION_MAX`, 704 bytes). When it is wider than the panel it is
  **cut from the left with a leading ellipsis**, at a space so it never begins
  with half a number (`calc_view_fit_left`), and it is fitted again when a
  theme or mode change changes its font.

## History

The tape of a desk calculator, not a record of the user.

- **What is kept:** each calculation that came to a number, as its
  expression and its result. An error is not a result and is not kept.
- **Bounded:** twenty. The twenty-first drops the oldest. A fixed ring inside
  the app's own state; nothing is allocated for it.
- **Session-local:** it lives for one opening of the app. Closing the app
  forgets it with the calculation, as before; nothing is written anywhere,
  and `calc_app_test` and `calculator_shell_test.sh` still check that not a
  byte reaches the state, config or runtime directories.
- **Shown** above the expression, newest nearest the number, scrolling when
  there are more than fit. The calculation still on the two lines below is
  not repeated on the tape; it appears there when the lines move on.
- **Reuse:** a row is a key (64 px, the width of the display). A tap brings
  its result back as the number being entered - at its full precision, not
  the twelve digits it was shown with (`1 ÷ 3`, brought back and tripled, is
  1) - wherever a typed number would go: as the next operand after an
  operator, replacing whatever was being typed, or as a new calculation after
  a result or an error. A number brought back is not typing: a digit or the
  point replaces it, backspace removes it whole, ± and `%` act on it.
- **Clear history** is the row at the head of the tape. It forgets the tape
  and leaves the calculation in hand alone.
- A row takes no focus, so typing after tapping one still arrives.

## Keyboard

Through the one logical key stream (DS §17.4): every key the stream delivers
goes through `calc_view_action_for_key()` into the same `calc_apply()` a tap
reaches. Nothing in the app asks which source a key came from.

| Key | Action |
| --- | --- |
| `0`–`9` | digit |
| `.` or `,` | decimal point |
| `+` | add |
| `-` | subtract |
| `*`, `x` or `X` | multiply |
| `/` | divide |
| `=` or Enter (`LV_KEY_ENTER`) | equals |
| Backspace (`LV_KEY_BACKSPACE`) | backspace |
| Esc (`LV_KEY_ESC`), `c` or `C` | clear |
| **`n` or `N`** | **+/− (negate)** |
| `%` | percent |

`n` was chosen for +/− because it names the operation (negate), sits on every
layout, and is not an arithmetic character that could be typed meaning
something else. Every other key is ignored silently - letters, the space, `&`,
the arrows, Home/End, Delete, and the typographic `×`, `÷` and `−` themselves.
Next and Prev (`LV_KEY_NEXT`, which the physical keyboard's Tab sends, and
`LV_KEY_PREV`) leave the focus where it is, because the display is the only
focusable object.

The view names LVGL's Enter, Esc and Backspace by number (10, 27, 8) so that
the whole map is tested without LVGL; `calc_app.c` asserts at compile time that
they still equal `LV_KEY_ENTER`, `LV_KEY_ESC` and `LV_KEY_BACKSPACE`.

**Focus.** The display panel is the single object in the shell's focus group
and is focused for the app's whole life. The keypad's buttons have
`LV_OBJ_FLAG_CLICK_FOCUSABLE` cleared, so a tap never moves focus off the
display and typing after tapping still arrives. No focus ring is drawn on the
display: a ring that is always on says nothing. No touch keyboard is shown or
requested - the keypad is the input.

Backspace on the keypad does not auto-repeat when held. A physical keyboard's
repeat, which belongs to its driver, arrives as repeated keys and works.

## Architecture

Four files and a header, split so that everything that decides anything is
pure and tested, and what is left is a screen.

| File | What it is |
| --- | --- |
| `apps/calculator/calc_engine.c/.h` | The state machine (entry, result, error), precedence evaluation, percent, bringing a result back (`calc_recall`), the cancellation rounding and `calc_format_number()`. No LVGL, no I/O, no clock. |
| `apps/calculator/calc_view.c/.h` | Key code → action, the two display strings, the operator glyphs, the number as glyphs with its thousands marked, the keypad table and its labels, and fitting a long line from the left. No LVGL. |
| `apps/calculator/calc_history.c/.h` | The tape: a ring of twenty. No LVGL, no I/O, no allocation. |
| `apps/calculator/calc_app.c` | LVGL: the display and its drawing, the tape, the twenty keys, the key sink. `.tick` is `NULL`. |
| `apps/calculator/calc_app.h` | What a test may ask the screen: how the number was drawn, how much the tape holds. |

The launcher entry is `app_calculator` (`id` `calculator`, name
`Calculator`), registered in `ui/shell/shell.c` straight after Calendar. The
launcher grid gained a fifth row for it (below).

**Icon.** `LV_SYMBOL_PLUS`, a placeholder until the DS §11 icon set exists:
LVGL's symbol font has no calculator, and the plus sign is the nearest
arithmetic glyph in it. `LV_SYMBOL_KEYBOARD` was the other candidate and was
passed over because PocketOS has both a touch and a physical keyboard, and a
keyboard on the launcher would read as either.

## Look

Calculator 2.0 (DS §66). The active theme's tokens only: every theme,
Standard, Night and Outdoor, and the text size all apply
(`tests/style_lint.sh`).

- **The display has no frame.** The number sits on the theme's ground, flush
  right over the keypad's edge, in the display numerals - the environment's
  clock digits, which hold digits and the minus and nothing else. So a plain
  number is set glyph by glyph: the point drawn as a dot, the thousands a
  sliver apart, a `%` in the accent. Which glyph is what, and where the
  groups part, is `calc_view_number_glyphs()`, pure and unit-tested; the app
  only places them. The label keeps the text and its own hero-48, which draws
  whatever the numerals cannot: a number too long for either size, an
  exponent, the words of an error. The number's line is 112 px whatever is in
  it, so nothing moves when the size steps. Display numerals do not follow
  the text size (DS §46.4); the expression and the tape do.
- **Errors** are said in words in the `status_error` colour, with "Any key
  starts again" beneath and the expression that caused it above.
- **Keys**, four kinds told apart by more than colour: a digit is a filled
  slab; an operator a raised slab with its sign in the accent; an editing key
  (C, ⌫, %, ±) an outline with no fill; and **`=` is the primary button**,
  the one accent fill on the screen (DS §1). Keycaps have an 18 px radius.
  Pressed is `POS_STYLE_SLAB_PRESSED` or `POS_STYLE_BUTTON_PRIMARY_PRESSED`,
  applied the instant the finger lands. The keypad lets the pressed outline
  draw past its own edge.
- **Type on the keys.** hero-40, as before; ⌫ is `LV_SYMBOL_BACKSPACE` in the
  32 px symbol role.
- **Glyphs.** × (U+00D7), ÷ (U+00F7), − (U+2212), ± (U+00B1) and … (U+2026)
  are real glyphs in the product fonts. A negative number keeps the ASCII
  hyphen-minus, visibly shorter than the subtraction sign, so `5 − -3` reads
  unambiguously.
- **Motion: one.** When `=` gives a result the two lines come up from 40 % to
  full in 140 ms. The result is already the result when it starts; reduced
  motion (DS §12) skips it; it is stopped before the app is freed. A key
  press is not animated. `calc_app_test` checks the result is on the display
  while the animation is in flight, and that none runs under reduced motion.

## Layout

DS §22 (Amendment F, accepted). The app puts one frame in the body the shell
gives it - exactly the body's content box - and lays the display and the
keypad out inside it. The shape is chosen from that box's size, never from
the orientation, and chosen again whenever the box changes size; the objects
are built once and the calculation in progress is kept.

| Shape | When | Arrangement |
| --- | --- | --- |
| **tall** | the box is at least as tall as it is wide | display above, keypad at the foot, five fixed 128 px rows |
| **wide** | wider than tall, and tall enough for five 64 px rows and their gaps (352 px) | display left, keypad right, equal widths, rows share the height |
| short | neither fits (no panel gives this; a body with the keyboard sheet's height taken off would) | the tall layout whole, the display at its own height, the frame scrolls |

**The foot clears the rounded corners.** The body's 20 px padding does not
clear the panel's 30 px corner squares (DS §21.1) at the foot, so the frame
pads its own foot by however far a corner square reaches into it, computed by
PocketUI's `pos_display_rect_insets()` from `pocketui_display_geometry()` and
handed to the app by the shared layout guard (`pocketui_layout_begin()`,
DS §22.4): 10 px on the T-Display K230, 0 on a panel with square corners. The foot gives way rather than the sides so everything stays
in line with the header's Back button.

### Portrait

The shell gives the app 528 × 1060 px (568 − 2 × 20; 1232 − 56 status bar −
72 header − 24 top padding − 20 bottom padding), a column with a 20 px gap.

| Block | Arithmetic | Size |
| --- | --- | --- |
| keypad columns | 4 × 126 + 3 × 8 | 528 wide; every key one column |
| keypad rows | 5 × 128 + 4 × 8 | 672 tall, 10 px above the foot of the body |
| corner clearance | 30 − 20 | 10 |
| gap | | 20 |
| display | 1106 − 672 − 20 | 414 tall, 528 wide (the body is 1106 tall since the status bar went, DS §36) |
| number | fixed | 112, at the display's foot |
| expression | one line of row-title | 26 at Small |
| tape | what is left above | about 260: four rows of 64 on show, the rest scroll |

Every key is 126 × 128, twice the 64 px minimum of DS §7 in height. The
keypad's rectangle is the one it always had.

### Landscape

The shell gives the app 1192 × 396 px (1232 − 2 × 20; 568 − 56 − 72 − 24 −
20).

| Block | Arithmetic | Size |
| --- | --- | --- |
| corner clearance | 30 − 20 | 10 at the foot: 442 tall |
| display | (1192 − 20) / 2 | 586 × 442, x 20..605: number 112, expression, tape about 290 |
| gutter | DS §7 | 20 |
| keypad | (1192 − 20) / 2 | 586 × 442, x 626..1211 |
| keypad columns | (586 − 3 × 8) / 4 | 140.5: 140 or 141 |
| keypad rows | (442 − 4 × 8) / 5 | 82 |

Same twenty keys in the same places, same styles. Nine digits fit the large
numerals in landscape; in portrait they step down to the small ones.

### Checked

The longest number, 16 characters of hero-48 at 28.8 px a digit with −1 px
tracking, is at most 445 px wide inside the portrait display's 512 px; `Can't
divide by 0` is about 352 px. In the display numerals seven digits fit the
96 px size in portrait and twelve the 64 px size. Nothing scrolls, in Normal, Outdoor or Night,
in either orientation. `calc_app_test` checks all of that on the laid-out
objects in all three modes and both orientations, with the widest strings the
main line can be given, plus every key and the display inside the safe area
(`pos_display_rect_is_safe`), the exact portrait and landscape rectangles, and
the body turning under the open app.

**Launcher.** Nine apps in two columns of 150 px tiles take five rows:
5 × 150 + 4 × 20 = 830 px plus the 20 px padding, inside the 1176 px below the
status bar. The grid template in `home_create()` went from four
`LV_GRID_CONTENT` rows to five. Settings, integrated on the same branch, is
the tenth tile and completes that fifth row.

## Storage

**None.** A calculation is not worth keeping, and its history is memory
only: opening the app lands on `0` with an empty tape every time. There is no store to corrupt and no migration to write.
`calc_app_test` points `POCKETOS_STATE_DIR`, `POCKETOS_CONFIG_DIR` and
`POCKETOS_RUNTIME_DIR` at empty directories and checks they are still empty at
the end; `calculator_shell_test.sh` does the same for the real shell. The app
calls one shell service - whether motion is reduced, asked when a result
arrives - and no other: no clock, no radio, no status hint, no keyboard,
which `calc_app_test` checks by defining each `app.h` entry point as a
counter.

## Tests

| Test | What it covers |
| --- | --- |
| `tests/calc_engine_test` (444 checks) | Everything it held before, unchanged: the four operations; precedence; decimals; leading zeros; negatives; chaining after a result at full precision; operator replacement; clear; backspace; division by zero and every way out of it; the 12-digit cap; formatting (`0.1+0.2`, `1/3`, trailing zeros, no `-0`, plain/scientific boundaries); cancellation to exact 0; overflow and underflow; the 32-operand bound; repeated `=` a no-op; 200 000 random doubles through the formatter. **2.0 - percent:** alone, after each of the four operators, with precedence to its left, twice in a row, negative, of nothing, exact where binary floating point would not be (`19.99 + 25 %`, `1.1 × 10 %`, `7 % × 7 %`, the operand's double itself), while typing (ignored digits, backspace, ±), on a result, out of an error, and dividing by zero. **2.0 - recall:** onto a cleared calculator, after an operator, over a half-typed number, after a result and after an error; at full precision (`1 ÷ 3` tripled is 1); replaced by a digit, removed by backspace, turned by ±, converted by `%`; a result with an exponent; everything that is refused. **The fuzz run** (400 000 keys, fixed seed) now presses `%` and brings results back as it goes, and additionally checks that a typed percent is a well-formed number with one `%`, that no operand, result or recalled value is ever not finite, and that percents in an expression and recalled numbers were actually reached |
| `tests/calc_view_test` (237 checks) | Each of the 27 mapped keys to its action (`%` now among them), every one of the 20 actions reachable; every other 7-bit key ignored; the two display strings through the key map; the messages; the operator glyphs; the keypad table (20 keys, every cell filled once, every action once, `=` bottom right, `0` under `2`, ± bottom left, `%` in the top row, operators down the right); **the number as glyphs** - grouping from 1 to 12 digits, only the whole part, the minus outside the first group, percents, and everything the display numerals refuse (exponents, error words, stray signs); fitting from the left |
| `tests/calc_history_test` (39 checks) | The tape: order, the bound of twenty with the oldest dropped, three times round the ring, what is not kept (no result, not finite, too long), a long expression keeping its end behind an ellipsis without splitting a multi-byte operator, clear, and NULL callers |
| `tests/calculator_lint.sh` (76 checks) | No LVGL in the engine, view or history; no file I/O, console output, clock, network, IPC, environment, processes or threads; no store; no keyboard; one focus-group object; keys mapped only by the view, and no character named in the app; no `%f`/`%g`, no `strtod`/`setlocale`; no scientific or conversion function and exactly 20 actions; percent scaled as a decimal and its base evaluated as `=` evaluates; the history a fixed ring that allocates nothing, lives in the app's state, keeps only results and gives them back through the engine; no clipboard; one animation, giving way to reduced motion, changing no number, started after the result is shown, stopped before the app is freed; no timer, no tick; `=` the only primary button; the layout rules of DS §22; registered once, built by CMake, tests run by `make test` |
| `calc_app_test` (522 checks) | The app under a real LVGL pointer device and the real key stream, on the reference panel with its 30 px corners. Everything it held before - taps and typed keys, focus kept on the display, the pressed state, both orientations in Normal, Outdoor and Night, every key a finger's size in the safe area, the keypad's exact rectangles, the display turning under the open app, a short body scrolling, open/close rounds, nothing written. **2.0:** percent tapped and typed; the tape - kept, not shown twice, on show when the lines move on, an error not kept, rows a finger's height, a row bringing its result back in each of the three places, a digit and backspace on a recalled number, `%` on one, the bound of twenty with the newest in view, Clear history leaving the calculation in hand; the error's colour and hint; the numerals - large, small and the label's own type by length, by exponent and by orientation, the label holding the ungrouped text and drawing none of it when the numerals do, the 112 px line; the result arriving in flight and at rest, and absent under reduced motion; and that the one shell service asked is whether motion is reduced |
| `tests/calculator_shell_test.sh` | Runs `calc_app_test` and fails on any LVGL warning in its output, then the wiring - all four sources in CMake among it - and the real shell opening Calculator in both orientations, the `=` key filled where `calc_app_test` lays it out, nothing in the corner squares, nothing written. Three of its checks compare the launcher's app count with a number that has been stale on master since the launcher grew (27 against 30) and fail there and here alike; they are not Calculator's and are left for whoever owns that count |

The first four run in `make test`. The last two need a display and the
CMake-built shell:

```sh
SHELL_BIN=~/work/pocketos-build/shell/pocketos-shell bash tests/calculator_shell_test.sh
```

## Hardware

**Calculator 2.0 is on Unit A** (combined build 62eb9531, 2026-12-04; DS §66.9): the owner accepted the practical evaluation; the 2.0 checks below were not recorded one by one and are not claimed here. The calculator it replaces has:
the two unit A records below are of that one, and what they established
about the engine and the keypad's rectangles still stands, because neither
changed. What they say about the display, the key styles and the `0` key
does not carry over.

What only hardware can settle for 2.0, none of it done:

- The 96 px numerals, the grouping sliver and the drawn point on the AMOLED
  panel, at arm's length and in Outdoor sunlight.
- A 64 px tape row under a thumb, and scrolling the tape without recalling a
  row by accident.
- `0` at half its old width, under `2`: whether a thumb that learned the
  two-wide key still finds it, and ± beside it.
- The outlined editing keys and the raised operators in Night and Outdoor.
- The result arriving: 140 ms on the real panel, and its cost.
- `%` on the physical keyboard (Shift+5 on its layout is the driver's
  concern: whatever code point arrives is what the calculator sees).

Still open from before:

- Whether 126 × 128 keys with hero-40 faces are comfortable and accurate for a
  thumb, and whether the operator glyphs, which sit at x-height, read at arm's
  length.
- The body-16 expression line's legibility on the real panel in Normal and
  Night, and the hero-48 readout in Outdoor sunlight.
- Accent-on-slab operators and the accent `=` in Outdoor and Night.
- The physical keyboard's map for `*`, `/`, `=` and `n`, which is the
  keyboard driver's concern, not the calculator's: whatever code point it
  pushes is what the calculator sees.

**Unit A smoke, 2026-09-13** (build `3d4a6e7`, the product owner at the
panel, TCA8418 keyboard attached). PASS: `2 + 3 × 4 =` by touch gives 14;
`0.1+0.2` Enter on the keyboard gives 0.3; `6*7=` on the keyboard gives 42;
`7 ÷ 0 =` shows `Can't divide by 0` and C clears it; `123` ⌫ ⌫ gives 1, ± gives
-1, keyboard `n` gives 1, Esc gives 0; back to the launcher and reopened at 0
(shell log: open, close, open). Touch keys were accurate. Not covered: `/` on
the keyboard, Outdoor sunlight legibility.

**Unit A landscape gate, 2026-09-16** (build `667ca37`, keyboard base not
attached; `docs/hardware/CALCULATOR_LANDSCAPE_GATE.md`). PASS. Remote, over
the serial console: the build installed with only the shell service
restarted; every key tapped through the touch device in portrait, in
landscape and back in portrait (`2 + 3 × 4 = 14`, decimal, negative, repeated
`=`, division by zero, backspace, clear); the panel captured and matching the
simulator; rotation applied in place; no fault. Physical, the product owner:
both layouts right, touch accurate in both, `2 + 3 × 4 = 14`, back to portrait
correct, the 10 px portrait keypad lift acceptable. An unclean reset during the
check was recovered from with the build, services and store intact.
