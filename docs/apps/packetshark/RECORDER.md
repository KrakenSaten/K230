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
- The counts of an end the recorder did not write (HELPER, INTERRUPTED) are
  those of the journal's buckets and of the files, each at least true, and the
  sums of §3 hold. What was lost is said to be not known.
- A finished journal with a wrong byte in its middle is damaged, not torn:
  nothing is cut, and what stands before the byte is read.
- A file is only ever cut, named or removed when it is a plain file of one name,
  the capture identity's, under a name the recorder makes.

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

### The store: the journal, the writer, recovery

`tests/ppc_rjournal_test`, `tests/capture_rec_test` (a real writer process on a
folder under `out/`), the writer's filter in `tests/capture_priv_test`, the
journal's reader in `tests/ppc_fuzz`, and the block "RECORDER store" in
`tests/packetshark_lint.sh`. The journal's test, the writer's and the fuzz
target also run under the address and undefined-behaviour sanitizers; the
writer's and the filter's were also run as root, where the identity changes.

Not tested:
- **a power cut.** What one may leave was laid out by hand: a part file and a
  journal cut at every byte, with and without zeros behind;
- **a card**: its sync latency, its errors. ENOSPC and EIO are made at the call,
  in the test build;
- **a capture socket's ring** beside the writer: a shared memory file stands for
  it;
- **riscv64**: it compiles with the SDK's compiler, and the C library's calls
  were compared with the writer's filter; it has not run there.

## 9. Hardware work this adds, all pending

To be done in the consolidated session, after the owner asks for it:
- sustained write: a recording at 100, 1,000 and 8,000 packets a second for an
  hour each; packets not written; the queue's high-water mark;
- sync latency on the unit's card, and its effect on the socket's drops;
- power cuts during a recording, as H-PERSIST did for SAVE;
- memory and CPU of both processes over eight hours;
- the panel's and the battery's cost of eight hours in the foreground.
