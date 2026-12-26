# ADR-016 amendment 14: a reference capture for each location

Status: **Accepted** by the product owner on 2026-12-26, the device list included. It adds **one new kind of
file** (a reference).

## Why

"What is different from when it worked?" is often the first question on site. WHEN answers it
within one capture, around a mark. This answers it between two: the capture at
hand and one the person kept from the same place on a good day.

## What was found

| Finding | Evidence |
| --- | --- |
| The record SAVE writes already holds DHCP servers, the router they gave, devices with address and role, DNS counts, losses, filter and duration | `ppc_report.c`; a record made on the host |
| It holds only the mean and the largest DNS answer time. That is too little to compare honestly | the same |
| A histogram of 144 bins (8 an octave, 64 us to 16 s) is enough: a rank test on it decided as on the exact times in 97.5 to 100 % of 400 simulated pairs, in 8 settings | simulated on the host |
| WHEN's tests (rank test for times, binomial for shares) and its bounds fit unchanged | `ppc_intel.c` |
| The confined helper may already read a file in the captures folder | `capture_priv.c`; amendment 6 |

## How it goes

1. On a stopped or reopened capture: **COMPARE**, a location typed, for example `OSLO 2ND FLOOR`,
   and **KEEP AS REFERENCE**. A saved capture is opened first.
2. Later, on another: **COMPARE**, then the location. Those with the same
   gateway MAC are listed first and marked `SAME GATEWAY`. The person chooses.
3. One page shows five rows. Each says what the two captures saw, on how much, and `SAME`,
   `DIFFERS` or `CAN'T TELL` with the reason.

## The added rules

- **99. A reference is made by hand.** Never on its own, never from a companion. The capture is Ethernet or
  Wi-Fi from an interface, at least 5 minutes long. AIR, MIRROR, replays and stretches of a recording cannot be one.
- **100. What it holds.** The location's name as typed, when and how long, losses, filter, link; the DNS
  counts and histogram; DHCP servers and gateway (address and MAC); at most 128 devices (MAC, IPv4,
  roles). **No DNS name, packet, payload, port, station name or flow.**
- **101. A file of its own.** `reference-<LOCATION>.json` in the captures folder, 0600, at most 64 KiB, so it
  survives the capture it came from. At most 16. One location has one; a new one replaces it after a
  question. CAPTURES lists and deletes them. It is not in an export.
- **102. Read as hostile.** Only the confined helper reads one, with bounds on every field, as it does a record.
- **103. Like with like.** Another link type or capture filter is `CAN'T TELL` for the rows it touches. So is
  a protocol that was not analysed, or losses that are not known.

## The five rows

| Row | Compared | `CAN'T TELL` when |
| --- | --- | --- |
| **DNS answer time** | medians, by rank test, with WHEN's bound for a difference that matters | fewer answers than WHEN asks for in either |
| **DNS answered and failed** | shares, with losses at both ends of their bound | the same |
| **DHCP servers** | which servers answered, by address and MAC | no DHCP exchange in one of them |
| **Gateway** | address and MAC | not learned in one of them |
| **Devices** | seen now and not then, seen then and not now | see below |

**Different durations.** Shares and medians do not depend on length. Devices do: a short capture sees fewer.
`NOT SEEN NOW` is listed with both durations, and only when the capture now lasted at least half as
long as the reference. `NEW` is always listed, since a longer look may explain it, and that is said.

**Random MACs.** An address with the locally administered bit may change by itself. Such devices are
**counted, never listed** as new or missing, and their MACs are not stored. A known gateway or DHCP
server is compared whatever its address.

## What is never said

No cause, score or verdict. Not "worse", "healthy" or "fault": the reference is only what the person kept.
Every page says: `One capture then, one now. Traffic differs from hour to hour; a difference is not a fault.`
A changed gateway MAC names both readings (a replaced router, or another device answering), as
NETWORK does today.

## Files and versions

- The record gains only `gateway_ipv4` (below). A reference is made from the analysis of the open capture, and a saved
  capture is analysed anew when it is opened: older ones can be references with every row.
- Protocol 17: `ref.look`, `ref.save`, `ref.compare` and their answers.
- The privileges and the system call filter are unchanged.

## Privacy

Everything in a reference but the location's name is in a saved record already. What is new is that it is
**kept by place**, and may outlive the capture: a list of the devices at a named location. Therefore a file
of its own that is listed and deleted, 128 devices at most, no random MACs, and no name a packet gave.

## Not in it

Automatic choice of location, averages over several references, AIR, MIRROR, comparing two references, flows and
ports, and an alarm.

## Evidence required

**On the host:** the same capture against itself is `SAME` in every row; one changed thing at a time changes its
row alone; too little data, unknown losses, another filter; random MACs; durations 5 against 60 minutes; the
false-difference rate on simulated pairs; damaged, cut and oversized references; fuzzing of the reader; the
three PacketShark targets; the app in both shapes.

**On the unit:** two captures at one place on different days, one of them with another DNS server.

## What the owner decided

1. A reference may keep up to 128 devices (MAC, IPv4, roles) with a location's name: **yes**.
   Without them there is no row for new or missing devices.
2. The design is approved for building: **yes**.

## Where the build departs from the accepted text

Found while building on 2026-12-26. None widens what is kept or who may read it.

| Accepted | Built | Why |
| --- | --- | --- |
| A histogram in the session record | None | Opening a capture analyses its packets again, so the histogram is there already, for older captures too |
| USE AS REFERENCE in CAPTURES | KEEP AS REFERENCE in COMPARE | Making one needs the capture open; one place for both |
| `reference-<time>.json` | `reference-<LOCATION>.json` | The shell can list and delete them without reading a file. The name is capitals, digits, `-`, `.`, `_` and Latin letters |
| The gateway from DHCP | This device's own default route first, then DHCP | A capture without a DHCP exchange would have none. `/proc/net/route` is read before the privileges are dropped |
| A DHCP server that is missing `DIFFERS` | Only when a device asked all servers (a DISCOVER) | A renewal asks one server |
| The session record is unchanged | It says `gateway_ipv4` | Found on Unit A: a reopened capture did not know its gateway, so `SAME GATEWAY` was lost. The address is in the capture's ARP and DHCP already |
| Five rows | Six | DNS answered and DNS failed are two shares |

## Decision record

| Date | Decision | By |
| --- | --- | --- |
| 2026-12-25 | Proposed | AI engineering partner |
| 2026-12-26 | **Accepted**: at most 128 devices (MAC, IPv4, roles) with a location's name, and to be built | Product owner |
