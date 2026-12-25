# PacketShark RECORDER: hours on the card, and the minute that mattered

Status: **released in Doors 0.7.0** (protocol 14, pull request #234).
ADR-016 amendment 10
([../../decisions/ADR-016-amendment-10-recorder.md](../../decisions/ADR-016-amendment-10-recorder.md))
and DS §59.17 were **accepted** by the owner on 2026-12-16. Units A, B and C
have run it, the power cuts included; what is left is in §9.

A capture is a recent window: the buffer turns in seconds to minutes
([R2_VANTAGE_TRUST.md](R2_VANTAGE_TRUST.md)). RECORDER is for the fault that
comes once a night. A person starts it, says how long and how much of the
card, and leaves PacketShark open. Afterwards they see the whole stretch on a
timeline, go to the minute that mattered, open its packets as a capture, and
take them away through EVIDENCE OUT.

The word. Doors already has an app called Recorder (sound), and PacketShark
already has a *record* (the JSON beside a capture). On screen this is a
**RECORDING**, always with what it is of; in the code it is `rec` and `hist`.

## 1. The parts

| Part | Where | What it is |
| --- | --- | --- |
| The recorder | `core/pocketpcap/ppc_rec.[ch]` | decides and counts: segments, the budget, WHEN FULL, protection, the sums. Writes nothing |
| The journal | `core/pocketpcap/ppc_rjournal.[ch]` | the recording's source of truth, append-only, a CRC on every record |
| The history | `core/pocketpcap/ppc_hist.[ch]` | the whole length in memory of a fixed size; answers the timeline |
| The writer | `tools/capture/capture_rec.[ch]` | a process of its own that puts files on the card; the queue to it; recovery |
| The helper | `tools/capture/pos_capture.c` | `start … rec`, the hooks, `hopen`, `hwindow`, `hist*` |
| The app | `apps/packetshark/psk_rec.[ch]`, `ui/psk_timeline.c` … | setup, the running recording, the timeline, CAPTURES |

```
 socket -> helper: decode, analyse, store (the buffer, as before)
                      |
                      +-- ppc_rec: an EPB per stored packet, the journal's records
                      |        |            \
                      |        |             +--> ppc_hist (timeline while it runs)
                      |        v
                      |   queue (2 MiB, never blocks)
                      |        v  pipe
                      |   writer process --> recording-<UTC>/ seg-000001.pcapng ... journal.psj
                      v
                    the app (48 rows, as before)
```

**Why a writer of its own.** The helper is one thread that reads the socket and
answers the app. On Unit A one sync of 40 MB took 2.6 s (FILES_GATE.md,
VERIFIED); the kernel's ring is 4 MiB, and a helper silent for five seconds is
killed by the app. The helper may not start a process or a thread after its
drop, so the writer is started before it, as AIR's tuner is.

**How it runs.** A recording is an ordinary HEADERS capture with one thing
more: what the buffer took is also handed to the recorder, the same bytes.
Nothing of the capture waits for it.

- **START.** The folder and the writer are made first, then the helper's
  tables, then the source is opened, then the helper leaves root and confines
  itself. So the writer never had the capture's socket, and shares none of the
  tables. When any of it fails START is refused and nothing is left: it was a
  recording that was asked for.
- **A second.** The recorder is told each second of the session's clock at its
  edge: by the first frame after it, before that frame is counted, or by the
  loop when nothing comes. So a bucket holds its ten seconds exactly, also in a
  replayed file whose hours pass in seconds.
- **A packet.** Its block is made first, so its size is known. The open file is
  closed when it does not fit. With no file open, room is made in the budget
  and the queue is asked whether it takes the packet; only then is a file
  begun. So a file always begins with its first packet, and no file is begun
  for a packet that cannot go into it.
- **A file's record.** The recorder hands the writer a file's last blocks and
  its close right behind them. The writer takes one thing after the other and
  writes the close only once the file has its name (§2), so a helper that is
  killed the moment after leaves no whole file the journal does not know.
- **The end.** The recording ends where its capture does, and says why. Its
  last blocks, its close and the end go to the writer the same way, and the
  writer leaves when they are on the card (`ending`, then `done`, or `failed`).
  Meanwhile the stopped capture answers as always: SAVE and EXPORT of the
  buffer work. A helper that is told to leave gives its queue 200 ms to go;
  the writer does the rest by itself.
- **A finding that comes later.** SAVE writes a finding on its packet. The
  recorder writes a packet when it comes, so one that is decided seconds later
  (a SYN or a DNS query nobody answered) is in the history's counts and not on
  the packet. Opening a stretch finds it again.

## 2. A recording on the card

`/root/Captures/recording-20261216-081500/` (0700, the capture identity's):

| File | What |
| --- | --- |
| `seg-000001.pcapng` … | the packets, oldest first. Each is a complete pcapng file: Wireshark opens any of them alone, and `mergecap` joins them |
| `.seg-000042.pcapng.part` | the one being written |
| `journal.psj` | everything else |

**A segment** ends at 65,536 packets, 12 MiB or ten minutes, whichever comes
first. That is what the analysis buffer holds, so a segment always opens whole.
Its blocks are SAVE's ([EVIDENCE.md](EVIDENCE.md) §1), and:
- `epb_packetid` on every packet: its number in the session. A jump in it is a
  gap, in any tool;
- section comments: which recording and which segment, HEADERS, where losses
  are counted;
- a gap's size on the packet after it; marks and findings as SAVE writes them;
- the Interface Statistics at its end, for the time of the segment.

**The journal** holds the session, a bucket every ten seconds (frames, bytes by
protocol, the busiest second, losses, findings, flows), the eight busiest flows
of every minute, NETWORK's and PORT's events (each when it is new, then at most
once a minute while it goes on), marks, segments, notes and the end. A day is at
most about 10 MB of it, and typically 2. Nothing in it is ever rewritten, so a
power cut can tear its end and nothing else. A recording whose journal comes
near 16 MiB, the most that is read again, ends (NO ROOM) while its last records
still fit.

Its bytes: a 16-byte head, then records of a type, a length, a CRC-32 and their
fields, little-endian (`ppc_rjournal.h`). A reader stops at the first one that
is short or wrong. A segment has an opening and a closing record, and one more
if it is removed; its close may be said again, only to mark it as kept for a
mark.

**Order on the card.**
1. A segment's opening is synced in the journal before its file is made.
2. Its file is synced, given its name without replacing anything, and the
   folder synced, before its close is journaled.
3. Its removal is synced in the journal before its file goes.

So the journal never says a file is there that is not whole; a file that has
its name and no close (a power cut between the two) is found by its number; and
a file the journal says is gone can be left over after a power cut, where it
takes room and is not shown.

## 3. Limits, and what happens at them

| | |
| --- | --- |
| Duration | 1, 4, 8 or 24 hours. 24 is the longest |
| Budget | 64 MiB to 4 GiB, the journal's 16 MiB set aside inside it |
| The card's reserve | 64 MiB always left free, **provisional**: the root file system is the system's too |
| WHEN FULL: STOP | the recording ends and keeps what it has. It is told 512 KiB before the budget is reached, so the packets that come until the capture stops still have room |
| WHEN FULL: KEEP THE NEWEST | its own oldest file goes, then the new one opens. Its time stays on the timeline as SUMMARY ONLY. Only a file the writer has named can go |
| A mark | protects the files with a packet a minute either side of it, while protected files take at most half of what the files may take; after that a mark says once that it keeps no more |
| The card fills from elsewhere | KEEP THE NEWEST gives its own oldest files back, as many as cover what the reserve is short of, the bytes the writer holds and not yet wrote, and a second's writing for the wait; then what the card says of it, from when the writer has removed them (a card that stalls is not given more meanwhile); a mark's files last; with none left, or with STOP, the recording ends (NO ROOM). Before 2026-12-17 it gave back one file per 2 s, which a burst after quiet hours outran (audit M1) |
| The card is slow | packets wait in the queue, then are not written: counted, named as a gap on the next packet that is, noted at most every ten seconds, the capture untouched |
| The card fails, or the writer is gone | the recording ends (NO ROOM when it was full, CARD when not); what was synced stands. The line and the history are then read again from what the card has, so neither says more than is there (`failed`; `done` when all of it is) |
| The clock is set | a file ends there: its packets' times are of one clock. Opening a stretch tells them all by the clock as it was at the end, as SAVE does. A packet the kernel stamped before the step and the helper read after it keeps its place: it is read by the clock before the step, and no packet is placed later than now (audit H3, `ppc_timebase_pkt`); before 2026-12-17 such a packet could end a recording by its limit (a step back) or lose a file's packets from the timeline (a step forward) |
| Somebody removed files of it | opening it finds them missing: their time is SUMMARY ONLY, they are counted, and nothing of a recording that has its end is changed by that |
| A storm of events | at most 32 event records and 32 notes a minute; an event over that waits for the next minute. So the journal stays inside its 16 MiB whatever the network does |

**The card has to be expanded first.** The image's root file system is about
600 MB whatever the card's size, and the units have had 80 to 160 MB free on it
(docs/hardware gates). Beside the reserve that leaves no budget, or the
smallest: setup then offers none and says why, and the first choice, 1 GB, does
not fit. System > OVERVIEW > Expand storage grows it to the whole card, once
and when the owner asks (docs/api/system.md; VERIFIED on Unit B, 2026-10-03).

Only names the recorder makes, only in its own folder. It never touches a saved
capture, an export or another recording.

**The sums,** which `tests/ppc_rec_test.c` holds after every step of random
recordings (refusals, removals, marks, HOLD, shedding, a card that fills):
`seen = stored + counted only + held`; `stored = written + not written`;
`written = kept + removed`. The same holds in every bucket, and at the end
between the journal's records and the files, read without PacketShark's code
(`tests/pos_capture_rec_read.py`).

## 4. Durability

- Synced every five seconds or 4 MiB: a power cut takes at most that, what was
  still in the queue (a little waits there 0.2 s for more), and what the card
  itself had not committed. H-PERSIST (PACKETSHARK.md §9.21) is the unit's
  evidence for the same calls from SAVE; the recorder's own cadence has **not**
  run on a unit.
- A segment is closed as SAVE closes a file: synced, renamed without replacing,
  the folder synced.
- The helper going (a crash, the shell ending, PacketShark left) closes the
  writer's pipe. The writer closes the segment after its last whole block,
  writes the end (HELPER) and ends. SIGTERM, as at a shutdown, does not end it
  before that.
- A card that fails (full, or an error) is said once and for good, and nothing
  is made or removed after it. A segment the card took part of is closed after
  its last whole block, with a record of what it holds, marked as salvaged. One
  that could not be synced or named stays open, and the recording then gets no
  end: what is really on the card is for the next opening to read. Such a
  recording is said as INTERRUPTED there, not as NO ROOM or CARD.
- A power cut, a kill of the writer itself, or such a failure leaves a recording
  without an end. Opening it closes it (amendment 10, rule 68), in the confined
  helper: torn bytes are cut from the file that was open and from the journal,
  the file is synced and named (or removed when it holds no whole packet), a
  file without its close gets one, a closed file that is not there is journaled
  as gone (its time is then SUMMARY ONLY), and the journal says INTERRUPTED,
  until when, what was cut and how many files were missing. Run again, it finds
  nothing to do.
- A file without its close that cannot be read (a bad place on the card) does
  not keep the rest from opening. It is left as it is, and so is the journal,
  so the next opening tries it again; until then its packets count as not
  written.
- The counts of an end the recorder did not write (HELPER, INTERRUPTED) are
  those of the journal's buckets and of the files, each at least true, and the
  sums of §3 hold. What was lost is said to be not known.
- A finished journal with a wrong byte in its middle is damaged, not torn:
  nothing is cut, and what stands before the byte is read.
- A file is only ever cut, named or removed when it is a plain file of one name,
  the capture identity's, under a name the recorder makes.
- A file is made shorter in one function, `rec_cut()`, and never longer. It
  asks that the open file is the one that has the name in the recording's
  folder at that moment, and that the name is the journal's or a part file's. A
  segment with its final name, a saved capture, an export and a file of another
  recording are refused (`tests/capture_rec_test cut`).
- Only the helper that opens a recording has the system call for it. One that
  captures, records, saves, exports or reopens a capture is ended by its filter
  if it tries (`tests/capture_priv_test`). The writer has it in its own filter,
  for a block or a record the card took only half of.

## 5. The history

One function takes journal records: live as they are written, later as they are
read. So a running recording and the same one opened next week show the same.

Every moment is one of:

| State | Means | On screen |
| --- | --- | --- |
| KEPT | its packets are on the card | can be opened |
| PARTLY | some of its packets are | can be opened, and what is missing is said |
| SUMMARY ONLY | counted; its packets were removed, or were never written | counts and events only |
| NOT RECORDED | HOLD, counting only, or after an interruption | nothing is drawn there |

What a timeline says is what was counted. The busiest flows are *the eight
busiest of each minute*, and the screen says so: a flow that was never among
them is not there.

### How a state is decided

The journal knows ten seconds at a time (a *bucket*), and which file took
which packets only by each file's first and last one. So a state is a
bucket's. The state of an event, a mark or a moment is its bucket's. On the
card are the files whose close the journal holds and, while the recording
runs, the one being written. A file that went missing from the folder without
a record of it is still said to be kept: the journal is what the history
knows.

| The bucket | State |
| --- | --- |
| Packets came, all in kept files | KEPT |
| All in removed files | SUMMARY ONLY |
| Across a removed and a kept file | PARTLY |
| Some not written (the card was behind), the rest kept | PARTLY |
| None written | SUMMARY ONLY |
| Some came on HOLD or while only counting, the rest kept | PARTLY |
| All of them did | NOT RECORDED, though its counts are there |
| **Quiet**: nothing came, and it was watched | as the recording around it: KEPT when the nearest bucket with packets, on either side, has a kept file in it, and when no file ever was; SUMMARY ONLY only when every file around it was removed |
| Quiet, on HOLD or counting only all through (to a second: the counters are read once a second) | NOT RECORDED |
| The one being filled, while it runs | KEPT, with counts of 0 until it is full; NOT RECORDED when HOLD has lasted since it began |
| After the end, or past now | NOT RECORDED |

After an interruption:

| The bucket | State |
| --- | --- |
| The last one of the last file recovery closed | PARTLY: what followed was cut off |
| Counted in the journal, after that file's last packet | SUMMARY ONLY: they never reached the card |
| Not in the journal, with the recovered file lying over it | PARTLY, with counts of 0: there is no count to hold it against |
| Not in the journal, and no file there | NOT RECORDED |

A file that was opened and never closed is not said to be on the card once the
recording is over, also where it began in a bucket a kept file ends in. Its
close, told later by recovery, makes it kept.

The recorder reads its counters once a second, so a bucket's edge is a moment
late: a packet of that moment is counted in the bucket before. When those are
the only ones, in no file of that bucket's, they are in the file that begins
right after it, and the bucket is as that file. The moment past a duration's
end is the last bucket's alike.

Drops do not change a state: a state is about the frames that were seen. A
column says its drops beside it.

**A column** is the buckets that start in it, so the columns of any stretch
add up to it, whatever their number; its peak is the highest of theirs, not a
sum. Its state is about the packets that came in it: all on the card KEPT,
some PARTLY, none SUMMARY ONLY. Quiet buckets and time past the end change
nothing in a column that has packets. A column narrower than a bucket that no
bucket starts in repeats the bucket it lies in and says so
(`PPC_HCF_REPEAT`): it is drawn and never added up. Events and marks are
counted at their own time, in one column only.

**Events** are in time order: NETWORK's and PORT's, marks, and the recording's
own notes a person should see (HOLD and counting only, begun and ended;
packets not written; a clock step; marks that no longer keep their packets).
An event seen again keeps its id, and each time has the words it had then.

**The busiest flows** of a stretch are added up over the minutes that start in
it, each with how many minutes it was among the eight; of a stretch shorter
than that, the minute it lies in.

**Room.** One allocation of a fixed size (§7). It holds a day and a minute, as
the limit is looked at once a second; 2,048 times an event was told, of 512
different events; 256 marks; 256 notes; 1,024 files. When the first is full
the oldest of events *seen again* go, the first of each stays. Whatever is not
kept is counted and said (`events_lost`), and counted where it was: a column
of the timeline still has it, so no hour looks quiet for want of room. Only the
list does not have it. The buckets' own counts are never touched by it.

**A journal may hold anything** that passes its CRC. A number past the day, a
second session, a removal without its close or a record after the end is
ignored and counted (`bad`). A file said to have begun before the one before
it ended is taken to begin where that ended: packets stamped across a step of
the clock can say so, and the file is still there.

**Opening a stretch** reads its kept packets into the buffer, as a reopened
capture: every tab then works on it, the inspector, filters, flows, PORT,
EXPORT. The tables are the stretch's own, not the recording's, and say so. It
ends where the buffer is full, and says where. Going back returns to the same
place on the timeline.

## 6. The screens

Design: DS §59.17 (accepted 2026-12-16). As built; every word is in
`apps/packetshark/psk_rec.c` (tested by `tests/psk_rec_test.c`), what a tap
does is in `psk_tl.c`, the screens are `ui/psk_recview.c` (setup's row, its
sheet, LIVE's panel), `ui/psk_timeline.c` and `ui/psk_tlgraph.c` (the chart).

**Setup.** `Record to the card` is a row of CAPTURE OPTIONS, OFF until chosen
and for the next START alone. Its sheet has DURATION (1, 4, **8**, 24 H),
STORAGE (the five largest of 100 MB to 4 GB that fit the free space less
`PPC_REC_RESERVE`; **1 GB**), WHEN FULL (**KEEP THE NEWEST**, STOP), how long
that lasts at 100, 1 000 and 8 000 packets a second, what it holds, where it
goes, what recordings already take and what ends it. How long it lasts is an
estimate and says so: `PSK_REC_PKT_BYTES`, 130 bytes a packet on the card, a
round figure over what the host measured (§7: 124 in the writer's bench; the
synthetic source's night was 112). The row, TURN ON, START RECORDING:
three taps. FULL and AIR turn it off and say so; turning it on sets stored
bytes back to HEADERS. A start the helper refused keeps the choice. Below 100
MB beside the reserve no budget is offered and the sheet says why; the helper's
own floor (88 MiB free) is lower.

**While it runs.** The state's chip and the header say RECORDING on every tab
(rule 13), HOLD as well as it while it holds. The owner may put the screen out
with the power key and the recording goes on; waking it says so first (rule 64,
`psk_rec_awake()`). Over an ordinary capture the key leaves the screen on and a
notice says why (rule 14). LIVE's first panel has how long
of its duration, how much of its storage, since when packets are kept,
whether the card keeps up (packets not written are counted there), what
happens when it is full, and TIMELINE. STOP stops it; Back, NEW CAPTURE and a
turn of the display ask, and say that it ends. Once it has ended the panel
says why, for each of `enum ppc_rec_end`, what is kept and where, and the
bar's first step is TIMELINE instead of SAVE. After `failed` the line and the
history are of what the card has (§3): what the timeline had answered is let
go and asked again, and the panel and the summary are painted from the new
line. How many files are kept for marks is said while it runs; that marks keep
no more (PROTECT_FULL) is a note at its moment on the timeline.

**The timeline** is a face of LIVE, as CAPTURES and a mark's evidence are; no
new tab. It opens from the panel, from the bar once a recording has ended,
and from CAPTURES for a stored one. WHOLE, 2 H and 20 MIN; a finger chooses a
moment, the steps either side move it; under the chart the chosen stretch:
its state by word, its figures, its events and marks, its busiest flows
(`THE EIGHT BUSIEST OF EACH MINUTE, ADDED UP`).
- *While its recording runs* the timeline can be read and not opened from:
  one helper holds one capture, and memory is the running one's. An event
  whose packet memory still holds opens at once.
- *A stored one* is opened with `hopen`, which ends in `state stopped end`: the
  app is over setup then, with no capture and no summary. What `rec.info` says
  is told first: interrupted, files somebody removed and that their time is
  SUMMARY ONLY, events let go for want of room. For a recording of this
  session the helper sends no `rec.info`, so the last of these is known only
  once it is opened again.
- *OPEN THESE PACKETS* starts a new, confined helper that opens the recording
  (`hopen`) and reads the stretch (`hwindow`). It is then a reopened capture:
  every tab, the inspector and EXPORT work on it, and the header says
  `RECORDED` and its minutes. An event's line opens its own packet in
  INSPECT. Over a capture in memory it asks first. A stretch that is
  refused, or cannot be read, leads back to the timeline with the reason.
- *Back* returns to the timeline as it was, and from there to LIVE, or to
  CAPTURES where a stored recording is closed.

*What the history answers, as it is drawn.* The ten seconds being counted while
a recording runs are kept and have no figures yet: the chart marks them NOW, a
dashed line, and the words say they are still being counted; no silence is
drawn. Where a column has both, its rate is over what was counted. A stretch
is never finer than a minute; where columns repeat a bucket it is counted
once, and said to be of ten seconds. The flows asked for are those of every
minute the stretch touches: `IN THIS MINUTE` when it is one.

**CAPTURES** lists recordings beside captures and exports, with a chip for
each kind that is there. The shell reads names, sizes and dates only, inside a
real folder opened without following a link; it never opens a packet file or
the journal. How long one is comes from its name and its newest file's date,
`ABOUT`, and is left out where the dates do not tell it. Whether one was
interrupted is the helper's to say, once it is opened. DELETE removes the
recorder's own files by their names and then the folder; it refuses the one
being written, and a folder that holds anything else keeps that and is said
to.

**A companion** (rule 71): its request never records, whatever setup had
chosen, and its HOLD and STOP are refused while a recording runs (error 3, "a
recording runs on the unit"). Reading is as before. A recording that its
storage ended is reported with the reason `none`: the contract has no word
for it yet.

**EVIDENCE OUT** exports an opened stretch as any capture, and the history as
two CSV tables (`xs.table` 6 HISTORY, a row a bucket; 7 EVENTS, a row a time
an event was told, a mark or a note), offered where a recording is open: one
this session made, once it has ended, or a stretch of a stored one. Both are
the whole recording's, whatever stretch is open, and the sheet says so: scope
ALL, `badscope` with another or without a recording. Their times count from
START, and their first lines say what a summary is and is not.

## 7. Cost

*(Measured on the build host. No figure is the K230's.)*

### Capture and analysis

What a recording adds to the helper's memory, all of it allocated at START:
the recorder 216 KiB, the history 1.73 MiB, the queue 2 MiB; FLOW's tables
grow by 96 KiB for a minute's busiest flows, recording or not. Figures of the code.

Host figures (the build machine under WSL, `make packetshark-rec-helper-bench`
with 8 s a run, 2026-12-16), never the K230's: synthetic HEADERS traffic, the
lowest processor time of three runs, the host doing other work too.

| Packets a second | Recording | Helper, s of processor | Helper, peak MiB | Writer, s | Writer, peak MiB | Queue at most |
| --- | --- | --- | --- | --- | --- | --- |
| 100 | no | 0.038 | 4.1 | | | |
| 100 | yes | 0.051 | 4.5 | 0.004 | 2.1 | 3 KiB |
| 1,000 | no | 0.057 | 6.1 | | | |
| 1,000 | yes | 0.065 | 7.3 | 0.005 | 2.1 | 25 KiB |
| 8,000 | no | 0.077 | 15.4 | | | |
| 8,000 | yes | 0.091 | 17.6 | 0.013 | 2.1 | 40 KiB |
| 20,000 | no | 0.111 | 21.8 | | | |
| 20,000 | yes | 0.167 | 24.1 | 0.034 | 2.1 | 46 KiB |

In none of them was a packet only counted or not written. The recorder alone
takes 0.12 µs a packet there; the rest of the difference is the queue, the
pipe and cold memory. The generator has no kernel ring, so these runs say
nothing of drops on a live interface.

A journal of four synthetic hours at 20 packets a second was 268 KB.

**An hour on the wall's clock** (the same host, 2026-12-16, the shipped helper,
the synthetic source at 1,000 packets a second, KEEP THE NEWEST in 96 MiB, a
mark every five minutes):

| | |
| --- | --- |
| Packets | 3,600,000 seen, stored and written; none lost, none not written |
| Files | 55 made, 45 of its own removed, 10 kept (5 of them for marks) |
| Written | 400.6 MB; 72.5 MB kept, as the `rec` line said to the byte |
| Helper | 23.9 s of processor (0.7 %); 30.6 MB at most, flat from the fifth minute, when the buffer was full |
| Writer | 2.1 s of processor (0.06 %); 2.1 MB throughout |

### Memory, and its budget

A recording, all of it, has **36 MiB**, provisional (ADR-016 amendment 10,
Consequences). An ordinary capture keeps rule 8's 32 MiB. The final figure is
set from measurements on the K230.

**How it is added up.** Two processes: the helper (the buffer, the analysis
tables, the history, the queue) and the writer, forked from it before anything
is captured. What is held to the budget is the resident memory (VmRSS) of both,
summed. A page both have, such as a library's, counts twice, so the sum is
never less than what is used. `/proc/<pid>/smaps_rollup` tells the two kinds
apart: *independent* memory is the Private pages of each process; *shared* is
the rest, program and library pages and what the writer still has from the
fork. Both processes are closed to everyone but root, so the split needs root.

`tests/pos_capture_rec_memory.py`, in `make packetshark-test`, holds the sum to
36 MiB with the buffer gone round and the queue full (the writer stopped until
packets were refused). On the build host, 2026-12-16, KiB, never the K230's:

| | Independent | Shared | Resident |
| --- | --- | --- | --- |
| Helper | 27,540 | 2,772 | 30,312 |
| Writer | 276 | 1,700 | 1,976 |
| **Together** | 27,816 | | **32,288** (31.5 MiB) |

With each shared page counted once (Pss) it is 28,588 KiB. Filling the queue
added nothing: it is a ring, and its 2 MiB had been gone round already.

That traffic is the synthetic source's, and a network with more hosts and flows
uses more of the tables. All of them are allocated at START, so there is a
bound: the helper's mappings hold 2,256 KiB that run never touched, and its
static buffers some 1,200 KiB (without the 6,400 KiB of the bench mode, which a
session never uses). Were every page of those used, the sum would be some
35,700 KiB, 34.9 MiB: inside the budget.

**It grows for hours, and that is the buffer filling.** Unit B's 3 h 13 min
(2026-12-21) ended with the helper's resident memory still rising, 7.3 to 20.0
MiB. Nothing is allocated for a packet: every table, the packet ring, the
summaries, the history and the queue are allocated at START, and the first two
are left untouched on purpose, so that a page becomes resident when the first
packet lands in it (`ppc_store_init()`). So the two are told apart by one line
of `/proc/<pid>/status`:
- **VmData**, what is allocated, is the same from the first second to the last.
  One that rises is a leak.
- **VmRSS**, what is resident, rises until the buffer has gone round once, and
  then stands still.

`tests/pos_capture_rec_memory.py` holds both. On the build host at 20,000
packets a second: VmData 37,168 KiB in the first second and in the last; VmRSS
10,756 KiB after a second, 30,348 when the buffer had gone round, and the same
to the KiB after it had gone round again.

How long the filling takes depends on the traffic alone. A packet's summary is
96 bytes, and 65,536 of them (6 MiB) are kept; its stored bytes take 8 more, in
16 MiB. *Calculated* from Unit B's figures (59,225 packets, 5.1 a second, 225
bytes of growth a packet, so about 129 in the ring): the summaries are full
after 3.6 hours and the ring after about 7.1, with the helper at 29.3 MiB at
most and some 30.8 with the writer. Unit A measured 30.8 MiB at 8,000 packets
a second, where the ring is full in a minute, and +128 KiB in the 55 minutes
after (H-REC-2). A network this quiet has not been watched to the end on a unit.

The bound is the one above, whatever the length: 34.9 MiB for a recording were
every page of every table used.

A helper that opens a recording, or a stretch of one, captures nothing and has
no writer. It is outside this budget and its memory was not measured.

### The history

`ppc_hist_bytes()` is 1,818,456 bytes (1.73 MiB), allocated once, whatever the
recording's length: 830 KB of it the buckets, 657 KB the flows of each minute,
the rest events, files and room to sort in. A figure of the code, the same on
any 64-bit build.

Host figures (the build machine under WSL, `tests/ppc_hist_test`, 2026-12-16),
never the K230's; the host was doing other work too:

| | |
| --- | --- |
| A day's journal (27,000 records, 2.15 MB) read and fed | 11 to 15 ms, 2 to 3 ms of it the history |
| `hist`, 120 columns of a day, as lines | 0.2 to 0.3 ms |
| `hevents`, a page of 32 deep in a day | 0.02 to 0.03 ms |
| `hflows`, twelve of a day | 0.4 to 0.5 ms |
| A journal of 16 MiB made to be slow | at most 0.55 s |

### What it writes

**Host figures** (2026-12-16, i7-1265U, WSL 2, ext4 on a virtual disk, other
builds running beside it): `make packetshark-rec-bench`, the real writer
process fed as the recorder feeds it, packets of 42 to 94 stored bytes as
HEADERS keeps them, the files with their own blocks and the journal's records
counted. Four runs of 20 s at each rate:

| Packets/s | Bytes/s | An hour (worked out) | write() calls/s | Syncs in 20 s | Not written | Queue, most in use | Writer, of a CPU |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 100 | 12,400 | 45 MB | 5 | 12 | 0 | 2.8 KiB | 0.1% |
| 1,000 | 124,000 | 446 MB | 5 | 15 | 0 | 28 KiB | 0.1% |
| 8,000 | 992,000 | 3.6 GB | 25 | 24 | 0 | 49 KiB | 0.3% |
| 50,000 | 6,200,000 | 22 GB | 104 | 91 | 0 | 95 to 186 KiB | 1.0 to 1.5% |

- A fifth run, while other builds kept the same disk busy, did not keep up at
  50,000: 119,316 of 1,249,534 packets were not written, with the queue full.
  That is what the queue does when syncs take longer than it lasts. The lower
  rates lost nothing in that run either.
- How long the queue lasts is arithmetic: 1.86 MiB for packets, 124 bytes a
  packet. 157 s at 100 packets/s, 16 s at 1,000, 2 s at 8,000, 0.3 s at 50,000.
- `write()` is given 1.000 byte for each byte of the recording: nothing is
  written twice. What the file system writes of its own (its journal, its
  tables) is not in that, and was not measured.
- Flat out, files closed and the oldest removed as it goes, the last sync
  included: 1.6 to 3.1 million packets a second, 204 to 381 MB/s.
- The writer's memory: 4.2 MB at most in the bench, whose own process is small.
  A writer started from a helper shares that helper's pages until one of them
  changes one; that cost is not measured here.

What these writes and syncs do to a card, or to its life, is not known and not
claimed.

## 8. Validation

*(Host only. What is not tested is listed here.)*

### The screens

`tests/psk_rec_test.c`, and the part `recorder` of
`tests/packetshark_app_test.c` (`PACKETSHARK_ONLY=recorder
tests/packetshark_shell_test.sh`, about six minutes for both shapes):
tapped through, against the helper of this tree. A recording on the wall's
clock with the shipped helper; everything that needs hours, or a card that
fails, with the test build on the synthetic source's own clock. It wants some
700 MB beside where it runs (three copies of a night), and removes them. Not
tested: a live interface; a START refused for want of room through the app
(the sheet that offers none is); a unit.

`tests/capture_screen_shell_test.sh` presses the power key in the running shell
over the shipped helper: an ordinary capture, running and on hold, keeps the
screen on; a recording goes on under a dark one, is said first when it wakes,
and ends when PacketShark is left. Not tested: a panel that is really dark, and
what it saves.

### The recorder and the helper

`tests/ppc_rec_test`, `tests/pos_capture_rec_test.sh`: segments, WHEN FULL, protection, buckets,
events and the sums with a card in memory, 400 random recordings each run; then
end to end through the helper's pipe, the files read by a reader that shares no
code with PacketShark and by the host's tcpdump. Four hours pass in seconds on
the synthetic source's own clock (a test build's switch). The writer is stopped
with SIGSTOP to be a card that stands still; its steps are made to fail one kind
at a time (a write, a sync, the journal, a removal), and it is killed. The
helper is told to leave, loses its shell, gets SIGTERM and is killed. The 128
pcapng files of one run were also read by `pcapng_strict.py`, written from the
specification for EVIDENCE OUT: no violation; tcpdump 4.99.1 read them all. As
root (`wsl -u root`) the same test also holds the writer's identity, its
network and its descriptors. Not tested: a live interface, with or without
drops; a card that is really full, or filled from elsewhere (the recorder's rule
for it is, with the card in memory); more than an hour of wall clock. What
units and Wireshark have shown is in §9.

**The history** (`tests/ppc_hist_test`, `tests/ppc_export_test`,
`tests/ppc_fuzz`): recordings are made second by second, and the history, which
sees their journal alone, is held against the seconds themselves: a full day,
one that keeps the newest, an interrupted one, quiet hours, and 150 at random
in each run (20,000 in one run on 2026-12-16, `PPC_HIST_ROUNDS`). Fed live and loaded from the
journal's bytes it gives the same answers. The journals of recordings made on
units A, B and C were read by `tests/pos_capture_rec_read.py` (§9).

### The store: the journal, the writer, recovery

`tests/ppc_rjournal_test`, `tests/capture_rec_test` (a real writer process on a
folder under `out/`), the writer's filter in `tests/capture_priv_test`, the
journal's reader in `tests/ppc_fuzz`, and the block "RECORDER store" in
`tests/packetshark_lint.sh`. The journal's test, the writer's and the fuzz
target also run under the address and undefined-behaviour sanitizers; the
writer's and the filter's were also run as root, where the identity changes.

Not tested on the host:
- **a power cut.** What one may leave was laid out by hand: a part file and a
  journal cut at every byte, with and without zeros behind. Six real ones, on
  units B and C, left recordings that opened whole; none fell in the middle of
  a write (§9);
- **a card**: its sync latency, its errors. ENOSPC and EIO are made at the call,
  in the test build;
- **a capture socket's ring** beside the writer: a shared memory file stands for
  it;
- **riscv64**: units run it (§9); no suite does.

## 9. On units

The checks are H-REC-1 to H-REC-8, H-UI-1 to H-UI-3 and H-WSK-1 to H-WSK-2 of
the one plan for all of PacketShark,
[../../hardware/PACKETSHARK_ACCEPTANCE.md](../../hardware/PACKETSHARK_ACCEPTANCE.md);
its §10 has the results, each for one unit and one build.

- **Passed:** what the card takes (H-REC-1), memory for an hour at 8,000
  packets a second (H-REC-2), reading and opening (H-REC-3), the reserve
  (H-REC-4, twice), five power cuts and an unplanned one (H-REC-6), killed
  processes (H-REC-7), Wireshark (H-WSK-1, H-WSK-2).
- **In part:** the long run (H-REC-5), 3 h 13 min of 8 hours, which the owner
  counts; H-UI-1 and H-UI-2.
- **Not run:** the battery hours, the wakes and the alarm; a live interface
  with drops (H-REC-8); H-UI-3.
