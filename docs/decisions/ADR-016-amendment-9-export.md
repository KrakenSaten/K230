# ADR-016 amendment 9: exports and pcapng

Status: **Proposed**, 2026-12-15, for the product owner's decision.

ADR-016 rule 9 says a file is written only by SAVE. This amendment adds
exports beside SAVE under the same conditions. It is kept in its own file.
Until it is accepted, exports stay on their development branch.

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
  - infrastructure neighbours named only (FULL as the file);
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
diagnosis codes, marks, the evidence a page names, and gaps. Never text from
a packet. No Name Resolution Block is written.

**56. Every export says what it leaves out.** That covers:
- the scope and the filter it was made with;
- the packets of the scope whose bytes left the buffer (summary only) or
  that are gone, and how many;
- where losses were not counted (R3).

Nothing missing is reconstructed.

**57. Reports keep the kinds.** CSV and the report say of each statement
whether it is ADVERTISED, SEEN or INFERRED. They state no verdict that the
screens do not state.

## Consequences

- Storage: exports take room on the card. The same free-space floor as SAVE
  applies (the size plus 4 MiB).
- The record (schema 5) says the format of the capture it describes.

## Decision record

| Date | Decision | By |
| --- | --- | --- |
| 2026-12-15 | Proposed with EVIDENCE OUT | AI engineering partner |
