# PacketShark: the consolidated switch session (H-PORT, H-PROMISC, H-ETH, H-SPAN)

**Status: PENDING, planned, not run.** All hardware work for PacketShark is
deferred by the product owner (2026-12-15) until the owner asks for it.

No unit is flashed, installed or changed for this session before then, and
no SD card is prepared. Promiscuous mode is **not** offered in any shipped
build (ADR-016 rule 3).

This page puts the gates that need one managed switch into one session, so
the equipment is set up once. The tests themselves are defined in:
- [PACKETSHARK_PORT_GATE.md](PACKETSHARK_PORT_GATE.md) (H-PORT P1-P16);
- [PACKETSHARK_R2_GATE.md](PACKETSHARK_R2_GATE.md) (H-PROMISC, H-ETH-1,
  H-ETH-2, H-SPAN).

What each result decides: [../apps/packetshark/SPAN.md](../apps/packetshark/SPAN.md)
§9 and ADR-016 amendment 8 (accepted as direction 2026-12-15; activation on hardware not authorized).

**The order is now in [PACKETSHARK_ACCEPTANCE.md](PACKETSHARK_ACCEPTANCE.md)**
(2026-12-16): one plan for everything of PacketShark that waits for hardware.
This page stays the definition of its own checks.

## Equipment (the owner's, authorized)

- **Unit A.** A spare card with the development image the owner chooses, or a
  kit with a rollback folder. Record the build's identity.
- **A managed switch the owner administers**, with:
  - LLDP on (CDP if it has it) and RSTP;
  - an access port with a data VLAN and a voice VLAN;
  - **a mirror (SPAN) port** whose source can be one port, then several;
  - readable per-port counters, including the mirror port's drops.
- **Two PCs on the switch** making known traffic between each other, for
  H-SPAN.
- **A traffic source on an isolated link** (a PC with a UDP generator able to
  reach about 148,800 small frames a second, and `iperf3`), for H-ETH. It never
  runs on the owner's production network.
- **A test kit of `pos-capture` that asks for promiscuous mode.** This is
  H-PROMISC's build only. The app still shows OFF, and no shipped build offers
  promiscuous mode.

## Order, and what stops the session

| Step | Gate | Stop if |
| --- | --- | --- |
| 1 | H-PORT P1-P3: memberships, their removal on every end, confinement | P2 fails: a group is left after the socket closes. Then stop: neither PORT nor MIRROR may be offered |
| 2 | H-PROMISC: promiscuous mode set by membership and gone in all five endings (STOP, `kill -9`, cable pull, leaving the app, DISCARD), ten times each | The flag stays after any ending. MIRROR may not be offered (amendment 8, rule 3) |
| 3 | H-ETH-1 and H-ETH-2: where loss starts, whether it is counted, GRO, timestamps | A helper killed by its filter, or a kernel oops |
| 4 | H-SPAN: what the mirror shows (unicast between the two PCs, with promiscuous mode and without), how the switch mirrors LLDP, BPDUs and RAs, losses at over-subscription | Nothing stops it. Its result is a record of what is seen and what is silently lost |
| 5 | H-PORT P4-P16 | As PACKETSHARK_PORT_GATE.md says |

## What the results decide

- **H-PORT P1-P3 pass:** PORT may be called hardware-supported (ADR-016
  amendment 7, rule 42).
- **H-PROMISC passes:** amendment 8's rule 3 can be accepted for the build it
  passed with.
- **H-ETH-1 gives the MIRROR sizes:** amendment 8's rule 8, the store and
  FLOW's table in MIRROR, and where shedding starts.
- **H-SPAN gives MIRROR's wording:** for example, whether the late decisions
  may say "unanswered" (rule 49), and how PORT's identity is said on this
  switch (rule 50).

## Results

Not run. Hardware validation is **pending**.
