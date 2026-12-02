# PacketShark R5: reopening a saved capture

R5 lets PacketShark open a capture it saved earlier, read-only and offline. Its rules are ADR-016 amendment 6, which is **Proposed** until the owner accepts its final text. Host-tested only; no unit was touched.

## 1. What the person does

1. On setup, SAVED CAPTURES › lists the newest captures. Each row has **OPEN** and **DELETE**.
2. OPEN reads the file. LIVE then shows it as a stopped capture:
   - the session summary, taken from its record;
   - NETWORK, PACKETS and INSPECT, working on its packets as for any capture.
3. What the screen says:
   - **Header:** `REOPENED · SAVED CAPTURE`.
   - **Banner:** which file, and what it holds:
     - `REOPENED · HEADERS ONLY`;
     - `! REOPENED FULL CAPTURE: PAYLOAD (AND NETWORK NAMES), AS SAVED`;
     - `! REOPENED WITHOUT ITS RECORD: IT MAY HOLD PAYLOAD`.
4. What is not offered: no SAVE (it is saved already) and no MARK (it is not running).
5. The bar reads FILTER, NEW CAPTURE and CLOSE. CLOSE asks nothing, since the file stays.
6. A file that cannot be reopened returns to setup with why. It may be:
   - not there;
   - not a file PacketShark saved;
   - a link, or writable by others;
   - too large;
   - damaged, cut short or not a capture.

## 2. How it works

```
 doors-shell                           pos-capture (a new helper, as for START)
  saved captures: OPEN    reopen <name>   as root, through the captures folder's descriptor:
  psk_reopen()        ---------------->     the name is one SAVE makes; O_NOFOLLOW; a regular file
                                            with one name, the identity's (or root's), writable by
                                            no one else, no larger than SAVE writes; its record the
                                            same, read whole (<= 192 KiB)
                                          START's own path: lock, tables, the privilege drop, the
                                          system call filter; the file as the source (no interface,
                                          no tuner, no filter); AIR when it is radiotap
                                          the replay, as fast as the loop takes it
                                          at its end: the record parsed (cJSON, now confined),
                                          checked against the file's packets and size
  model.reopened, ro   <-- reopened ---     `reopened name rec version keep medium lost known ...`
```

The helper's side:

- **Who parses.** The shell parses neither file. The helper parses both, and only once it is confined (ADR-016 rule 17).
- **What it reads.** The file is read as it was saved (`keep` FULL in the helper means *every byte the file holds*). What it holds is what was retained, nothing more.
- **AIR.** Station pseudonyms are pseudonymised again with this session's own key.
- **Protocol 10.**
  - `reopen <name>`: a name only, never a path. The parser refuses anything else.
  - `reopened`: the file's name, then what became of the record: `none`, `ok`, `bad`, `newer`, `other`, `mismatch`, `toolarge` or `unreadable`. When `ok`, its figures follow.
  - Everything else is the ordinary line protocol.

## 3. The record read back

- **Code.** `core/pocketpcap/ppc_reread.[ch]`, pure C over cJSON, tested in `tests/ppc_reread_test.c`.
- **When a record is taken.** Only when it is JSON of `doors.packetshark.session`, of version 1 or 2, and names this capture. Its packet count and size must also be the file's.
- **What is taken:**
  - medium and stored bytes;
  - the interface, if it is a plain name;
  - the start time, if it has the UTC form;
  - why it stopped, and the duration;
  - frames seen, lost and whether that is known;
  - frames counted only and held;
  - what left the buffer before SAVE;
  - the number of marks.
- **Any other record** is set aside and said for what it is. No text of it is passed on.

## 4. The summary of a reopened capture

| Line | From | Example |
| --- | --- | --- |
| DURATION | the record | `04:13 · STOPPED BY YOU`; `NOT KNOWN WITHOUT ITS RECORD` |
| COVERAGE | the record, and the file's packets | `! 12 LOST · 3 COUNTED ONLY · 3 000 PACKETS IN THE FILE`; `! LOSSES NOT KNOWN · …`; `NOT KNOWN WITHOUT ITS RECORD · …` |
| SEEN, FINDINGS | the packets, read again | `9 DEVICES · 1 DHCP SERVER`; `2 TO CHECK · READ AGAIN FROM THE FILE` |
| MARKS | the record | `2 IN THE RECORD · NOT REPLAYED` |
| LIMITS | both | `REOPENED FROM A FILE · FULL · LOSS BEFORE CAPTURE NOT COUNTED · 1 204 LEFT THE BUFFER BEFORE SAVE · DIRECTION NOT KNOWN` |
| RECORD | the helper's check | `RECORD READ (SCHEMA 2) · capture-….pcap`; `! NO RECORD BESIDE IT · …`; `! THE RECORD DOES NOT MATCH THE FILE: NOT READ · …` |

A replay loses nothing of a file, so how the capture was seen is never taken from the replay. It comes from the record, or it is said not to be known.

## 5. Tests (host)

| Suite | What |
| --- | --- |
| `tests/ppc_reread_test.c` | <ul><li>A written record reads back with its figures.</li><li>Version 1 reads.</li><li>Each of these is said for what it is, and nothing of it is kept: newer; another capture's; not JSON; cut short; another schema; a figure of the wrong type, negative or fractional; a word out of its set; a capture name that is a path; too large.</li><li>An interface that is not plain, and a time not of the UTC form, are dropped.</li><li>A mismatch is set aside.</li><li>Protocol 10 round-trips.</li></ul> |
| `tests/pos_capture_reopen_test.sh` | <ul><li>Ethernet HEADERS reopens: stopped at its end, every packet, the record's figures, confined, SAVE and MARK refused, both files unchanged, the log naming no file.</li><li>Each record case: missing, damaged, cut, newer, schema 1, another capture's, other packets, too large, writable by others.</li><li>FULL and AIR reopen.</li><li>Refused: cut short, not a capture, a link, a second name, a folder, group-writable, too large, not there, a path, a second reopen.</li></ul> |
| `tests/pos_capture_priv_test.sh` (root) | <ul><li>A capture the identity saved reopens, the helper running as the identity.</li><li>Another user's file is refused (`notours`).</li></ul> |
| `tests/psk_summary_test.c` | <ul><li>Each summary line of a reopened capture, with and without its record.</li><li>Losses not known are never `NO LOSS COUNTED`.</li><li>The words for each record status.</li></ul> |
| `tests/packetshark_app_test.c` (`r5`, portrait and landscape) | <ul><li>OPEN and DELETE on each saved capture.</li><li>OPEN reopens: header, banner and summary from the record.</li><li>No SAVE, no MARK, CLOSE; a companion told of none.</li><li>NETWORK, PACKETS and INSPECT on it.</li><li>FULL said in the warning tone.</li><li>CLOSE asks nothing; both files unchanged.</li><li>Without its record.</li><li>A damaged file refused on setup.</li></ul> |

## 6. Limits

- **No direction.** A replay has no direction: this device's MAC is not in the file. Findings that rest on it (this device's own requests) may differ from the live capture's, and LIMITS says `DIRECTION NOT KNOWN`.
- **Marks.** They are listed from the record; their evidence and WHEN are not recomputed. A window could not know the original's per-second losses.
- **Export.** A reopened capture cannot be saved again or exported.
- **Capacity.** The store holds at most what SAVE could write. A file larger than SAVE writes is refused, so a reopen always fits.
- **Hardware.** Not run on a unit. The replay time of a full 16 MiB capture on the C908 is not measured. Unit B saved one in 1.63 s; reading it back is expected in the same range (ASSUMED).

## 7. Hardware validation (when approved)

On Unit B, with the R5 shell and helper installed together (protocol 10):

1. **Each kind reopens and is said to be what it is:** an Ethernet HEADERS capture, a FULL one, and an AIR HEADERS and FULL one, saved on the unit.
2. **Files unchanged:** both files are unchanged after reopening (sha256 and mtime).
3. **Old captures:** a capture saved before R1 (no record) and one saved before R3 (schema 1) both reopen.
4. **Time and memory:** the time to reopen a full capture, and the helper's RSS.
5. **Confinement:** `/proc` shows the helper as uid 65532 with Seccomp 2, and no interface is opened (no new `psk-mon0`, `/proc/net/packet` empty).
6. **Fingers:** OPEN and DELETE, CLOSE, and navigation on the reopened capture, at Large in both shapes.
