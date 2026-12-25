# ADR-016 amendment 9: exports and pcapng

Status: **Accepted**, 2026-12-16, by the product owner (proposed 2026-12-15).
Implemented by PR #233 and released in Doors 0.7.0. When it was accepted no unit
had run it and Wireshark had not read its files; both have since passed
(docs/hardware/PACKETSHARK_ACCEPTANCE.md §10).

ADR-016 rule 9 says a file is written only by SAVE. This amendment adds
exports beside SAVE under the same conditions. It is kept in its own file.

Design: [docs/apps/packetshark/EVIDENCE.md](../apps/packetshark/EVIDENCE.md).

## Why

A capture's value outside the unit is its evidence:
- the packets a finding, a flow or a device rests on, in a file Wireshark
  opens, with PacketShark's findings as packet comments;
- the infrastructure, flows and findings as tables and a readable report.

Today the only way out is the whole buffer as classic pcap. It carries no
comments and no statistics, and no subset can be chosen.

## What does not change

- **Rules 1, 2 and 11.** Nothing is captured, sent or uploaded by an export.
  Files leave the unit only as saved captures always have: SSH and the card.
- **Rule 7.** HEADERS and FULL keep what they keep; an export holds no more
  than the store held.
- **Amendments 2 and 3.** The helper writes through the captures folder's
  descriptor, under its identity and its seccomp filter.
- **Amendment 5, rules 30 to 35; amendment 7, rule 44.** These are the
  record's privacy rules, and they hold for every export:
  - no DNS name, EAP identity or station identity text in CSV or report;
  - infrastructure neighbours named only (FULL as the file), in the
    neighbour list and in the neighbour events (a changed port, a neighbour
    that left, more than one bridge, a VLAN mismatch) alike;
  - AIR stations by pseudonym.

## The added rules

**53. Exports, beside SAVE.** A person's tap may write an export of a stopped
or reopened capture. Never while capturing, never from a companion, a key
alone or another app.
- The helper writes it into the captures folder, with SAVE's durability: a
  part file, synced, renamed without replacing, the folder synced.
- Its name is one the helper makes: `export-<stamp>-<scope>.<pcapng|pcap|csv|html>`.
- The app lists exports beside captures and deletes them, as it deletes
  captures (rule 10).

**54. SAVE writes pcapng by default.** Classic pcap stays a choice. Reopen
reads both. Captures saved before stay readable.

**55. Packet comments are PacketShark's own words.** They are findings,
marks, the evidence an export's scope names (a finding's packets; a flow's
first packet, handshake, end and last packet, by role), and gaps. Never text
from a packet. No Name Resolution Block is written. Diagnosis codes are not
written as comments, by SAVE or by an export: they stay in the record.

**56. Every export says what it leaves out.** That covers:
- the scope and the filter it was made with. An export of the packets shown
  holds exactly the displayed selection; where that cannot be had, the export
  is refused and says why. No export's scope is ever wider than it says;
- the packets of the scope whose bytes left the buffer (summary only), and
  how many;
- the packets that are gone: counted where the scope names its packets (a
  finding's); for any other scope the file says that packets older than the
  oldest held were not checked, since what they were is no longer known;
- where losses were not counted (R3).

Nothing missing is reconstructed.

**57. Reports keep the kinds.** CSV and the report say of each statement
whether it is ADVERTISED, SEEN or INFERRED. They state no verdict that the
screens do not state.

## Consequences

- Storage: exports take room on the card. The same free-space floor as SAVE
  applies (the size plus 4 MiB).
- The record (schema 5) says the format of the capture it describes.
- The session record writes a neighbour event's port ids and names only
  where rule 44 names the neighbour, as exports do. Before this amendment it
  wrote them as the event carried them. That is a fix to the record, made
  with this amendment, not a change of policy.

## Decision record

| Date | Decision | By |
| --- | --- | --- |
| 2026-12-15 | Proposed with EVIDENCE OUT | AI engineering partner |
| 2026-12-16 | **Accepted.** With it, on DS §59.16 question 5: an export of the packets shown must never hold a broader set than the displayed selection (rule 56 says so now); a condition that cannot be represented exactly refuses the export. Wireshark interoperability and all hardware validation stay pending | Product owner |
