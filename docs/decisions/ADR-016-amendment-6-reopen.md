# ADR-016 amendment 6: reopening a saved capture

Status: **Accepted**, 2026-12-02, by the product owner, who accepted this final text (proposed the same day). It is binding for reopening saved captures from that date. The owner's decisions it is written from are below.

- **What changes:** rule 10 of ADR-016, which says the app lists and deletes saved captures and never opens them. ADR-016 says a change to its rules "is a change to this ADR and needs the owner again"; this is that change, kept in its own file as amendments 1, 4 and 5 were.
- **Implementation:** PacketShark R5, draft pull request #206. Acceptance is of the rules; the implementation is host-tested only and stays a draft until its hardware validation (`docs/apps/packetshark/REOPEN.md` §7).

Date: 2026-12-02
Deciders: product owner (final), AI engineering partner (author)
Depends on: ADR-016 with amendments 1 to 5; the design `docs/apps/packetshark/REOPEN.md`.

## Why

A saved capture can be listed and deleted on the unit, and read only with another tool on another machine. The session record (amendment 5) keeps the account of a capture, and nothing on the unit reads it. Troubleshooting often means looking again at what was captured earlier: the network's devices, the findings, a packet. Without reopening, the unit cannot do that.

Opening a file the app saved changes rule 10, and it raises questions that are not code questions:

- Which captures may be opened. A FULL capture holds payload, and a FULL AIR capture names nearby networks.
- What may be shown of them.
- Who parses the bytes.
- What happens with the record when it is missing, damaged or of another version.

## The owner's decisions (2026-12-02)

The owner chose, in these words:

- **HEADERS and FULL.** "I approve reopening any capture saved by PacketShark, including Ethernet and AIR in both modes."
- **Requirements:**
  - strictly offline and read-only;
  - the original PCAP and JSON preserved;
  - the existing privacy rules applied without weakening them;
  - a FULL capture clearly indicated;
  - never more exposed than was originally retained;
  - ownership, paths, file types and permissions validated;
  - malformed, truncated or incompatible captures rejected safely;
  - the session record loaded when available;
  - missing or older schema versions handled gracefully;
  - navigation preserved;
  - no packets transmitted and no active network operations.

Where the owner did not decide, the author chose:

- **Missing or unreadable record:** the capture still opens, and the screen says what is not known.
- **Marks:** the record's marks are listed, not replayed.
- **Companions:** nothing of a reopened capture is said to a companion.

## What does not change

Rules 1 to 35 of ADR-016 and amendments 1 to 5 stand, except rule 10's "never opened", which the rules below replace.

- **Sending and logging.** Nothing is sent (rule 11), and nothing about packets is logged (rule 12).
- **Confinement.** The helper's privilege, identity, network namespace and system call filter are unchanged (rule 17, amendments 2 and 3). Reopening runs the same drop and the same filter before a byte is parsed.
- **AIR.** Its pseudonyms and minimisation stand (rules 24 to 26), and so does its absence of conclusions (rule 29).
- **SAVE and the record.** Both are written as before (rules 9, 16, 31 to 35).

## The added rules

**36. Only the helper opens a saved capture, by its name, through the captures folder.**

- The app asks with `reopen <name>`, where the name is one SAVE makes (`capture-…pcap`), never a path. The shell never reads a capture or its record.
- As root, before anything is read, the helper opens the file through the captures folder's descriptor without following a link. It requires all of these:
  - a regular file with one name;
  - owned by the capture identity, or by root for captures saved before amendment 2;
  - writable by no group and no other user;
  - no larger than SAVE can write.
- It reads the record beside it under the same checks, at most `PPC_REPORT_MAX` bytes.
- Anything else is refused and said for what it is: not there, not ours, unsafe, too large.

**37. Read-only and offline.**

- Neither file is written, renamed, moved or removed by reopening, and both stay as SAVE left them.
- No interface is opened, no tuner is started, no capture filter is set, and nothing is sent.
- A reopened capture is a stopped capture:
  - SAVE is refused, since it is saved already;
  - MARK is refused, since it is not running;
  - closing it asks nothing, since nothing is lost.

**38. Nothing beyond what was retained.**

- **The file is shown as it was saved, every byte it holds and no more.**
  - A HEADERS capture shows headers.
  - A FULL capture shows its payload.
  - A FULL AIR capture shows network names, as its live FULL capture and its FULL record did (amendment 5's decision).
- **AIR pseudonyms stay pseudonyms.** Stations in the file are already pseudonyms (rule 24), and they are made pseudonyms again with the reopening session's own key, so nothing can be linked across sessions.
- **The record gives figures only.** It gives how the capture was made and how much of it was seen: medium, stored bytes, interface name when plain, start time in UTC, why it stopped, duration, losses, counted only, held, expired before SAVE, and the number of marks. None of its text is passed on.

**39. A FULL capture is said to be one.**

- While a reopened capture is on the screen, its banner says so in the warning tone:
  - `REOPENED FULL CAPTURE: PAYLOAD` (`AND NETWORK NAMES` for AIR);
  - when its record cannot be read, `REOPENED WITHOUT ITS RECORD: IT MAY HOLD PAYLOAD`.
- The header says `REOPENED · SAVED CAPTURE`.

**40. The record is checked before it is believed.**

- **Parsed only once the helper is confined,** and only once the file has been read to its end.
- **Taken only when all of these hold:**
  - it is JSON of the schema;
  - it is of a version this build knows: 1 or 2;
  - it names its own capture;
  - its packet count and size are the file's.
- **Otherwise it is set aside, said for what it is,** and nothing of it is used. It may be missing, damaged, newer, another capture's, not matching, too large or not readable.
- **A damaged or cut-short capture is rejected.** Nothing of it is offered as whole.

**41. Local only.** A reopened capture is not a capture for a companion: `capture.status` and the events report none (amendment 1 unchanged).

## Consequences

- **Saved captures sheet:** OPEN beside DELETE.
- **A reopened capture:**
  - its summary on LIVE comes from the record;
  - NETWORK, PACKETS and INSPECT work on its packets;
  - the header, banner and summary say it is a file.
- **Protocol 10:** the `reopen` command and the `reopened` event. The shell and the helper are installed together.
- **The helper links cJSON** to read the record. cJSON is already the shell's and the image's, so this adds a link, not a dependency.
- **Known limits:**
  - a replay has no direction (this device's MAC is not known), so DIRECTION NOT KNOWN appears and findings that rest on direction may differ from the live capture's;
  - marks are listed from the record, but their evidence and WHEN are not recomputed;
  - a reopened capture cannot be saved again or exported.

## Open questions at acceptance (answered by the text as accepted)

1. **Captures saved by root before amendment 2:** should root-owned files stay reopenable? The text allows it.
2. **A record that does not match:** should a mismatched or another capture's record be shown at all, beyond being said to be set aside? The text does not show it.

## Evidence

Host only, 2026-12-02:

- `tests/ppc_reread_test.c`: the record read back, every way it can be wrong.
- `tests/pos_capture_reopen_test.sh`: the helper end to end. Ethernet HEADERS and FULL, AIR, each record case, each refused file, files unchanged, confinement.
- `tests/pos_capture_priv_test.sh` as root: by owner.
- `tests/psk_summary_test.c` and `tests/packetshark_app_test.c`: the screen.
- Sanitizers and a K230 cross-build.

Nothing has been run on Unit A or Unit B.

## Decision record

| Date | Event |
| --- | --- |
| 2026-12-02 | The owner chose HEADERS and FULL, with the requirements above. Proposed. |
| 2026-12-02 | **Accepted** by the owner as written, including the author's choices (a missing record opens; marks listed, not replayed; nothing to a companion). The two open questions stand as the text answers them: root-owned pre-amendment-2 captures are reopenable; a record set aside is only said to be. |
