# ADR-016 amendment 16: the server name a TLS connection asks for

Status: **Accepted** by the product owner on 2026-12-28, to be built now (choice A). Amends rule 7 for a capture it is chosen for,
and D2 of NEURAL for the host name alone.
Deciders: product owner (final), AI engineering partner (author)

## Why

Phase 6 names TLS server names (SNI) as its last part. A TLS client says in its first message, the
ClientHello, which server it wants, usually in the clear. FLOWS could then say `example.com` beside an
address that no DNS answer in the capture named, as when the DNS itself is encrypted.

Two decisions stand against it, and this one has to change them openly:

- **Rule 7.** HEADERS keeps no TLS payload, and the name is payload.
- **D2** (NEURAL, 2026-11-27): no features from the ClientHello. Its reason was that at this place in the
  network they would describe mostly the unit itself.

## What was found

| Finding | Evidence |
| --- | --- |
| On a switch port the unit sees its own connections, and no other device's | PACKETSHARK.md §2; `other_stations_unicast` in every record |
| One hour on the owner's network, Unit A, 2026-12-25: 24,138 packets, **no packet to or from port 443** over IPv4 or IPv6, and none among the record's services | counted in the saved capture |
| FLOWS names addresses from DNS answers already (256), on the screen only | FLOW.md; `ppc_flow.h` |
| Records and exports never carry a name from a packet, and a lint holds that | EVIDENCE.md, SESSION_RECORD.md |
| A FULL capture holds the name already, unread | rule 7 |
| The helper sees whole frames under HEADERS and cuts them when it stores them. A name can be read without storing the message | `ppc_decode.h` |
| DNS over TCP is followed over several segments without keeping them | `ppc_dnstcp.h` |

So D2's reason still holds. The name is worth reading when other devices' connections are seen, which is
behind a mirror port: MIRROR, built and switched off until H-PROMISC and H-SPAN have passed (amendment 12).

## The proposed rules

- **105. Chosen each time.** `SERVER NAMES`, off, on setup, for one START; never remembered. Setup says:
  `Reads which servers devices ask for. That can show what a person does.` It cannot be asked for from a
  companion or a remote start.
- **106. The name and nothing else.** From a ClientHello the helper reads lengths to find its way, and keeps
  the host name only, at most 253 bytes, checked as a host name; anything else is dropped and counted. No version,
  cipher, extension list, ALPN or fingerprint (JA3, JA4) is kept, counted or shown. **D2 stands for all of that.**
- **107. The stored packet is unchanged.** HEADERS stores the same bytes with and without the choice.
- **108. On the screen, while the capture lives.** At most 256 names, in the helper's memory, gone with the capture.
  Not in the session record, an export, a comment, a reference, a log or an answer to a companion.
  A capture opened again has none.
- **109. Said as what it is.** `ASKED FOR example.com`: SEEN, the client's own words. Not that the server is that one,
  nor that the connection succeeded. With Encrypted ClientHello the name seen may be a stand-in for the real one,
  and nothing always tells it apart; the sheet says so.
- **110. A missing name is not a fault.** No name, a message not seen whole, a full table: counted, never guessed.

## How it would work

A table of 64 connections that have begun and not yet said a name, as DNS over TCP has. TCP to any port, from its
SYN, when the first bytes are a TLS handshake; in order only; let go after 16 KiB or 10 seconds. The parser is
bounds-checked, allocation-free and fuzzed, in the helper (rule 18). FLOWS shows the name before a DNS name and says which
it is. One protocol version. The privileges and the system call filter are unchanged.

## Not in it

QUIC (its first message is scrambled with a key anyone can derive, so it takes cryptography in the helper),
certificates, DTLS, STARTTLS, names in RECORDER, and any list, statistic or alarm made from names.

## Privacy

This is the first time PacketShark would read what a person does on a network that is not plumbing. DNS shows much of
the same today, but names from a mirror port are other people's. The owner of the network must allow it, and at
work those affected may have to be told. Setup's sentence and MIRROR's own confirmation do not replace that.

## Evidence required

**On the host:** names from handshakes made byte by byte, whole, cut at every byte, over two and more segments,
out of order, retransmitted; no name, an address, a name that is not one, two names; not TLS on port 443 and TLS on another;
the stored file byte for byte the same with and without the choice; no name in a record, export, reference, log or
companion answer; fuzzing; the three PacketShark targets; the app in both shapes.

**On the unit:** its own connections to known servers; behind a mirror port, one other device's; the cost at 8,000 packets a second.

## What the owner decided

1. **When: A**, on 2026-12-28. The author had recommended B:
   - A. Build it now. It would show the unit's own connections, and nobody else's.
   - **B. Accept the rules now, and build it once MIRROR is switched on.**
   - C. Reject it. D2 and rule 7 stand as they are, and phase 6 is finished.
2. **What is kept:** names on the screen only, as rule 108 says. It was recommended, built so, and not spoken of apart.

## Where the build departs from the proposed text

None widens what is read, kept or shown.

| Proposed | Built | Why |
| --- | --- | --- |
| A FULL capture opened again can be asked for names | Never | One rule for every file; nothing has to be asked when a file is opened |
| The name in FLOWS' list | On a flow's sheet, `ASKED FOR` | The list shows no DNS names either |
| Nothing said of files under FULL | Setup says that a saved FULL capture holds the packets the names were in | It is so, and *written to no file* would mislead |
| `SERVER NAMES` cannot be asked for from a companion or a remote start | Nor by an SSH session's live capture, for AIR or in a recording | Rules 11, 29 and 59 |

## A note on numbers

Amendments 14 and 15 both have rules 101 to 103. Neither is changed here; this one begins at 105. Until they are renumbered, say
which amendment a rule is from.

## Decision record

| Date | Decision | By |
| --- | --- | --- |
| 2026-12-27 | Proposed, with B recommended | AI engineering partner |
| 2026-12-28 | **Accepted, choice A**: build it now | Product owner |
