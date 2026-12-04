# PocketCalendar

A month, and which day it is. A calendar, not a scheduler: it has no events,
no reminders, no recurrence and nothing to sync, and it stores nothing at all.

Status: **Calendar 2.0** (DS §65, `docs/design/DS-65-CALENDAR-2.md`,
ACCEPTED, final) - host and simulator validated; **installed on Unit A as
part of the combined build 62eb9531, and the owner's practical evaluation
accepted (2026-12-04)**, with the hardware checks under Hardware not recorded
individually. It replaces
the look and the layout of the calendar shipped in v0.0.9 to v0.5.0; the date
arithmetic, the rule about an unset clock and the scope are the ones that
shipped, unchanged. What a unit still has to settle is under Hardware.

## What it is

One screen, drawn as a page rather than as a table of boxes.

- **The month's name** in display type with its year in the accent. It is a
  key: a tap opens the month and year picker.
- **Previous and next**, two round keys beside it. A finger drawn across the
  month does the same.
- **The month**, seven columns by six rows, Monday first, under its weekday
  headings. Every one of the 42 cells is a date: the days before the first
  and after the last are the neighbouring months' own, drawn muted, and a tap
  on one goes to it.
- **ISO 8601 week numbers** in a gutter down the left, one per row; this
  week's is in the accent.
- **The weekend** as one quiet band behind Saturday and Sunday.
- **Today** as a filled disc, **the selected day** as a ring. A day that is
  both carries both, the ring outside the disc.
- **The selected day, large**: its number in 96 px display numerals beside
  its weekday, its month and year, "Week 37 - Day 255", a hairline of the
  year with the part gone by filled, and how far it is from today - "Today",
  "Tomorrow", "In 8 days", "12 days ago".
- **Today**, the key that returns to the current month and selects the
  current day in one action. It is quiet while the screen is already there
  and becomes the one filled key on the screen the moment it is not.

Tapping a day selects it; nothing else happens, because there is nothing else
to attach to a day.

### The month and year picker

A tap on the month's name covers the frame with a year - stepped by two round
keys, 1900 to 2199 - over twelve month keys, and Close. A month, tapped, is
gone to and the picker closes; the selection stays where it was. The month on
screen is the filled key; this month, when it is another, is named in the
accent. Twelve keys in three columns when tall, four when wide; every key a
finger's size.

## Portrait and landscape

PocketCalendar lays itself out in the body the shell gives it and picks its
shape from that body's size, never from the orientation (DS §21.2), on the
landscape pattern of DS §22.3 to §27. DS §65 is the normative version of this
section and supersedes the measures of §27 (Amendment K); §27's rules - one
set of objects, shaped from the body, the corner clearance from the platform
- stand.

- **Tall** - portrait, 528 x 1106 on the reference panel once the foot has
  cleared the rounded corners - is one column: the title row (64), the month
  (36 px headings over six weeks of 92 px, 4 px apart: 612), the panel with
  the selected day, and Today (64) at the foot under the thumb. The panel
  takes whatever the rest leaves. In a body too short for that (under 1000
  px) the column keeps its own height and the frame scrolls.
- **Wide** - landscape, 1192 x 442 - is chosen when the body is wider than
  tall, at least 1008 px across (the 480 px side column, the 20 px gutter and
  a month of seven 64 px columns behind its week gutter) and at least 384 px
  tall (six weeks of 56 px cells under 24 px headings, 4 px apart):

  | Side column (480 px) | Month (the rest: 692 px) |
  | --- | --- |
  | the month's name, previous and next (64 px) | W, Mon .. Sun (24 px) |
  | the selected day, large, as tall as the room between | six weeks sharing the height: cells about 90 x 65 |
  | Today (64 px), at the foot, level with the last week | |

  Every day of every month is on screen at once, and nothing scrolls.
- **A day is a larger target than it was.** The week gutter (32 px) takes
  width the cells used to have, so a portrait cell is 66 or 67 px wide rather
  than 72 - still over the 64 px minimum of caveat C1 - and 92 px tall rather
  than 72: 6,100 px² against 5,184. In landscape a cell is about 90 x 65
  against the 80 x 56 that passed the unit A gate.
- Nothing is built twice. The body changing size moves objects and changes
  nothing else: the month on screen, the selected day, today's mark, the
  notice and the picker all stay as they are. There is nothing to write.
- The foot of the body clears the panel's rounded corners
  (`pos_display_rect_insets()`, reached through the shared layout guard
  `pocketui_layout_begin()` as every responsive app does, DS §22.4): Today
  and the last week end 10 px above the body's foot on the unit's panel.
- **On the unit, turning the display restarts the shell** (DS §21.2): it
  comes back on the launcher, so Calendar is never open while the display
  turns, and reopening it lands on today, as every open does. The relayout
  under an open app is proven on the host.

## The one thing it cannot do, and says so

**This board has no clock that survives a power cut**
(`docs/hardware/T-DISPLAY-K230.md`: "no RTC"), so every boot starts at the
epoch and reaches the real date only when the image's SNTP finds a network or
an operator runs `date -s`. On this hardware an unset clock is the ordinary
state for the first seconds after boot, not a rare fault.

A calendar that trusted the wall clock would mark 1 January 1970 as today. So:

- Nothing is today until the system date is valid. Not a faint marker, not a
  guess - no cell in any month carries the today mark.
- The screen says **"Date not set"** over the selected day, and explains
  why. A day picked while the date is unset is still shown - smaller, under
  the notice - but it is never called today and nothing says how far off it
  is, because there is no today to measure from.
- **Today** is disabled, because there is no today to go to.
- **The months are still browsable.** The calendar opens on January 2024 and
  prev/next, the swipe, the picker and selection all work. January 2024 is not
  arbitrary: it is the month of `CLOCK_WALL_VALID_FROM`, the earliest reading
  PocketOS counts as a real time, so the fallback is the floor of what is
  believable rather than a guess. `tests/cal_date_test.c` fails if the two
  ever drift apart.

When the clock is later set, the app **recovers by itself**: its once-a-second
tick sees the date appear, moves to that month, marks and selects today, and
enables the button. Nothing has to be reopened. The reverse is handled the
same way - if the date stops being valid, the today mark goes and the notice
returns, but the month on screen and the selection are left where the user put
them rather than yanked away.


## Where the date comes from

PocketCalendar reads no clock. The shell already reads one once a second for
its status bar, through PocketClock's single clock reader and its validity
rule, so the app asks the shell instead:

```c
/* app.h */
int64_t pocketos_shell_system_day(void);   /* YYYYMMDD local, or -1 when unset */
```

Three lines in `ui/shell/shell.c` over `clock_runtime_now()->wall`. This is the
same arrangement as `pocketos_shell_radio_state()`: the shell is already
asking, and a second reader would be a second answer to what day it is.

`-1` is not 1970. It is the shell saying the board does not know, and every
caller has to show that rather than draw the epoch.

`tests/calendar_lint.sh` fails the build if anything under `apps/calendar/`
calls `time`, `localtime`, `gmtime`, `mktime`, `strftime` or `clock_gettime`,
or includes a PocketClock header.


## Today, and the day you picked

They are different things and are drawn differently, so neither leans on
colour alone (DS §2):

| | In the month | In the panel |
| --- | --- | --- |
| **Today** | a filled disc in `accent_primary` behind the number, which is drawn in `text_on_accent`; its week's number in the accent | "Today", and the large numeral in the accent |
| **Selected** | a 2 px ring in `accent_primary` round the number | the day itself, large, with its weekday, month, week and distance |
| **Another month's day** | the number in `text_muted`, in the cell it occupies | - |
| **Weekend** | the band behind Saturday and Sunday | - |

A day can be today and selected at once: the ring is drawn outside the disc.
The selection is a date, not a position: stepping to another month leaves it
where it is, which is why there is no 31 January to clamp into February, and
why browsing away and back finds it undamaged. Midnight moves today and
leaves the selection alone.

The disc, the ring, the band and the week numbers are drawn by the month
itself, under the numerals, from the same record the numerals were painted
from - so a mark and a number cannot disagree, and there are 42 fewer objects
than a dot per cell. All of it is in the active theme's tokens, by name:
Standard, Night and Outdoor, every theme, and the text size all apply.

## Architecture

Three files and a header, and the split is the point: everything that decides
a date is pure and tested, and what is left is a screen.

| File | What it is |
| --- | --- |
| `apps/calendar/cal_date.c/.h` | Leap years, month lengths, the Monday-first weekday, month stepping, the grid, ISO weeks, the day of the year, adding and counting days, the names and the formatting. No state. |
| `apps/calendar/cal_view.c/.h` | Which month is shown, what is selected, whether there is a today, every transition between those, the 42 dates on screen, each row's week, and what is said about the selected day. No LVGL. |
| `apps/calendar/cal_app.c` | LVGL: the cells, the drawing, the picker, the page turn and the once-a-second question to the shell. |
| `apps/calendar/cal_app.h` | What a test may ask the screen: what a cell was last painted with. |

### The weekday

`cal_weekday()` works the weekday out with integer arithmetic - days-from-civil
(Hinnant), then `(days + 3) mod 7` because 1970-01-01 was a Thursday, which is
column 3 when Monday is column 0. Not `localtime_r`, for two reasons: the grid
needs the weekday of the first of an arbitrary displayed month, which may be
years away and is a timezone question this app has no business asking; and
`strftime` in a pure module would be a clock call in a file that must not have
one.

That leaves one risk - that the calendar and PocketClock could disagree about
what day a date is - and one test closes it: `cal_date_test` walks 20000
consecutive days from `CLOCK_WALL_VALID_FROM`, breaks each down with
PocketClock's own `clock_wall_from_epoch`, and asserts the two weekdays agree.
It runs under `TZ=UTC`, like `clock_time_test`.

### ISO 8601 weeks

`cal_iso_week()` moves to the Thursday of the date's week and counts sevens
from 1 January of that Thursday's year: a week belongs to the year its
Thursday is in. No table, and no special case at either end of the year - 1
January 2027 is in week 53 of 2026 and 30 December 2024 in week 1 of 2025 by
the same two lines. The week's year is handed back with it. A row's number is
its Monday's week, which every day of the row shares. `cal_date_test` holds
23 dates at the known boundaries and walks fifty years day by day: the week
changes on Mondays and only on Mondays, in order, and never passes 53.

### Six rows, always

A 31-day month that starts on a Sunday spans 37 cells, six rows. A 28-day
February that starts on a Monday needs four. The grid is always six so that
it does not change height as the user browses, and the cells a month does not
fill are the neighbouring months' days.

A cell is **never hidden**. `LV_OBJ_FLAG_HIDDEN` takes an object out of LVGL's
flex layout, which would close the gap and shift the rest of the week left.
`calendar_lint.sh` checks this, because it is the kind of tidying that looks
harmless.

### Motion

One: the page turn. When the month changes - an arrow, a swipe, Today, a
neighbouring month's day, the picker - the month slides 28 px in from the
side the new month lies on and fades up, in 160 ms. The dates are the new
ones before it starts; the animation moves and fades one object and reads no
date, so nothing is decided by it. With reduced motion on (DS §12) the change
is applied at once. It is stopped before the app is freed. There is no timer
of the app's own. `calendar_lint.sh` holds each of these.

### The swipe

LVGL's own gesture on the month: a finger drawn left is next, right is
previous - the arrows' step exactly. The press that began the swipe is
swallowed (`lv_indev_wait_release`), so it does not also select the day it
started on. `cal_app_test` draws a finger across a real pointer device both
ways, in both orientations, and checks the selection is untouched and that
the next tap is still a tap. Whether the threshold feels right under a real
thumb is a hardware question (below).

## Layout

Portrait on the reference panel with its 30 px corners (x from the left, y
from the top of the screen):

| Block | Where |
| --- | --- |
| the month's name (a key), previous and next (64 px round keys) | 20..547 x 96..159 |
| W and the weekday headings, mono caption | 20..547 x 180..215 |
| six weeks of 66-67 x 92 cells, 4 px apart, behind a 32 px week gutter | 56..547 x 220..791 |
| the panel: a rule, the notice and the selected day | 20..547 x 812..1117 |
| Today | 20..547 x 1138..1201 |

With square corners the foot is 10 px lower and the panel 10 px taller.

Landscape, on the same panel (the body 20..1211 x 96..537):

| Block | Where |
| --- | --- |
| the month's name, previous and next | 20..499 x 96..159 |
| the selected day, large | 20..499 x 180..453 |
| Today | 20..499 x 474..537 |
| W and the weekday headings, 24 px | 520..1211 x 96..119 |
| six weeks, cells 90-91 x 65-66, 4 px apart | 556..1211 x 124..537 |

Under the wide floors (1008 px across, 384 px tall) the tall layout is kept
whole and scrolls in the frame.

## Storage

**None.** There are no events to keep, and a selection is not worth a file:
opening the app lands on today, which is the right answer every time. There is
no store to corrupt and no migration to write. `calendar_lint.sh` fails the
build if anything under `apps/calendar/` opens a file.


## Tests

| Test | What it covers |
| --- | --- |
| `tests/cal_date_test` (197 checks, `TZ=UTC`) | Leap years including 1900, 2000, 2100, 2400; every month length; weekday vectors; the 20000-day cross-check against PocketClock; the fallback month pinned to `CLOCK_WALL_VALID_FROM`; Dec<->Jan and +-12/+-25 month steps; Monday-first grid offsets over 96 months; the date and month strings. **2.0:** ISO weeks and week-years at 23 boundary dates (each checked against an independent implementation when written) and over fifty years day by day; the day of the year in common and leap years; adding and counting days across leap days and year ends, and that the two agree |
| `tests/cal_view_test` (150 checks) | The unset state and that no month browsed has a today; unset -> set recovery; set -> unset; midnight, including across a year boundary; selection surviving month navigation; Today; selecting days a month does not have. **2.0:** the 42 dates on screen - consecutive, each in its weekday's column, agreeing with the old grid cell for cell, one today even in a neighbouring month's cell and none without a date; each row's week across 2026/2027; going to a neighbouring month's day; the picker's jump, its year range and the ends where browsing stops; the week and distance texts, and that nothing says how far off a day is while the date is unset |
| `tests/calendar_lint.sh` | No LVGL in the pure files, no filesystem, no clock, no PocketClock header, no keyboard, no store, no timer; today marked only when the date is set; the disc and the ring drawn from what was last painted; theme tokens by name and repainted on a theme change; the week counted from its Thursday; no cell hidden; the one animation - skipped under reduced motion, reading no date, started after the month has changed, stopped before the app is freed; the swipe swallowing its press; 17 banned scheduler words; registered exactly once; and the layout rules - shaped from the body and never the orientation, built once, the corner clearance from the layout guard, and the wide floors |
| `cal_app_test` (1,441 checks) | The app under a real LVGL pointer device, hosted as the shell hosts it: it opens on the right month; previous/next step it across both year boundaries; a finger on a day selects it; a neighbouring month's day goes to its month; the picker opens, steps years, goes to a month, closes, and keeps the selection; a swipe each way; Today's two looks; the page turn in flight and at rest, and absent under reduced motion; a display mode changed under the open app; the unset-date state; recovery on a tick; midnight; five open/close rounds. Then the layout: portrait to the pixel in Normal and Outdoor, square and 30 px corners; September, a six-week August, a four-week February, the longest date and no date with a day picked, in both orientations, corners and modes - shape, every target a finger's size on no other and inside the safe area, every label whole, the panel not scrolling, seven columns under their headings clear of the gutter and six even weeks; the display turned under the open app three times with every object back to the pixel; the wide floors a pixel either side; a 100 px landscape body that scrolls every target into view |
| `tests/calendar_shell_test.sh` | Runs `cal_app_test`, then the wiring around it: the shell answers the date from the reading it already took and with -1 when there is none, the app reads it exactly twice (create and tick), no colour of its own, and the real shell opens Calendar in portrait and in landscape without a fault or a byte written |

The first three run in `make test`. The last two need a display and the
CMake-built shell, so they run the way every other app's do:

```sh
SHELL_BIN=~/work/pocketos-build/shell/pocketos-shell bash tests/calendar_shell_test.sh
```

`cal_app_test` supplies `pocketos_shell_system_day()` itself, which is what
makes an unset clock, the moment it is set and the moment it stops being
valid all reachable without touching the host's clock or waiting for
midnight. Calendar 2.0's marks are drawn rather than being objects, so the
test asks the app what each cell was last painted with (`cal_app.h`) - the
record the drawing reads.

Also run for 2.0: the layout audit (`shell --audit`, DS §46.6) at Small,
Medium and Large in both orientations - nothing clipped, truncated,
overlapping or sizeless - and simulator captures in Normal, Night and
Outdoor, three themes and Large text (`docs/design/shots/calendar2/`).

## Hardware

Calendar 2.0 has **not run on a unit.** The earlier calendar did: portrait
shipped in v0.0.9, and landscape passed the unit A gate on 2026-09-17
(`docs/hardware/CALENDAR_LANDSCAPE_GATE.md`) with 80 x 56 cells. The tap path
is tested before any board sees it: `cal_app_test` drives it through a real
LVGL pointer device.

What only hardware can settle, none of it done:

- Whether a thumb lands on the day it means to in the 66 x 92 portrait cells
  and the 90 x 65 landscape ones (both larger in area than what passed).
- The swipe: whether LVGL's gesture threshold (50 px) turns the page when
  meant and never when a day is tapped with a rolling thumb, on the real
  touch controller.
- The page turn at the panel's frame rate, and its cost: one object of about
  528 x 612 px redrawn for 160 ms.
- The disc, the ring, the muted neighbouring days and the weekend band at
  arm's length in Normal, Night and Outdoor, on the AMOLED panel.
- The 96 px numeral and mono-14 week numbers on the real panel.
- The unset-clock path in its natural setting: the app open across the moment
  SNTP sets the date.

## Not in this app

No appointments, events, reminders, alarms, notifications, recurrence, notes
attached to dates, sync, cloud calendars, Exchange, Microsoft 365 or Google,
importing or exporting, and no week, day or agenda views. No timezone picker
and no time setting - that is PocketClock's territory, and it does not have it
either.

`tests/calendar_lint.sh` fails the build if `appointment`, `event`, `reminder`,
`alarm`, `notification`, `recurrence`, `rrule`, `ical`, `agenda`, `sync`,
`exchange`, `gcal`, `attendee`, `invite`, `timezone`, `ntp` or `cron`
machinery appears under `apps/calendar/`. It is the mirror image of the scope
check in `tests/clock_lint.sh`, which keeps calendars out of the clock; this
one keeps appointments out of the calendar, which is the direction a month
view drifts if nobody is watching.
