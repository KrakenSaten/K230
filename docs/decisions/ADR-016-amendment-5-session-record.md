# ADR-016 amendment 5: the session record SAVE writes

Status: **Accepted**, 2026-12-01, by the product owner, with the owner's
answers to its questions applied (below; proposed the same day). Binding
for PacketShark's session record from that date. ADR-016 says a change to
its rules "is a change to this ADR and needs the owner again"; this is that
change, kept in its own file as amendments 1 and 4 were. Acceptance is of
the rules; the implementation (PacketShark R1, draft pull request #199) is
host-tested only and stays a draft until its hardware validation
(`docs/apps/packetshark/SESSION_RECORD.md` §6).
Date: 2026-12-01
Deciders: product owner (final), AI engineering partner (author)
Depends on: ADR-016 with amendments 1 to 4; the design
`docs/apps/packetshark/SESSION_RECORD.md`.

## Why

SAVE writes one file, the `.pcap` (rules 9, 10, 16). What PacketShark
worked out about the capture (how much of the traffic it saw, what the
analyses found and on which packets, the marks and what was seen around
them, what it could not see) lives in the helper and goes when the app is
left. An independent architecture review (Fabel 5.2, reported to the owner;
not in the repository) put a persistent session record and report before
further detectors or KPU work: a troubleshooting instrument is only as good
as the account it leaves of what it observed and how well.

ADR-016 has no rule for a second file, and N1.0 says outright that marks and
their evidence "are not written anywhere" (docs/apps/PACKETSHARK.md §4d). A
record changes that, and what is in it is a privacy question of its own:
it is a summary, so it can hold what the `.pcap` no longer holds (packets
that left the buffer), and it is the kind of file people pass on.

## What does not change

Rules 1 to 30 of ADR-016 and amendments 1 to 4 stand. In particular:

- Nothing is written without an explicit SAVE of a stopped capture, after
  the save sheet (rules 9, 16).
- Files go only to the captures folder, through the descriptor prepared at
  START, 0600 in a 0700 folder owned by the capture identity (rule 9 as
  amended).
- Nothing is uploaded or sent (rule 11); nothing about packets is logged
  (rule 12).
- The helper's privilege, identity, network namespace and system call filter
  are unchanged (rule 17, amendments 2 and 3). The record is written with
  calls SAVE already makes.
- AIR's pseudonyms and minimisation (rules 24 to 26), and its absence of
  conclusions (rule 29).

## The added rules

**31. A record is written only by SAVE, beside its capture.**
- When SAVE writes a capture it writes a session record beside it: the same
  name with `.json` for `.pcap`. Nothing else writes a record: not STOP, not
  a timer, not a companion, not leaving the app.
- Both names are picked free together; neither file is written over another.
- The record is written whole under a part name (`O_CREAT|O_EXCL|O_NOFOLLOW`,
  0600, through the folder's descriptor, by the one function that also
  creates the capture), synced, and renamed **after** the capture is: a
  record never has a final name without its capture.
- A record that cannot be written (no space, an I/O error, too large, an
  inconsistent reference) leaves nothing of itself, does not cost the
  capture, and the app says the record was not written and why.
- `quit`, DISCARD or leaving mid-save removes both part files. A helper
  killed outright can leave part files (as before this amendment); the app
  neither lists nor opens them.
- Deleting a saved capture from the app deletes its record (rule 10).

**32. What a record holds.**
- Figures, states and words of the helper's own: the capture's settings,
  counts, coverage and losses, the limits, the findings with the packets
  they rest on, the network's devices, servers and leases (Ethernet), the
  access points, stations and channels (AIR), the marks with their windows
  and rows, and WHEN's comparisons.
- Addresses only as the helper formats them: dotted IPv4, colon MAC, an AIR
  station's pseudonym, a BSSID as sent.
- Packet references by the session's packet number, with where the packet
  is: in the file (and its frame number), not in the file, or expired.

**33. What a record never holds.**
- No text taken from a packet: no DNS name, no DHCP host name, no payload
  byte, no free text of any kind. Its strings are its own words, the
  helper's version, the file's stem and a plain interface name.
- No network name under HEADERS: an access point's name is the session's
  pseudonym of it, the one a HEADERS export writes into the `.pcap`
  (rule 26), its length, and whether it was hidden. **Under FULL** the
  record names access points as its FULL `.pcap` does, by that capture's
  own confirmation (rule 25): the name as the helper's table holds it
  (printable ASCII, other bytes `.`), and no pseudonym (owner's decision,
  2026-12-01). The save sheet says so.
- Never a probed network name (a probe request's), under either mode.
- No real station address under AIR. A station entry that is not in a
  pseudonym's form is withheld and counted, never written (defence in depth:
  the tables hold pseudonyms only, rule 24).
- No pseudonym key, no session secret.
- No verdict. WHEN's comparisons go in as figures, the quality of their
  evidence and why they may abstain, never as "worse" or "better" (N1.2 is
  observation-only until the owner decides otherwise). AIR findings: none
  (rule 29).

**34. Bounded and deterministic.**
- A record is at most 192 KiB; every list in it has a fixed bound, a fixed
  order and a count of what it left out. A record that would not fit is
  refused whole, never cut.
- The same tables give the same bytes: no clock is read while it is built,
  numbers are integers, the writer allocates nothing.
- SAVE reserves room for the largest record before it starts.

**35. The summary after STOP is on the screen, not in a file.**
- When a capture stops, LIVE shows a SESSION SUMMARY built from the figures
  the app already has. It writes nothing; SAVE is still the only way to a
  file, with its sheet, which now also says a summary goes beside the
  capture and what it never holds.

## Consequences

- Needed: `core/pocketpcap/ppc_report.[ch]` (the writer, helper only),
  protocol 9 (one `record` line), `apps/packetshark/psk_summary.[ch]`, the
  panel on LIVE, the record deleted with its capture, tests and lint for
  rules 31 to 35. Done on the R1 branch; host-tested only.
- **Accepted risks, if the owner accepts this amendment:**
  - **The record can outlive the buffer.** It summarises the whole session,
    so it can name a device, an address or an event whose packets had
    left the buffer before SAVE and are not in the `.pcap`. It holds
    nothing the session's HEADERS store did not hold at some moment, and
    every reference says `expired` where that is so. Under AIR this is
    BSSIDs, pseudonyms and counts only.
  - **A record is easy to pass on.** It is small, readable and looks
    harmless. It still holds this network's addresses (Ethernet) and nearby
    access points' BSSIDs (AIR), which can be looked up in public databases
    (amendment 4's accepted risk). The save sheet says what it holds; it
    is as readable over SSH as the capture (rule 16).
  - **A pseudonym of a name made from the table's copy.** The table keeps a
    network's name with every byte that is not printable ASCII as `.`; the
    record's pseudonym is made from that copy, so for such a name it can
    differ from the one in the `.pcap`. Under HEADERS the name itself is
    never written.
  - **A FULL AIR record names nearby networks**, phone hotspots carrying
    personal names included, in a small file that is easy to pass on. The
    FULL `.pcap` beside it already holds them by the same confirmation.
  - **Part files after a kill.** As before.

## The owner's decisions (2026-12-01), as applied

1. **FULL and network names: yes.** A FULL AIR record names networks as its
   FULL `.pcap` does (rule 33 as written above). HEADERS records keep the
   pseudonym only.
2. **DHCP host names: no.** The record carries no text from a packet;
   Ethernet devices and leases appear by address only.
3. **Integrity: not now.** The record names its `.pcap` by name, packet
   count and size. A SHA-256 of the file is a later, separately reviewed
   step (new code in the helper).
4. **Rules 31 to 35 accepted** with the answers above.

## Evidence

- Host (WSL Ubuntu 22.04, x86-64, GCC 11.4), 2026-12-01: `make
  packetshark-test` and `make packetshark-san-test` (ASan and UBSan) pass,
  with the new `ppc_report_test`, `psk_summary_test` and
  `pos_capture_record_test.sh`; the simulator's `packetshark_app_test`. The
  results are in the pull request and in
  `docs/apps/packetshark/SESSION_RECORD.md` §5.
- The system call filter (amendment 3) is unchanged and every helper test
  runs under it, the record's included.
- On Unit B, 2026-12-01: rules 31 to 35 held on managed Wi-Fi, AIR HEADERS and AIR FULL. A HEADERS record held no network name, and its pseudonyms were the file's. The FULL record named networks as its file did. No real station address and no packet text appeared in any record. A full folder was refused with nothing left behind, and DELETE removed the record with its capture (SESSION_RECORD.md §6.1). Ethernet was not run (no carrier).

## Decision record

| Date | Event | By |
| --- | --- | --- |
| 2026-12-01 | Proposed with PacketShark R1 (draft pull request KrakenSaten/K230#199) | AI engineering partner |
| 2026-12-01 | Owner's answers: FULL records name networks; no DHCP host names; no checksum for now. Rule 33 rewritten for FULL and applied in the writer, its tests and the save sheet | product owner (decisions), AI engineering partner (text) |
| 2026-12-01 | **Accepted** with those answers | product owner |
