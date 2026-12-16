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

**How it runs.** A recording is an ordinary HEADERS capture with one thing
more: what the buffer took is also handed to the recorder, the same bytes.
Nothing of the capture waits for it.

- **START.** The source is opened, then the folder and the writer are made,
  then the helper leaves root and confines itself. When any of it fails START
  is refused and nothing is left: it was a recording that was asked for.
- **A second.** The recorder is told each second of the session's clock at its
  edge: by the first frame after it, before that frame is counted, or by the
  loop when nothing comes. So a bucket holds its ten seconds exactly, also in a
  replayed file whose hours pass in seconds.
- **A packet.** Its block is made first, so its size is known. The open file is
  closed when it does not fit. With no file open, room is made in the budget
  and the queue is asked whether it takes the packet; only then is a file
  begun. So a file always begins with its first packet, and no file is begun
  for a packet that cannot go into it.
- **The end.** The recording ends where its capture does, and says why. Its
  last file is closed, synced and named, then the journal's last record is
  written (`ending`, then `done`, or `failed`). Meanwhile the stopped capture
  answers as always: SAVE and EXPORT of the buffer work. A helper that is told
  to leave gives this 200 ms; the writer does the rest by itself.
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
| WHEN FULL: STOP | the recording ends and keeps what it has. It is told 512 KiB before the budget is reached, so the packets that come until the capture stops still have room |
| WHEN FULL: KEEP THE NEWEST | its own oldest file goes, then the new one opens. Its time stays on the timeline as SUMMARY ONLY. Only a file the writer has named can go |
| A mark | protects the files with a packet a minute either side of it, while protected files take at most half of what the files may take; after that a mark says once that it keeps no more |
| The card fills from elsewhere | KEEP THE NEWEST gives its own oldest files back, one, then what the card says of it, a mark's files last; with none left, or with STOP, the recording ends (NO ROOM) |
| The card is slow | packets wait in the queue, then are not written: counted, named as a gap on the next packet that is, noted at most every ten seconds, the capture untouched |
| The card fails, or the writer is gone | the recording ends (CARD); what was synced stands, and opening it closes it |
| The clock is set | a file ends there: its packets' times are of one clock. Opening a stretch tells them all by the clock as it was at the end, as SAVE does |
| A storm of events | at most 32 event records and 32 notes a minute; an event over that waits for the next minute. So the journal stays inside its 16 MiB whatever the network does |

Only names the recorder makes, only in its own folder. It never touches a saved
capture, an export or another recording.

**The sums,** which `tests/ppc_rec_test.c` holds after every step of random
recordings (refusals, removals, marks, HOLD, shedding, a card that fills):
`seen = stored + counted only + held`; `stored = written + not written`;
`written = kept + removed`. The same holds in every bucket, and at the end
between the journal's records and the files, read without PacketShark's code
(`tests/pos_capture_rec_read.py`).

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
| SUMMARY ONLY | counted; its packets were removed, or were never written | counts and events only |
| NOT RECORDED | HOLD, counting only, or after an interruption | nothing is drawn there |

What a timeline says is what was counted. The busiest flows are *the eight
busiest of each minute*, and the screen says so: a flow that was never among
them is not there.

**Opening a stretch** reads its kept packets into the buffer, as a reopened
capture: every tab then works on it, the inspector, filters, flows, PORT,
EXPORT. The tables are the stretch's own, not the recording's, and say so. It
ends where the buffer is full, and says where. Going back returns to the same
place on the timeline.

## 6. The screens

Design: DS §59.17 (**proposed**).

- **Setup:** one row, `RECORD TO THE CARD`, OFF until chosen; its sheet has the
  duration, the budget, WHEN FULL, what it holds, how long the budget lasts at
  a few rates, and what recordings already take.
- **While it runs:** LIVE as it is, with the recording's panel: elapsed of its
  duration, kept of its budget, since when packets are kept, and whether the
  card keeps up.
- **The timeline:** a face of LIVE, as CAPTURES and a mark's evidence are. No
  new tab. Traffic over the whole length, what is kept under it, events and
  marks on it; a moment chosen with a finger; what happened then; the busiest
  flows then; OPEN THESE PACKETS.
- **CAPTURES** lists recordings beside captures and exports.
- **EVIDENCE OUT** exports an opened stretch as any capture, and the history as
  two CSV tables (HISTORY, EVENTS).

## 7. Cost

*(Measured on the build host when the parts are in; no figure is the K230's.)*

## 8. Validation

*(Host only. What is not tested is listed here.)*

## 9. Hardware work this adds, all pending

To be done in the consolidated session, after the owner asks for it:
- sustained write: a recording at 100, 1,000 and 8,000 packets a second for an
  hour each; packets not written; the queue's high-water mark;
- sync latency on the unit's card, and its effect on the socket's drops;
- power cuts during a recording, as H-PERSIST did for SAVE;
- memory and CPU of both processes over eight hours;
- the panel's and the battery's cost of eight hours in the foreground.
