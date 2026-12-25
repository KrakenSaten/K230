# ADR-016 amendment 12: MIRROR, the design to build

Status: **Accepted** by the product owner on 2026-12-25, and built switched off. It turns
[amendment 8](ADR-016-amendment-8-span.md) (accepted as direction) into a design
that can be built, and changes it in four places that the code and the kernel
speak against. **MIRROR stays off in every shipped build until H-PROMISC and
H-SPAN have passed on the unit and the product owner turns it on.**

## Why

Most faults a technician looks for are on another device. That device's unicast
reaches the unit only from a switch's mirror (SPAN) port or a tap, and the NIC
passes it only in promiscuous mode. Amendment 8 and
[SPAN.md](../apps/packetshark/SPAN.md) say what the mode is. This says how it is
chosen, ended, held off and told.

## What was found

| Finding | Evidence |
| --- | --- |
| Promiscuous mode leaves with the socket after SIGKILL | **Tested on the build host** (kernel 6.18, a veth pair): 10 of 10. The unit's kernel 6.6.36 has the same path (`packet_flush_mclist`): DOCUMENTED. On the RTL8152: **not tested** (H-PROMISC) |
| Losing the carrier does not lift it; closing the socket does | Tested on the build host. The helper already stops on carrier loss, and that closes the socket |
| `ip link set eth0 promisc off` **cannot** clear a socket's promiscuous mode | Tested on the build host: no effect. In 6.6.36 `__dev_change_flags()` acts only when the administrator's own flag (`gflags`) differs, and a socket never sets that one |
| `/sys/class/net/<if>/flags` shows it; the flag word of `ip link` does not (`ip -d link` shows the count) | Tested on the build host; `dev_get_flags()` in 6.6.36 |
| **A mirror that copies a frame twice would ruin the diagnosis** | Tested on the host with 20,000 synthetic frames through `ppc_signals`: 37 retransmissions; with every frame given twice, 20 us apart, **6,180**. Resets, DNS failures and unreachables double |
| The helper accepts `start ... 1` (promiscuous) today | `ppc_proto.c`, `cmd_start`. The app never sends it, but nothing in the helper refuses it |

Copies are ordinary on a mirror: a switch told to copy two ports both ways
copies a frame between them twice, once going in and once going out.

## What changes from amendment 8

1. **Rule 48's `network.promisc_clear` is dropped.** It could not work (above),
   and it would have been a new privileged method for nothing. The check stays.
2. **The first version keeps today's store** (32 MiB, 65,536 packets, 4,096
   flows), not 96 MiB. Larger sizes wait for H-ETH-1, as rule 8 says.
3. **One confirmation, not two.** The sheet names what is kept, FULL included, so
   FULL does not ask again (rule 46).
4. **Copies are recognised** (rule 88). Amendment 8 did not foresee them.

Rules 46, 47 and 49 to 52 stand otherwise.

## The added rules

- **85. Off, in the helper too.** MIRROR is a build option, `PPC_MIRROR`, 0 by
  default. In such a build the helper refuses a promiscuous `start`, and the app
  has no MIRROR row. The test kit is built with 1 and says `MIRROR TEST BUILD`
  on setup. CI builds and tests both, and a check fails if a release build has it on.
- **86. Wired only, and before the drop.** The helper refuses MIRROR on Wi-Fi,
  AIR and anything that is not Ethernet. The membership is made by libpcap
  before the privilege drop. **The system call filter is unchanged**: no
  `setsockopt` after the drop, and the negative test stays.
- **87. The end is checked, and said truthfully.** The shell reads the interface's
  flags before START and up to one second after every end.
  - Set afterwards and not before: `eth0 is still in promiscuous mode`, in the app
    and the log. The remedy offered is a restart of the unit. The app offers no
    switch that does nothing.
  - Set before START already: that is said, and is not blamed on the capture.
- **88. Copies are counted, shown and kept out of the diagnosis.** In MIRROR a
  unicast IP packet equal to one seen less than 2 ms ago, the link header, VLAN
  tag, TTL and header checksum aside, is a copy.
  - It is stored and listed, marked `[COPY]`. It is left out of findings and of
    flows' counts. The TCP sheet and the record give the number.
  - Broadcast and multicast are never called copies: equal frames there can be a loop.
  - The table is fixed: 4,096 hashes with their times. A packet pushed out of it
    is judged as today.
  - 2 ms is a first value (ASSUMED). H-SPAN measures the real distance.
- **89. What the mirror lost is counted where it shows.** When both ends of a TCP
  connection are seen, and one acknowledges bytes that never arrived here, the
  bytes existed and were not copied or not received. The TCP sheet and the record say
  `ACKNOWLEDGED BUT NOT SEEN: n`. It is a lower bound, not a loss rate, and `LOST`
  stays what the capture socket dropped.
- **90. Whether the mirror works is shown at once.** Until a unicast packet between
  two other devices arrives, LIVE says `NO TRAFFIC BETWEEN OTHERS YET`. After 15 s
  it adds `Is this the mirror's destination port?`. It is an observation, not a verdict.
- **91. Behind another screen and to the card (the owner's choice, 2026-12-25).** MIRROR
  may use *Keep running when I leave* and RECORDER on the same terms as other
  captures. The mark then reads `MIRROR`. This lifts amendment 11's exclusion, and
  RECORDER's refusal of a promiscuous source. RECORDER still keeps HEADERS only.

## The person's way through

Setup's dead `Promiscuous mode OFF` row becomes `Port mode`: `PORT VIEW` or
`MIRROR`. It is PORT VIEW every time the app opens. START with MIRROR opens one
sheet of three short steps:

1. **Switch.** Copy the port you are looking at to this port, both ways. Choose
   one source port. Two source ports give copies.
2. **Cable.** Connect it to the mirror's destination port. The unit may lose its
   own network there, SSH and Companion included: many switches accept no
   traffic in on that port.
3. **What you capture.** `This captures other people's traffic.` Use it only where
   you are authorized. What is kept: HEADERS or FULL, and for how long.
   `START MIRROR` or `CANCEL`.

While it runs, the state in the top row of every page reads `MIRROR`. It cannot be started by
a key, a companion or a saved setting.

## Limits that are said in the app

- **100 Mb/s, one way.** The unit's port receives at most 100 Mb/s. A single
  100 Mb/s port copied both ways can need 200. The rest is lost **in the
  switch**, which alone can count it.
- **`LOST 0` does not mean everything was seen.** The driver does not report what
  the NIC drops (R2 report).
- **The unit is not silent.** PacketShark sends nothing, but the unit's own system
  still asks for an address and answers ARP on that port. MIRROR changes nothing there.
- The switch may leave out LLDP, spanning tree, faulty frames and VLAN tags.

## The end, in every case

| Ending | What lifts promiscuous mode | Evidence today |
| --- | --- | --- |
| STOP, DISCARD, time limit | the helper closes the socket | path in code; H-PROMISC |
| Cable out | carrier loss stops the capture, which closes the socket | path in code; H-PROMISC |
| Helper killed or refused by its filter | the kernel closes the socket | host test with SIGKILL; H-PROMISC |
| Shell killed or crashed | the kernel ends the helper with it (`PR_SET_PDEATHSIG`) | host test in phase 2 (not promiscuous); H-PROMISC |
| Power lost | nothing is kept | - |

## Files and versions

- `start` already carries the field. Copies and rule 89's count are new in the
  helper's state, so the protocol goes to 15; shell and helper ship together, as always.
- The record gains one optional `mirror` object. Earlier records and captures open
  as today, and the `promiscuous` field keeps its meaning.
- `capture.status` is unchanged (rule 52).

## Privacy

MIRROR records who talks to whom among others. HEADERS stays the default. SAVE and
exports keep their privacy levels, and the exports' summary already names a
mirror source. Nothing new leaves the unit.

## Evidence required

**On the host, before the pull request:** real promiscuous mode on a veth pair with
the kit build, through STOP, DISCARD, carrier loss, SIGKILL of the helper and of the
shell, ten times each; refusal in the default build, on Wi-Fi and on AIR; copies
with and without VLAN tag and TTL change, real retransmissions beside them, and
a broadcast loop that is not called copies; fuzzing of the new table; the usual
three PacketShark targets.

**On the unit, before it is turned on:** H-PORT P1 to P3, H-PROMISC, H-ETH-1 and
H-SPAN ([gate plan](../hardware/PACKETSHARK_SPAN_GATE.md)), in that order. H-SPAN
gains three checks: the time between two copies; `ACKNOWLEDGED BUT NOT SEEN`
against the switch's own drop counter; and whether the unit keeps its network on the
mirror port. None of this has been run.

## The owner's choice on rule 91

MIRROR goes on behind other screens and with RECORDER: **yes**. Intermittent
faults on another device are what the mode is for. The cost is that others'
traffic is captured while the screen shows something else, with the mark as the
only sign.

## Decision record

| Date | Decision | By |
| --- | --- | --- |
| 2026-12-25 | Proposed | AI engineering partner |
| 2026-12-25 | **Accepted, rule 91 included.** To be built switched off; turning it on waits for H-PROMISC and H-SPAN and a decision of its own | Product owner |
