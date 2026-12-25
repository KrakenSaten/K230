# ADR-016 amendment 11: a capture that goes on when PacketShark is left

Status: **Accepted**, 2026-12-25, by the product owner, as revised the same day
on the owner's direction: more is captured and less is asked, and the isolation
stays. Implementation follows; the choice is not shown in a release before
H-BG-1 and H-BG-2 have passed on a unit.

ADR-016 rule 5 ends a capture when the app is left and says that background
capture needs a decision of its own, with a system-wide indicator. This is
that decision. It is kept in its own file, changes rules 5, 13, 14, 19 and 64
for a capture the person chose it for, and adds rules 72 to 84.

## Why

A fault that shows once in an hour has to be waited for, and today the unit can
do nothing else meanwhile: Home ends the capture. The person wants to look
something up, read a message or run a command while it goes on.

## What is there today

Read in the code on 2026-12-25 (master `3e819321`):

| Fact | Where |
| --- | --- |
| `psk_destroy()` ends the helper when the app is left; at most 500 ms | `apps/packetshark/psk_app.c`, `psk_session.h` |
| The helper is the shell's child. It ends by a parent-death signal, by the end of its input (the socket closes with the shell) and by SIGTERM | `psk_session.c`, `tools/capture/pos_capture.c` |
| One capture at a time: `flock` on a file in the runtime directory, which the kernel lets go when the helper is gone | `take_lock()` |
| Two apps already keep a session when they are left: RIFT and Terminal. The shell has a mark for it (`pocketos_shell_set_background`, DS §51) and calls `shutdown()` before it exits or restarts itself | `ui/shell/app.h`, `shell.c` |
| That mark is part of the status cluster. The cluster takes no touch, and **is hidden in every app that takes the whole screen** (games, Browser, Camera, Video, DeskBuddy and others) | `background_paint()`, `POCKETOS_CHROME_NONE` |
| A turn of the display restarts the shell in place, which closes the helper's socket. Only the app in front can hold a turn off, and the hold ends when it is closed | `pocketos_shell_hold_turn()` |
| The capture limits are 5, 15 and 60 minutes and NO LIMIT; a recording's are 1, 4, 8 and 24 hours | `psk_limit_min`, amendment 10 |

So the mark that exists is not enough for a capture, and a turn is a way to lose
one that leaving does not have today.

## Options

**A. The shell keeps the session (proposed).** PacketShark's session and model
outlive its screen, inside the shell process, as RIFT's and Terminal's do. The
helper, its privileges, its filter and the protocol are unchanged.
- Pro: no new process, socket or service; the three ways the helper ends stay;
  the least new code where untrusted data is.
- Con: if the shell crashes, the capture ends.

**B. The helper detaches, and a new shell finds it.** It would listen on a
socket, survive its parent and be attached to again.
- Pro: a capture survives a shell crash and a turn.
- Con: it gives up the parent-death signal, so an orphan is possible and has to
  be prevented by code instead of by the kernel. It needs a listening socket
  inside the confined helper, a check of who attaches, and more system calls.
  It goes against "no orphaned processes" and "do not weaken the filter".

**C. A capture service (`captured`).** The option ADR-016 set aside.
- Pro: a clean owner; other apps could use it.
- Con: a root service that can open capture sockets at any time, with an API to
  protect. Large, for one user.

**A is proposed.** What it loses is a capture at a shell crash. A recording
already covers that: it stands on the card to its last few seconds (rule 68;
five power cuts and killed helpers passed on units).

## What does not change

- **Rules 1 and 2.** Only a person's START on PacketShark's screen; receive only.
- **Rule 3 and amendment 8.** Not promiscuous, and no MIRROR capture behind
  another screen.
- **Rule 4.** One capture at a time.
- **HEADERS stays the default**, and FULL a confirmed choice for each capture
  (rule 7).
- **Rules 8 to 12, 15 to 18, 44, 58 to 63 and 65 to 71.** What is kept, SAVE, the
  helper's privileges and filter, and the recording's bounds.
- A capture this was not chosen for ends when the app is left, as today.

## The added rules

**Choosing it**

**72. It is a choice, each time.** Setup has KEEP RUNNING WHEN I LEAVE, off for
every START and never remembered. It can also be turned on and off while the
capture runs. A companion's request (rule 1a) cannot ask for it.

**73. HEADERS or FULL, with or without a limit.** It is offered on Ethernet and
managed Wi-Fi for every ordinary capture, FULL and NO LIMIT among them, and for
a recording. With NO LIMIT the capture runs until a person or an error stops
it; the buffer turns as it does today, so it always holds the latest packets
and takes no storage. A recording keeps its own bounds and HEADERS (rules 59 and
60). AIR ends when the app is left, and setup says so.

**74. What it takes in is said before START.** Other apps on this unit use the
same network, so what the person does in them is in the capture: which hosts,
when, and names in DNS queries; under FULL the content of what is not encrypted
too, passwords among it. Setup says that beside the choice.

**While it runs**

**75. Always marked.** From the moment PacketShark is left until the capture
ends, a capture mark is on the screen: over every app, those that take the whole
screen among them, over the launcher, Controls and the lock, and on an external
display. The shell draws it on its top layer. It has a word and a shape beside
its colour, and says whether it captures, records or is on HOLD, and FULL when it is. No app can hide
it, move it or ask for it to go. This is stronger than DS §51's mark and does
not replace it for RIFT and Terminal.

**76. No mark, no capture.** If the mark cannot be drawn, leaving ends the
capture. If it goes while the capture runs, the capture ends.

**77. STOP without the app.** A tap on the mark opens a small sheet of the
shell's: what runs, since when, when it ends, OPEN and STOP. Controls has the
same as a row. Both work from any app. STOP needs no second question. Under the
lock a tap on the mark offers STOP alone; OPEN needs unlocking, since it shows
what was captured.

**78. The screen may go dark.** A capture with this choice goes on when the
screen goes out, by the ordinary timer or by the power key, whether PacketShark
is in front or not. On waking the first thing said is that it runs and for how
long, or that it ended and why. A capture without the choice follows rules 14
and 64 as they are.

**79. A turn waits.** The display is not turned while a capture runs behind
another screen, as it is not while one runs in front. An app that runs in
portrait only, opened in landscape, would restart the shell: the shell asks
first, KEEP THE CAPTURE or OPEN AND END IT.

**Its life**

**80. The shell owns it, the kernel ends it.** The helper stays the shell's
child. It ends at `quit`, at the end of its input, at the parent-death signal
and at SIGTERM; its writer when its pipe closes. None of these is given up or
delayed for this. No service, listening socket, pid file or saved "was
capturing" state is added.

| What happens | The capture |
| --- | --- |
| Home, another app, the lock | goes on, marked |
| PacketShark opened again | the same capture, on the tab that was left |
| STOP, its limit, the link gone, the adapter unplugged | stops; its packets wait (rule 82) |
| The helper crashes, is killed or falls silent for 5 s | ends; the mark says so; a recording is closed as today |
| The shell exits, restarts or turns | ended first, through `shutdown()` |
| The shell crashes or is killed | the helper ends with it. Nothing starts again when the shell is back. A recording is listed, and closed as INTERRUPTED when it is opened |
| Power off or restart, chosen by the person | ended first; the question says a capture runs |

**81. Nothing starts by itself.** Not at boot, not after a crash, not on a
timer, not when PacketShark is opened. After a shell crash PacketShark opens on
setup and starts nothing.

**82. It ends visibly.** The shell shows a notice with the reason. A stopped
ordinary capture keeps its packets in memory and the mark reads CAPTURE STOPPED
until the person opens it, saves it or discards it from the sheet. A
recording's files are closed whole and its helper leaves.

**83. A full card ends nothing else.** Rules 60 to 62 hold: the reserve, STOP or
KEEP THE NEWEST. That the storage ended a recording is a notice at once, not
first when PacketShark is opened. The apps that write beside it keep the 64 MiB.

**84. Bounded beside other apps.** Memory stays 32 MiB for an ordinary capture
and 36 MiB for a recording. Behind another screen the shell reads the helper
four times a second instead of thirty, and asks for no list, graph or page. The
helper keeps nice 5, and marks itself as the first to go if the kernel runs out
of memory (`oom_score_adj`, raised only, before the privilege drop), so that the
shell does not. If it cannot keep up it counts what it did not store (rule 63).

**A paired companion.** `capture.status` says that a capture runs behind another
screen, not that none is there. HOLD and STOP are answered only while
PacketShark is in front, as today; a start request is refused as busy.

## Consequences

- **Privacy.** The capture sees more of the person's own use of the unit than
  today, and of others' where it is used on their network. FULL holds payload.
  A saved file can be read by anyone who can log in as root over SSH. The
  owner weighed this and chose function; what remains is that a person starts
  it, that it is marked, and that setup says what it takes in.
- **A dark screen shows no mark.** "Always marked" is then true from the moment
  the screen is on again, and not before.
- **A forgotten capture** with NO LIMIT runs until the unit is turned off.
- **The filter and the drop** are unchanged. `oom_score_adj` is written before
  the drop, so no system call is added.
- **Battery.** The screen no longer has to stay lit, which saves what it took. The
  capture itself is not measured on the battery.
- **The shell** gains a mark on its top layer, a sheet, a row in Controls and a
  hold on turns that is not the open app's. `app.h` grows; its version stays.
- **Load.** A capture beside Vision, Camera or a game has never been run. What
  it costs both is not known, and the budgets are not claims about it.

## Evidence required before it is offered

On the host: every row of rule 80's table, the helper and writer gone after
each (also `kill -9` of the shell at any moment, repeated); the mark over every
registered app in both shapes and three text sizes; STOP from the mark and from
Controls; a turn, a portrait-only app; the card full; the screen put out by the timer and by hand;
STOP under the lock; FULL and NO LIMIT; a companion's requests;
a lint that no app touches the mark and that nothing but START starts.

On a unit, new checks:

| Check | Pass |
| --- | --- |
| **H-BG-1** ends | the shell killed 10 times during a capture and 10 during a recording: no `pos-capture` left after 2 s, no group left on eth0, nothing starts again |
| **H-BG-2** the mark | seen by the owner over every app, the lock and an external display; STOP hit by a finger |
| **H-BG-3** beside others | 1,000 packets a second for 10 minutes each beside Browser, a game, Video and Vision: losses, frame rate, both processes' time and memory written down |
| **H-BG-4** an hour | a recording, and a FULL capture with NO LIMIT, behind other apps with turns, the lock and the dark screen: every second of the recording KEPT, PARTLY, SUMMARY ONLY or NOT RECORDED; the FULL capture inside 32 MiB |

Until H-BG-1 and H-BG-2 have passed the choice is not shown in a release.

## The owner's direction, 2026-12-25

Function before caution, on the owner's own responsibility as an IT
professional. In this draft that is FULL and NO LIMIT behind another screen, a
dark screen for any capture with the choice, and STOP under the lock.

Kept, because it protects the unit and costs no function: the confined helper,
its filter and its network namespace. PacketShark reads bytes that anyone on the
network can send.

Not in this amendment, each a step of its own: FULL recordings (rule 59; they
need new figures for storage and memory), AIR behind another screen, and a
capture that survives a shell crash.

## Revisit when

A capture has to survive a shell crash without a recording, a second app wants
packets, or MIRROR is wanted behind another screen.

## Decision record

| Date | Decision | By |
| --- | --- | --- |
| 2026-12-25 | Proposed | AI engineering partner |
| 2026-12-25 | Revised on the owner's direction (above). | Product owner, AI engineering partner |
| 2026-12-25 | **Accepted** as revised | Product owner |
