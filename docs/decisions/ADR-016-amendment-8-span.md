# ADR-016 amendment 8: MIRROR, the mirror-port mode

Status: **Accepted as the architectural direction** for SPAN by the product
owner on 2026-12-15 (proposed the same day). **MIRROR is designed, not
implemented, not hardware-validated and not available for operational use.**

- **Activation on physical hardware is not authorized.** Rule 3 as amended
  takes effect only after H-PROMISC passes on the unit and the owner
  authorizes it.
- **The MIRROR memory budget in rule 8 is provisional** until H-ETH-1 measures
  what justifies the final values.
- **Nothing in it is implemented on a unit.**

- It changes rule 3 (promiscuous mode) and rule 8 (the memory budget).
- It adds rules 46 to 52.
- Its preconditions are gates that have not run
  ([docs/hardware/PACKETSHARK_SPAN_GATE.md](../hardware/PACKETSHARK_SPAN_GATE.md)).

Design: [docs/apps/packetshark/SPAN.md](../apps/packetshark/SPAN.md).

## Why

On an ordinary switch port a capture sees this device's traffic and other
devices' broadcast and multicast. Most faults a technician chases are on
another device, and that device's unicast reaches only a mirror (SPAN) port or
a tap. Those copies pass the NIC only in promiscuous mode. FLOW (protocol 12)
already counts conversations between others; MIRROR is how they would arrive.

## What does not change

- **Rule 2.** Nothing is transmitted. A mirror port is listened to only. The
  seccomp filter (amendment 3) refuses sending, binding and socket options
  after the drop.
- **Rules 1, 4 to 7 and 9 to 18, and amendments 1 to 7.** No background
  capture and no companion start. HEADERS stays the default. A file is written
  only by SAVE, and there is no upload.

## The changed and added rules

- **Rule 3, amended.** Promiscuous mode is offered only as the MIRROR mode
  (rule 46), only on wired Ethernet, and only after gate H-PROMISC has passed
  on the unit. The ADR's decision record states the build it passed with.
  - It is set by socket membership before the privilege drop, and the kernel
    takes it back when the socket closes.
  - It is never remembered and never the default.
- **Rule 8, amended.** A MIRROR capture may use a larger store than 32 MiB.
  The proposal is 96 MiB in all: 262,144 records and a 64 MiB byte ring under
  HEADERS, plus a FLOW table of 16,384.
  - The figures are set from H-ETH-1's measurement on the unit, and the ADR
    records them.
  - An ordinary capture keeps 32 MiB.
- **46. Modes are kept apart.** A capture is PORT VIEW or MIRROR, chosen on
  setup before START. The mode is named in `start`, on every page, in the
  summary and in the record, and never changes while the capture runs.
  - MIRROR has a sheet of its own at every START. It says what a mirror port
    shows, that only networks the person is authorized to monitor may be
    captured, and what is kept.
  - FULL in MIRROR asks a second time.
- **47. No MIRROR from elsewhere.** A key, a companion, `capture.request_start`
  or a saved setting cannot choose MIRROR. Only a finger on the setup screen
  can.
- **48. The flag is checked after every end.** After a MIRROR capture ends in
  any way, the shell reads the interface's flags without privilege. A
  promiscuous flag left set is shown and logged, and sysd's new
  `network.promisc_clear` clears it when no packet socket holds it. This is
  the only new system method, and it is narrow: it clears, never sets.
- **49. What a mirror shows is said as that.** Every MIRROR statement says
  `AS THE SWITCH COPIED IT`.
  - The record's `losses_not_counted` names `mirror_port_source`.
  - No late decision (an unanswered SYN, a DNS query, a DHCP request) is
    called unanswered in MIRROR until gate H-SPAN has stated how the switch
    mirrors. Until then such a decision is said as "not seen on the mirror".
- **50. PORT's identity on a mirror is not certain.** In MIRROR, PORT's
  headline is `SEEN ON THE MIRROR`, and the identity is INFERRED with both
  readings: this cable's port, or a mirrored port's neighbour. LIVE's line
  and the record say so.
- **51. Counting continues when storing cannot.** When a MIRROR capture falls
  behind, frames that are only counted still update their flow's counts. What
  was stored and what was counted are told apart.
- **52. Companions.** A companion learns that a capture is MIRROR only if
  amendment 1's allowlist is reviewed for it. Until then, `capture.status` is
  as today.

## Consequences

- **New code:**
  - the mode in `start` (a protocol version);
  - MIRROR's sizes;
  - the shell's flag check and sysd's `network.promisc_clear`;
  - PORT's MIRROR headline;
  - a summary and record word.
- **Equipment.** The gates need a managed switch with a mirror port that the
  owner administers, and a traffic source on an isolated link.
- **Privacy.** MIRROR captures other people's traffic. That is the point of
  it, and why rules 46, 47 and 49 exist.

## Evidence

- `PACKET_MR_PROMISC` → `dev_set_promiscuity()`; memberships flushed in
  `packet_release()`: DOCUMENTED (kernel 6.6.36 `net/packet/af_packet.c`).
- PORT's multicast memberships take the same flush path. Their removal was
  VERIFIED on the build host (amendment 7). On the unit: not verified (H-PORT
  is deferred).
- The RTL8152 accepts all frames when `IFF_PROMISC` is set
  (`_rtl8152_set_rx_mode`), and logs it: DOCUMENTED.
- Capacity on the unit: not measured above about 1,100 pps (R2 report §1.2).

## Decision record

| Date | Decision | By |
| --- | --- | --- |
| 2026-12-15 | Proposed with FLOW (protocol 12), which counts conversations between others today; nothing of MIRROR implemented | AI engineering partner |
| 2026-12-15 | **Accepted as the architectural direction for future SPAN development.** The MIRROR memory budget stays provisional until hardware measurements justify final values. Activation of MIRROR on physical hardware is not authorized; all hardware validation stays deferred | Product owner |
