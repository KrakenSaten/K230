# ADR-016 amendment 10: RECORDER, recording sessions on the card

Status: **Accepted**, 2026-12-16, by the product owner, subject to four
clarifications that are written into it here: the memory budget
(Consequences), the dark panel (rule 14 in the table, rule 64), where files
may be shortened (rule 68) and the four states (rule 66). Implemented by PR
#234 and released in Doors 0.7.0; run on units since it was accepted
(docs/hardware/PACKETSHARK_ACCEPTANCE.md §10).

It is kept in its own file. It changes rules 6, 8, 9, 10, 14 and 19 for a
recording only, adds rules 58 to 71 and one system call to the filter of the
helper that opens a recording (rule 68), and leaves every other rule as it is.

Design: [docs/apps/packetshark/RECORDER.md](../apps/packetshark/RECORDER.md).

## Why

A capture today is a recent window. The buffer holds 65,536 packets and 16 MiB
and turns: about eight seconds at 8,000 packets a second, a quarter of an hour
at 70. A fault that comes once a night, a switch port that flaps at lunch, a
server that answers slowly every forty minutes leaves nothing to look at,
because by the time someone looks the buffer has turned.

Finding such a fault takes three things a capture does not have: hours, a
memory of those hours, and the packets of the minute that mattered.

## What does not change

- **Rule 1.** Only a person's START on PacketShark's own screen starts a
  recording. Not a boot, a timer, another app, a script or a companion. A
  companion's request (amendment 1) cannot ask for one.
- **Rule 2.** Receive only.
- **Rule 3 and amendment 8.** Not promiscuous.
- **Rule 5.** A capture ends when the app is left, and so does a recording.
  **There is no background capture here**, and no indicator that would excuse
  one.
- **Rule 11.** Nothing is sent. Files leave the unit by SSH or the card.
- **Rules 12 and 13, 15 to 18.** Amendments 2 to 7 and 9. SAVE, its record,
  reopening and exports work as they did.

## The rules it touches

| Rule today | For a recording |
| --- | --- |
| 6. A capture stops after 15 minutes unless the person chose otherwise for that session | The person chooses the duration at START: 1, 4, 8 or 24 hours. 24 hours is the longest. There is no "no limit" for a recording |
| 8. Packets are held in memory, bounded (32 MiB), and are gone when the app is left | The buffer is as it was. The packets that pass it are also in the recording's files, which stay. The memory's bound: the helper's tables, the history and the queue, and the writer process, together at most what §Consequences gives |
| 9. A file is written only by SAVE or an export a person asks for | **A recording a person started also writes, continuously, from START to its end**, in a folder of its own |
| 19 (amendment 1). A paired companion may HOLD and STOP a running capture | Not a recording: both are refused while one runs (rule 71). An ordinary capture is as before |
| 14. The screen stays on while the app is in front, so a capture cannot continue behind a dark panel | The screen still stays on by itself. **The owner may put it out by hand over a recording, and the recording goes on** (rule 64). Not over an ordinary capture: the power key then leaves the screen on and says why |
| 10. The app lists saved captures and deletes them on request, with a confirmation | The same for recordings, whole. **While it runs, a recording may remove its own oldest packets** when the person chose KEEP THE NEWEST |

## The added rules

**Starting one**

**58. A recording is its own choice, each time.** It is off until the person
turns it on at setup, for that START alone; it is never remembered. Before
START the screen says how long it will run, how much of the card it may take,
what happens when that is full, where it goes and what it holds.

**59. HEADERS only.** A recording keeps headers and network plumbing (rule 7's
default). FULL is not offered with it and is refused by the helper: hours of
payload on a card that can be read over SSH is another decision. AIR is not
offered either: hours of who was near is another decision too.

**60. Always bounded, twice.** A duration and a storage budget are both part
of START; the first to be reached ends it or, for the budget, does what WHEN
FULL says. A recording also never takes the last of the card: a reserve stays
free for the system, whatever the budget says.

**While it runs**

**61. Its own folder and nothing else.** A recording makes one new folder in
the captures folder, 0700, files 0600, the capture identity's. Its writer
names files in that folder only, by the names this code makes. It never
renames, changes or removes a saved capture, an export, or another recording,
however full the card is.

**62. WHEN FULL is the person's choice, made before START:**
- *STOP*: the recording ends and keeps what it has;
- *KEEP THE NEWEST*: the recording removes its own oldest packets, a file at
  a time, to make room for new ones. The history of the removed time stays.
  Packets around a mark are removed last, and are kept while they take at
  most half the budget; the screen says when marks no longer keep theirs.

**63. Nothing is lost without being said.** Every frame seen is counted once
as stored, counted only, or held; every stored packet as written or not
written; every written one as kept or removed. What the socket and the
interface dropped is counted where it can be (R3), and said to be unknown
where it cannot. A packet that was not written because the card was behind
leaves a gap that the next packet, the history and the end all name.

**64. In the foreground, to the end; the screen may be dark.** Rules 5 and 13
hold. PacketShark stays the app in front for as long as a recording runs.
Leaving PacketShark, the shell ending, the link going, the duration, the
budget or the card end the recording, also under a dark screen, and the
recording says which. A recording goes on when the owner puts the screen out
by hand, with the power key, and only then: no timer darkens the screen over
it. When the screen comes back on the first thing said is that the recording
runs and for how long, or that it ended meanwhile and why, and the header and
the chip say RECORDING on every tab as before. This is an exception to rule 14
for a recording that a person started, and for nothing else. An ordinary
capture never goes on behind a dark panel: while one runs, is on hold or is
starting, the power key leaves the screen on and a notice says to stop it
first. Nothing here allows a capture in the background, a recording that
starts by itself or one started from elsewhere. Where leaving asks first
today (Back), the question says that it ends the recording; Home ends it at
once, as it ends a capture. Either way its files are closed whole.

**65. The capture is not slowed by the card.** A process of its own writes. It
is started before the privilege drop and drops as the helper does (rule 17):
the same identity, no capability, no new privileges, a network namespace of
its own, and a system call filter of its own. It holds no capture socket and
reads no packet's meaning. It outlives the helper only to close the open file
and say why, and then ends. Closing files is not capturing.

**What stays**

**66. Four states, never mixed.** The history of a recording marks each moment
as one of:
- KEPT: its packets are on the card;
- PARTLY: some of its packets are, and what is missing is said;
- SUMMARY ONLY: it was counted; its packets were removed or never written;
- NOT RECORDED: nothing was kept of it and nothing is claimed.

Packets that are kept are evidence. A summary is history, and is never shown
as evidence or offered as packets. Evidence that is gone is never rebuilt, and
a PARTLY moment never passes for a whole one.

**67. What the history holds.** Counts, addresses, the ends of the busiest
flows, events and marks: what HEADERS and the session record already hold, for
longer. Rule 44 holds for neighbours' names. Never a DNS name, a host name, an
identity, a network name or a packet's text.

**68. An interrupted recording is closed, not repaired.** After a power cut
the recording is listed as interrupted. When the person opens it, the helper
cuts the torn bytes at the end of the last file and of the journal, gives the
file its name, and writes that it did. It adds no packet, no time and no count.
This is the one time a file is changed when a recording is opened.

To cut them the owner approved one system call more, `ftruncate`, confined so:
- **Who.** The helper that opens a recording, and the recording's writer for a
  block or a record the card took only half of. A helper that captures,
  records, saves, exports or reopens a capture has no such call: its filter
  (rule 17, amendment 3) ends it.
- **What.** One function makes a file shorter. It asks first that the
  descriptor is a plain file with one name, that this is the file that has
  the name in the recording's own folder now, and that the name is the
  journal's or that of a part file this code makes. A segment that has its
  final name, a saved capture, an export, another recording and anything else
  in the folder are refused.
- **Which way.** Shorter only. A length past the end is refused, so nothing is
  filled in and nothing that is missing is made up.

**69. Opening one is read-only otherwise.** A stretch of a recording is read
into the buffer as a reopened capture is (amendment 6, rules 36 to 41): by a
confined helper, by name, from files checked to be its own, no larger than the
buffer.

**70. Removed by the person.** A recording is deleted whole, on request, with
a confirmation that says how long and how large it is. No age, no count and no
quota deletes one. Setup says how much recordings already take.

**71. Not from elsewhere.** A companion, the API and the Terminal can read
that a capture runs, as they read its state today, and can not start, hold,
stop, extend, open or fetch a recording. For HOLD and STOP this is narrower
than rule 19: hours of recording should not end by a tap on a phone in another
room.

## What was decided

By the product owner, 2026-12-16:

1. **Rules 58 to 71** are accepted, with the clarifications below.
2. **The first choices on the screen** are 8 hours, 1 GB and KEEP THE NEWEST.
   A recording is turned on for one START only.
3. **The reserve** of 64 MiB stays provisional until it is validated on a
   unit. The card is the system's too (the root file system; there is no
   `/data`).
4. **The dark panel.** Rule 14 said that a capture cannot go on behind a dark
   panel, and the code did not hold it: the idle timer was held off, but a
   short press of the power key darkened the panel and any capture went on.
   Both were made to agree. A recording may go on, under rule 64's conditions;
   an ordinary capture may not, and the power key now says so.
5. **HOLD and STOP from a paired phone** are refused while a recording runs
   (rule 71).
6. **`ftruncate`** is approved, confined as rule 68 says.
7. **HEADERS only.** FULL and AIR recordings stay outside the scope.

## Consequences

- **Storage.** A recording takes up to its budget. Its folder is the first
  thing PacketShark makes that can be gigabytes.
- **Wear.** It writes for hours. What it writes is measured on the build host
  as bytes and syncs (RECORDER.md §7). What that does to a card is not known
  and not claimed.
- **Memory.** Rule 8's 32 MiB stays the budget of an ordinary capture. A
  recording has one of its own, **36 MiB for all of it: the helper, its
  writer, the history and the queue together**. It is provisional: the final
  figure for this hardware is set from measurements on the K230. How it is
  added up: the resident memory of both processes, summed, so a page both have
  counts twice and the sum is never too small. Memory that is one process's
  own and memory that is shared are told apart beside it (RECORDER.md §7).
  The history and the queue are part of the helper's. A helper that only
  opens a recording captures nothing and has no writer; it is not part of
  this budget.
- **Privacy.** More is kept for longer: who talked to whom, at which minute,
  for up to a day. That is the point of it, and it is why it is off until
  asked for, HEADERS only, said before START and deleted whole.
- **A helper crash** no longer loses the session: the recording stands to the
  last few seconds. The unsaved buffer is lost, as before.

## Revisit when

Background capture is wanted (rule 5 says what that takes), recordings are
wanted in FULL or for AIR, or a separate data partition exists.

## Decision record

| Date | Decision | By |
| --- | --- | --- |
| 2026-12-16 | Proposed with RECORDER | AI engineering partner |
| 2026-12-16 | **Accepted**, subject to clarifications: 32 MiB stays the budget of an ordinary capture and a recording's is 36 MiB in all, provisional; a recording may go on when the owner puts the screen out, PacketShark in front, and nothing else may; `ftruncate` confined to shortening verified recording files and journals in their folder; rule 66 with KEPT, PARTLY, SUMMARY ONLY and NOT RECORDED. The first choices 8 hours, 1 GB, KEEP THE NEWEST; on for one START only; HEADERS only, FULL and AIR outside the scope; HOLD and STOP from a companion refused; the 64 MiB reserve provisional. Hardware validation stays pending | Product owner |
