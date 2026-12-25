# Pip and the day

**Status: built, host-tested, and run on Unit A, 2026-12-25; the owner
tried it there the same day and found it good.** Branch
`feature/deskbuddy-day`, from master `76c732be` (Doors 0.7.0). The owner chose
the direction ("useful first, with a twinkle") and approved drawings of it the
same day.

| | |
| --- | --- |
| ![Pip beside "Good afternoon", the next alarm and "No new mail", with FOCUS, FEED and Settings](day.png) | ![Pip holds a letter in his beak: You have mail, 2 unread messages](mail.png) |
| ![A ring round Pip, whose eyes are half shut, and 24:59 left](focus.png) | ![Pip with his eyes shut: Back soon, away since 16:16, the camera is off](away.png) |

Pictures: the SDL simulator with a staged alarm and a staged count.

## What it does

- **The day** (BUDDY): a greeting by the hour, the next alarm by the name its
  owner gave it, and how many RIFT messages are unread. A tap on either opens
  its app. NIGHT shows the alarm under the clock.
- **One card at a time** takes their place when something is to be said, and
  Pip's face goes with it. In this order: a running session, a session that
  ended, an alarm within 10 minutes, mail, and a break after 90 minutes. Each
  is said once. SOON, MAIL and the break stay away from 22:00 to 07:00.
- **FOCUS**: 15, 25, 45 or 60 minutes. Pip sits still, answers a tap with a
  blink, and holds mail until the end; then he is pleased, says what came, and
  offers a five-minute break. The alarms are Clock's and ring as always.
- **AWAY**: GUARD without a camera is a sign for the desk and a time. It says
  that nobody is watching, answers no tap on Pip, and hides the guard log.
  I AM BACK says how long it was. GUARD WITH CAMERA turns the camera on and
  arms the guard once the person at the desk has gone.

## The camera

**Off in every mode until the owner turns it on** (Settings, the first switch).
Before this, BUDDY, GUARD and NIGHT all started it on a fresh card, and nothing
on the screen said so. Now the corner opposite the way back says CAMERA ON from
the moment the helper is started, or CAMERA OFF.

The switch has a new key, `camera`. The old one, `camera_presence`, was written
as 1 for everybody, so it says nothing about what an owner chose; it is not
read. **An owner who used the camera must turn it on again once**, and a guard
left armed without it does not go on.

## What Pip knows, and how

Two facts, from the shell (`ui/shell/app.h`):

- `pocketos_shell_next_alarm()`: the alarm PocketClock's own rules say is next;
- `pocketos_shell_unread("rift")`: **a number and nothing else**. RIFT says it
  about once a second while it runs, also behind another screen, with muted
  channels left out, and takes it back when it ends. No name, channel or word
  reaches DeskBuddy, because others see a desk.

`tests/deskbuddy_lint.sh` (section 10) holds that DeskBuddy includes nothing of
Clock, RIFT or the mesh's socket.

RIFT counts what has come since it was started. Until it has been opened once
after a boot, the row says "RIFT is not running", never "no mail".

## Files

`db_day.c` decides (pure, no clock), `db_card.c` says and draws, the app passes
one to the other. A session and the sign are kept in
`$POCKETOS_RUNTIME_DIR/deskbuddy/day.v1`, so they outlive the app being closed
and the restart when the display turns; a reboot forgets them. New preferences:
`camera`, `day_alarm`, `day_mail`, `breaks`, `quiet`, `focus_min`.

Keys: O starts FOCUS; with a card up, Enter is its first button and Esc or Back
lets it go. A running session ends only with END.

## Not in it

- **Appointments.** Calendar keeps none (DS §65: a calendar, not a scheduler).
  The approved drawings showed a meeting; what stands there is an alarm with a
  name. Appointments would need a decision of their own.
- **Anything while DeskBuddy is closed.** A session's end is told when it is
  opened again, for up to 30 minutes after. There is no background.

## Checked on the host (2026-12-25)

- `db_day_test` 46 checks, `deskbuddy_app_test` 258, the other DeskBuddy suites
  and `deskbuddy_lint`: 0 failures. The live camera checks ran against the real
  helper on the fake camera.
- The shell's layout audit has no finding on the day, SOON, MAIL, FOCUS, NIGHT,
  GUARD and AWAY in landscape, and on the day, MAIL and FOCUS in portrait; some
  of them at Large text. The settings list reports the row its scrolling cuts.
  The cards at a session's end were checked in the app test only.
- RIFT's and Terminal's app tests: as on master (RIFT's "each tab is a visible
  face" fails there too).

## Unit A, 2026-12-25

`doors-shell` cross-built against 0.7.0's own system, over Doors 0.7.0's
programs. 1232 x 568 landscape, Carbon, text size Large. Taps injected through
the touch device. VERIFIED for this unit only.

| Check | Result |
| --- | --- |
| A fresh start | CAMERA OFF, no `pos-vision` |
| The day | "No alarm set" and "RIFT is not running"; after RIFT was opened, "No new mail"; a named alarm with its time |
| SOON | an alarm named "Pip test", 8 minutes ahead: said; GOT IT; not said again |
| FOCUS | counts; + 5 MIN; END; **goes on across leaving the app**; its end and the break offered |
| The shell's processor time | 3.8 % of the core on the day, 3.4 % in FOCUS (10 and 15 s) |
| AWAY | the sign, Pip's eyes shut; a tap on him changes nothing; still there after leaving the app |
| GUARD WITH CAMERA | CAMERA ON, `pos-vision` running, armed; one visit logged as SOMEONE |
| The camera turned off | CAMERA OFF, the helper gone within half a second, the unit still answering |

**Found here and fixed:** the end of a session said "0 MINUTES" when DeskBuddy
was opened again on it; CAMERA ON was smaller than CAMERA OFF at Large text; a
visit nobody had seen was not told once the camera was turned off. Each was
fixed and tested on the host; the fixed build was installed and opened, and
those three cases were not run again on the unit.

## Still to check on a unit

1. The controls one by one under a finger: the owner's word ("it is good",
   translated) names no single check.
2. A real RIFT message: the letter in his beak, and the row clear once it is read.
3. That an alarm rings through FOCUS. The test alarm was removed before its time.
4. A session across a turn of the display, and a whole one of 25 minutes.
5. Somebody arriving in BUDDY with the camera on.
6. NIGHT's contrast, portrait, Neon, and the other text sizes.
