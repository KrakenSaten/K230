# PacketShark RECORDER: hours on the card, and the minute that mattered

Status: **in development** on branch `feature/packetshark-recorder` (protocol
14). It needs ADR-016 amendment 10 (**proposed**,
[../../decisions/ADR-016-amendment-10-recorder.md](../../decisions/ADR-016-amendment-10-recorder.md)),
so it is not merged before the owner decides. No unit has run any of it.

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
most about 10 MB of it, and typically 2. It is cut never, and torn only at its
end.

**Order on the card.** A segment's close is journaled after its file has its
name; its removal is journaled before its file goes. So the journal never says
a file is there that is not whole, and a file that is there without its record
is found by its name.

## 3. Limits, and what happens at them

| | |
| --- | --- |
| Duration | 1, 4, 8 or 24 hours. 24 is the longest |
| Budget | 64 MiB to 4 GiB, the journal's 16 MiB set aside inside it |
| The card's reserve | 64 MiB always left free, **provisional**: the root file system is the system's too |
| WHEN FULL: STOP | the recording ends and keeps what it has |
| WHEN FULL: KEEP THE NEWEST | its own oldest file goes, then the new one opens. Its time stays on the timeline as SUMMARY ONLY |
| A mark | protects the files with the packets a minute either side of it, while protected files take at most half the budget; after that a mark says it keeps no more |
| The card fills from elsewhere | KEEP THE NEWEST gives its own oldest files back; with none left, or with STOP, the recording ends (NO ROOM) |
| The card is slow | packets wait in the queue, then are not written: counted, named as a gap, the capture untouched |
| The card fails | the recording ends (CARD); what was synced stands |

Only names the recorder makes, only in its own folder. It never touches a saved
capture, an export or another recording.

**The sums,** which the tests hold at every step:
`seen = stored + counted only + held`; `stored = written + not written`;
`written = kept + removed`.

## 4. Durability

- Synced every five seconds or 4 MiB: a power cut takes at most that, and what
  the card itself had not committed. H-PERSIST (PACKETSHARK.md §9.21) is the
  unit's evidence for the same calls from SAVE; the recorder's own cadence has
  **not** run on a unit.
- A segment is closed as SAVE closes a file: synced, renamed without replacing,
  the folder synced.
- The helper going (a crash, the shell ending, PacketShark left) closes the
  writer's pipe. The writer closes the segment, writes why, and ends.
- Only a power cut or a kill of the writer itself leaves a recording without an
  end. Opening it closes it (amendment 10, rule 68): torn tails are cut, the
  open segment is named, and the journal says INTERRUPTED and until when. Run
  again, it finds nothing to do.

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
kept is counted and said (`events_lost`); the buckets' own counts are never
touched by it.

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

Design: DS §59.17 (**proposed**). As built; every word is in
`apps/packetshark/psk_rec.c` (tested by `tests/psk_rec_test.c`), what a tap
does is in `psk_tl.c`, the screens are `ui/psk_recview.c` (setup's row, its
sheet, LIVE's panel), `ui/psk_timeline.c` and `ui/psk_tlgraph.c` (the chart).

**Setup.** `Record to the card` is a row of CAPTURE OPTIONS, OFF until chosen
and for the next START alone. Its sheet has DURATION (1, 4, **8**, 24 H),
STORAGE (the five largest of 100 MB to 4 GB that fit the free space less
`PPC_REC_RESERVE`; **1 GB**), WHEN FULL (**KEEP THE NEWEST**, STOP), how long
that lasts at 100, 1 000 and 8 000 packets a second, what it holds, where it
goes, what recordings already take and what ends it. How long it lasts is an
estimate and says so: `PSK_REC_PKT_BYTES`, 130 bytes a packet on the card,
an assumption (headers of an Ethernet, IPv4 and TCP packet with pcapng's own
bytes around them), not a measurement. The row, TURN ON, START RECORDING:
three taps. FULL and AIR turn it off and say so; turning it on sets stored
bytes back to HEADERS. A start the helper refused keeps the choice.

**While it runs.** The state's chip and the header say RECORDING on every tab
(rule 13), HOLD as well as it while it holds. LIVE's first panel has how long
of its duration, how much of its storage, since when packets are kept,
whether the card keeps up (packets not written are counted there), what
happens when it is full, and TIMELINE. STOP stops it; Back, NEW CAPTURE and a
turn of the display ask, and say that it ends. Once it has ended the panel
says why, for each of `enum ppc_rec_end`, what is kept and where, and the
bar's first step is TIMELINE instead of SAVE.

**The timeline** is a face of LIVE, as CAPTURES and a mark's evidence are; no
new tab. It opens from the panel, from the bar once a recording has ended,
and from CAPTURES for a stored one. WHOLE, 2 H and 20 MIN; a finger chooses a
moment, the steps either side move it; under the chart the chosen stretch:
its state by word, its figures, its events and marks, its busiest flows
(`THE EIGHT BUSIEST OF EACH MINUTE, ADDED UP`).
- *While its recording runs* the timeline can be read and not opened from:
  one helper holds one capture, and memory is the running one's. An event
  whose packet memory still holds opens at once.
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

*(Measured on the build host when the parts are in; no figure is the K230's.)*

### The history

`ppc_hist_bytes()` is 1,783,872 bytes (1.70 MiB), allocated once, whatever the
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

## 8. Validation

*(Host only. What is not tested is listed here.)*

**The history** (`tests/ppc_hist_test`, `tests/ppc_export_test`,
`tests/ppc_fuzz`): recordings are made second by second, and the history, which
sees their journal alone, is held against the seconds themselves: a full day,
one that keeps the newest, an interrupted one, quiet hours, and 150 at random
in each run (20,000 in one run on 2026-12-16, `PPC_HIST_ROUNDS`). Fed live and loaded from the
journal's bytes it gives the same answers. Not tested: the journal of a
recording made on a unit.

## 9. Hardware work this adds, all pending

To be done in the consolidated session, after the owner asks for it:
- sustained write: a recording at 100, 1,000 and 8,000 packets a second for an
  hour each; packets not written; the queue's high-water mark;
- sync latency on the unit's card, and its effect on the socket's drops;
- power cuts during a recording, as H-PERSIST did for SAVE;
- memory and CPU of both processes over eight hours;
- the panel's and the battery's cost of eight hours in the foreground.
