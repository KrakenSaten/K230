# PacketShark SPAN: the mirror-port mode (architecture)

Status: **designed, not hardware-validated, not available for operational use.**
ADR-016 amendment 8 is accepted as the architectural direction (2026-12-15).
Its MIRROR memory budget is provisional, and activating MIRROR on physical
hardware is not authorized. Nothing here runs on a unit. Promiscuous
mode stays off and is not offered (ADR-016 rule 3). Offering it needs:

- ADR-016 amendment 8 (**accepted as direction**,
  [../../decisions/ADR-016-amendment-8-span.md](../../decisions/ADR-016-amendment-8-span.md));
- the gates in [../../hardware/PACKETSHARK_SPAN_GATE.md](../../hardware/PACKETSHARK_SPAN_GATE.md),
  which have **not been run**.

The design to build is [amendment 12](../../decisions/ADR-016-amendment-12-mirror.md)
(**accepted** 2026-12-25). Where it differs from this page (no `promisc_clear`, copies
recognised, today's store first, one confirmation), amendment 12 is the later word.

What exists today and can be tested on the host:

- FLOW counts conversations between other devices (`PPC_FSC_OTHERS`) wherever
  they come from;
- a test-only synthetic mirror scene feeds it.

## 1. Why

On a switch port the unit sees its own conversations and other devices'
broadcast and multicast (PACKETSHARK.md §2). Most real faults are on another
device, and its unicast never reaches this port. A switch's mirror (SPAN)
port, or a passive tap, copies chosen ports' traffic to the unit. The NIC
passes those copies only when it is promiscuous, since they are addressed to
other MACs.

SPAN is the one capability that turns PacketShark from "my port" into
"that device's problem". FLOW is the analysis it needs most.

## 2. Capture modes, kept apart

| | PORT VIEW (today) | MIRROR (proposed) |
| --- | --- | --- |
| Where the cable goes | an ordinary switch port, a wall jack | a switch's mirror (SPAN) port or a passive tap the person is authorized to use |
| NIC | not promiscuous; six link-layer groups for PORT (amendment 7) | promiscuous (`PACKET_MR_PROMISC`, a socket membership); the six groups are not needed |
| Interfaces | Ethernet, managed Wi-Fi, AIR | **wired Ethernet only** |
| Chosen | default | per capture, on setup, behind its own sheet; never remembered, never the default, never from a companion or a key |
| The unit's own traffic | yes | whatever the mirror copies, plus the unit's own frames |

- **One mode per capture.** The helper's `start` names the mode, and the
  record, the summary and every page name it.
- **No silent switch.** A capture never changes mode while it runs.

## 3. Lifecycle and cleanup

- **Same path as PORT's memberships.** Promiscuous mode is set by libpcap as
  a socket membership before the privilege drop. The kernel takes it back when
  the socket closes (`packet_release` → `packet_flush_mclist` →
  `packet_dev_mc(dev, PACKET_MR_PROMISC, -1)` → `dev_set_promiscuity(-1)`,
  kernel 6.6.36, DOCUMENTED).
  - PORT's memberships take the same flush path. Their removal was VERIFIED
    on the build host's kernel (ADR-016 amendment 7, Evidence).
  - On the RTL8152 both end in the same `rtl8152_set_rx_mode`. **H-PORT P2
    is therefore strong, but not sufficient, evidence for H-PROMISC; both are
    to run in one session.**
- **Seccomp unchanged.** The filter refuses `setsockopt` after the drop. A
  compromised helper can neither turn promiscuous mode on later nor keep it on
  past the socket.
- **A safety net outside the helper (proposed).** After every end of a MIRROR
  capture (STOP, DISCARD, leaving, a helper's death) the shell reads
  `/sys/class/net/<if>/flags`. This needs no privilege.
  - If `IFF_PROMISC` is still set, the app says so on screen and in its log.
  - If no other packet socket holds it, the app asks sysd to clear it. That is
    a new sysd method and part of amendment 8.
  - The kernel already logs every promiscuous set and clear (`r8152:
    Promiscuous mode enabled`, `device eth0 left promiscuous mode`), and the
    gate reads that log.

## 4. Visibility and evidence semantics

- **What MIRROR sees is what the switch copied.** Every page, the summary and
  the record say so: `AS THE SWITCH COPIED IT`. LIMITS and the record's
  `losses_not_counted` add `mirror_port_source`:
  - a 100 Mb/s port mirroring faster or several ports loses at the switch,
    and PacketShark cannot count it (R2 §2.4);
  - the switch's own drop counter is the only witness.
- **Direction.** "This device" is rarely an end of mirrored flows.
  - FLOW's `OWN`, `OTHERS` and `GROUP` scopes stay as they are. In MIRROR,
    OTHERS becomes the default scope of the FLOWS list.
  - An initiator is SEEN only by a SYN. Otherwise it is INFERRED, as today.
- **One-way mirrors.** A mirror of one direction only (RX- or TX-only SPAN)
  gives one-way flows.
  - FLOW marks a flow with packets in one direction only. The DNS and TCP
    diagnosis already calls such a connection "one way" (PACKETSHARK.md §4b).
  - No "unanswered" judgement may be made of a flow whose return direction the
    mirror may not copy. In MIRROR the late decisions (an unanswered SYN, a DNS
    query, a DHCP DISCOVER) are said as "not seen on the mirror", never as
    unanswered, until H-SPAN shows how the switch mirrors.
- **Findings.** The network intelligence's rules (§4c) judge only what would
  pass a switch port. A mirror passes more, so its rules stay valid and
  conservative. Nothing new is judged in MIRROR without its own review.

## 5. PORT on a mirror port: the identity problem

A mirror can copy the mirrored ports' LLDP, CDP, BPDUs and router
advertisements. Some switches do and some do not; this is unknown until
H-SPAN. CONNECTED TO could then name a mirrored port's neighbour instead of
this cable's switch port. In MIRROR:

- PORT's headline becomes `SEEN ON THE MIRROR`. The identity is shown as
  INFERRED with both readings: this cable's switch port, or a mirrored port's
  neighbour.
- Neighbours, BPDUs and routers are listed with the MACs they came from. The
  rule "more than one switch advertises" (amendment 7's NBR_MANY) is expected
  and is a note, not a check.
- The PORT tile and LIVE's PORT line say `MIRROR · IDENTITY NOT CERTAIN`.
- The record writes the mode beside PORT's object, so a reader never takes a
  mirrored neighbour for this port's.

## 6. Performance and memory

| Quantity | Value | Class |
| --- | --- | --- |
| The NIC's ceiling | 100 Mb/s (RTL8152 over USB 2.0): about 8,100 full-size or 148,800 minimum-size frames a second | DOCUMENTED |
| The highest real rate PacketShark has measured on a unit | about 1,100 pps (Wi-Fi); about 206 pps (Ethernet) | VERIFIED |
| Decode + store on the C908 | 688-742 ns a frame (bench, no libpcap dispatch) | VERIFIED |
| FLOW's per-frame cost | host only (`tests/ppc_flow_bench.c`, FLOW.md §6) | host figure, not a device figure |
| Store horizon today (65,536 records, 16 MiB) | about 8 s at 8,100 pps; about 0.44 s at 148,800 pps | ASSUMED (arithmetic) |

**Proposed for MIRROR (amendment 8):**

- **A MIRROR store with its own sizes.** 262,144 records (20 MiB) and a 64 MiB
  byte ring under HEADERS, inside a MIRROR budget of 96 MiB. Today's limit is
  32 MiB (rule 8); the unit has about 900 MB free. That gives about 30 s of
  full-size line rate, and still under 2 s at minimum-size line rate.
- **A FLOW table of 16,384 flows in MIRROR** (today 4,096).
- **Counting-only shedding keeps FLOW's counts.** When the helper falls
  behind, a frame it only counts still updates its flow's bytes and packets
  (one hash probe). The flow is then marked PARTIAL in what was stored, not in
  what was counted. This needs H-ETH-1's measurement of where shedding starts
  before it is tuned.
- **No figure in this section is a device capacity.** H-ETH-1 finds where loss
  starts on the unit, and the MIRROR sizes are set from it.

## 7. Privacy and security

MIRROR captures other people's traffic. Beyond rules 1 to 45:

- **Its own sheet at START, every time.** It says what a mirror port shows,
  that only networks the person is authorized to monitor may be captured, and
  what is kept. HEADERS stays the default. FULL in MIRROR asks again.
- **No companion change.** `capture.status` reports figures only (amendment
  1). Whether it may say `mirror` is for amendment 1's allowlist review.
- **The record names its mode.** DNS names stay out of it, and a station's
  identity text stays out (amendment 7 rule 44).
- **Receive-only.** A mirror port is still listened to, never written to: rule
  2 and the seccomp filter stand.

## 8. What is implemented now, and what waits

| Now (host-side, current architecture) | Waits for amendment 8 and the gates |
| --- | --- |
| FLOW: conversations between others counted and shown (`others` scope), wherever frames come from | a MIRROR mode on setup and in `start` |
| A test-only synthetic mirror scene (`ppc_source_synth.c`) feeding FLOW in tests | promiscuous mode offered on the unit (rule 3) |
| FLOW's per-frame cost measured on the host | the MIRROR store and FLOW sizes (rule 8) |
| This design, the gate plan | the shell's flag check and sysd's clearing method; PORT's MIRROR headline |

## 9. Gates (none run)

[../../hardware/PACKETSHARK_SPAN_GATE.md](../../hardware/PACKETSHARK_SPAN_GATE.md)
puts them in one hardware session with one switch. The order is:

1. H-PORT P1 to P3;
2. H-PROMISC;
3. H-ETH-1 and H-ETH-2;
4. H-SPAN.

H-PROMISC is the technical condition for offering MIRROR. H-ETH sets its
sizes. H-SPAN states what a mirror shows and loses.
