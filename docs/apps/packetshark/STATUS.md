# PacketShark: where it stands

**2026-12-28.** It gathers what the other pages say. Where they differ, they
are right and this page is old. §1 to §6 describe Doors 0.7.0; what came after
it is in no release: stabilisation (§7), a capture behind another screen (§8),
MIRROR, switched off (§9), live to Wireshark (§10), COMPARE (§11), and phase 6:
DNS over TCP (§12), IPv6 neighbour discovery (§13), 802.1X (§14) and TLS server
names (§15). The owner's six phases of 2026-12-25 are on master (#249 to #287), and AIR W2 (§16) followed (#288, #290).
The candidate for Doors 0.8.0, rc1, was made from master before AIR W2 ([notes](../../releases/v0.8.0.md)).

- **2026-12-16:** Unit A ran most of parts A and B of the acceptance plan
  (synthetic traffic, and the owner's LAN).
- **2026-12-18:** the independent audit's remediation was merged, pull request
  #239: [AUDIT_REMEDIATION.md](AUDIT_REMEDIATION.md). H1 was deferred then and
  is fixed since (§7); M5 and M19 are deferred. PacketShark's suites run on GitHub for
  every pull request that touches it.
- **2026-12-21:** Unit B ran the remediation's §8 checklist with master, the
  owner's finger test and a Wireshark check, and H-REC-4 again. All passed.
  PacketShark also saw a real switch's LLDP and STP. The whole of master is
  installed on Unit B.

Results and what is left: [PACKETSHARK_ACCEPTANCE.md](../../hardware/PACKETSHARK_ACCEPTANCE.md)
§10. Where this page and that section differ, that section is right.

## 1. In short

- **Everything planned through RECORDER is on master**: the capture, the
  inspector, MARK and its evidence, AIR, the session record, reopening, PORT,
  FLOW, EVIDENCE OUT and RECORDER. Protocol 14, record schema 5.
- **All of it has run on a unit**: Unit A (2026-12-16, master `6c1d8287`)
  and Unit B (2026-12-21, master `0e01e139`), both beside an installed Doors.
  The 0.7.0 rc2 image has booted on Unit C (2026-12-25).
- **What is left on hardware:**
  - eight hours (H-REC-5): 3 h 13 min run, ended by an unplanned power cut, the
    owner counts it; the battery hours, wakes and alarm not run. Memory: §7;
  - the Ethernet adapter's own loss (H-ETH, H-REC-8);
  - an authorized test network for PORT (part D).

  It is all in one plan:
  [../../hardware/PACKETSHARK_ACCEPTANCE.md](../../hardware/PACKETSHARK_ACCEPTANCE.md).
- The released product is Doors 0.7.0, with everything through RECORDER
  (protocol 14).

## 2. Phase by phase

| Phase | On master | Decided by the owner | Build host | On a unit |
| --- | --- | --- | --- | --- |
| M0 to M12.1 | since #141 (0.5.0 and 0.6.0) | ADR-016, DS §59 | tested | Unit A and Unit B (PACKETSHARK.md §9) |
| N1.0 MARK, N1.1 and N1.2 WHEN | #188, #196 (0.6.0) | accepted | tested | MARK on Unit A; WHEN not |
| AIR, R1 to R5 | #198 to #206 (0.6.0) | amendments 4, 5, 6 | tested | Unit B; 2.4 GHz reception at 62 % is not explained |
| PORT | #229 | amendment 7, DS §59.14 | tested | Unit A (no LLDP there); Unit B with LLDP and STP from an HP 2530. Part D not run |
| FLOW | #231 | DS §59.15 | tested | Unit A (known HTTP transfers); Unit B (§8; a replay's PEAK fixed, #241) |
| Behind other apps, live to Wireshark, COMPARE (§8, §10, §11) | #251, #256, #258 | amendments 11, 13, 14 | tested | Unit A 2026-12-26, in part; H-BG-2 open |
| DNS over TCP, IPv6 ND, 802.1X, server names (§12 to §15) | #259, #260, #285, #287 | amendment 16 for the last | tested | DNS over TCP on Unit A; ND in part; the last two not |
| MIRROR (a mirror port) | built, **switched off** (§9) | amendments 8 and 12; **not authorized** on hardware | tested, on a virtual interface | **not run** (H-PROMISC, H-SPAN) |
| EVIDENCE OUT | #233 | amendment 9, DS §59.16, SHOWN as the list itself | tested; tcpdump reads its files | Unit A (Wireshark 4.6.10, H-WSK-1 and -2); Unit B (§8 H2, Wireshark 3.6.2) |
| RECORDER | #234 | amendment 10 with four clarifications, DS §59.17 | tested; an hour of wall clock | Unit A (H-REC-1 to -4, -7); Unit B (H-REC-4 again after M1; 3 h 13 min of H-REC-5); Unit C (H-REC-6, five power cuts). H-REC-8 not run |

## 3. What RECORDER was accepted as

- 8 hours, 1 GB and KEEP THE NEWEST as the first choices; on for one START
  only; HEADERS only. FULL and AIR recordings are outside the scope.
- It goes on when the owner puts the screen out with PacketShark in front, and
  the first thing said when the screen wakes is that it runs. Leaving
  PacketShark ends it. An ordinary capture keeps the screen on.
- A companion cannot start, hold or stop one.
- `ftruncate` only in the helper that opens a recording and in the writer,
  only on the journal and part files of that recording, only shorter.
- Provisional until a unit is measured: **36 MiB** for a recording in all
  (an ordinary capture keeps 32), and the card's **64 MiB** reserve.

## 4. Limits worth knowing

**For anyone who uses it**
1. **The card has to be expanded before a long recording.** The image's root
   is about 600 MB, with 80 to 160 MB free on the units so far. System >
   OVERVIEW > Expand storage does it, once. Before that setup offers the
   smallest storage or none.
2. **An interface sees its own port.** Broadcast, multicast and the unit's own
   traffic; other devices' unicast only behind a mirror port, which is not
   offered.
3. **`LOST 0` is what was counted.** Frames the Ethernet chip, the USB
   adapter, the air or a switch dropped are not seen by anything PacketShark
   can read (R2_VANTAGE_TRUST.md).
4. **Leaving ends a capture unless the person chose otherwise for it.** Since
   ADR-016 amendment 11 (after 0.7.0, §8) it can go on behind other apps and a
   dark screen; it still ends with the shell. Without the choice, and in 0.7.0,
   Home, or opening another app, ends a
   capture and a recording.
5. **What is saved can be read over SSH** by anyone who can log in as root.
6. A recording keeps headers. Payload is not in it and cannot be found later.
7. The busiest flows of a recording are the eight busiest of each minute; a
   quieter one is in the packets that are kept, not in the history.
8. A finding decided late (a SYN nobody answered) is in a recording's history
   and not on the packet in the file; opening the stretch finds it again.
9. A sideways turn during a capture asks first, and ends it if the answer is
   yes.

**For whoever works on it**
1. The K230's figures are Unit A's (PACKETSHARK_ACCEPTANCE.md §10.1): decode
   and store take 5 to 8 times the host's time, and a recording is whole to
   8,000 packets a second for an hour.
2. PacketShark's suites run on GitHub for every pull request that touches it
   (`.github/workflows/packetshark.yml`: engine, privileged, sanitizers, app).
   Three of their checks failed now and then in December. All three were the
   tests, not the product:
   - the kill test let its last segment grow past what a segment can be;
   - one test tapped a line that had just moved;
   - one looked at the running timeline only once.

   All three are fixed in pull request #242.
3. Two checks depend on the host's speed: a PACKETS poll under 4 ms at 8,000
   packets a second, and the save that is killed midway.
4. The shell and `pos-capture` have to come from the same build.

## 5. What is kept

| What | Where |
| --- | --- |
| Development images, built and checked, **never flashed** | `packetshark-port-3af45385`, `packetshark-flow-6e539b5a`, `packetshark-evidence-4f5e2858`, `packetshark-recorder-fa96a7eb` on the build machine; each can be built again from its tag `hw/…` |
| Screenshots | the branches `pr-assets/packetshark-port`, `-flow`, `-evidence`, `-recorder` |
| Research | `research/packetshark-neural-lab` |

Master's image of 2026-12-21 (`doors-0.6.0-tdisplay-k230-0e01e139.img.gz`, image gate PASS, not flashed) is on the build machine, and its files are installed on Unit B.

The RECORDER image is older than RECORDER as it was accepted: it lacks the
power key's refusal and the confined `ftruncate`. The acceptance run needs a
new image of master.

## 6. What comes next

**Before Doors 0.8.0 can be released:**
1. **H-BG-2, the owner's part:** the mark of a running capture under a finger, on the panel and on an external display
   (§8). The rest of it passed with injected taps on 2026-12-26. Until it has passed, KEEP RUNNING WHEN I LEAVE may not
   be in a release.
2. **The candidate image booted on a unit.**

**Not tested on a unit, and said so in the notes:** 802.1X (§14; needs a port that asks for it, P7), server names (§15),
three of IPv6 neighbour discovery's events (§13), the live stream for an hour, from Linux and with a pulled cable
(H-LIVE-4, §10), a capture behind heavy apps and for an hour (H-BG-3, H-BG-4), and COMPARE between two days (§11).

**Open since 0.7.0:** the battery hours, wakes and alarm of a recording (H-REC-5, H-UI-1); the Ethernet adapter's own loss
(H-ETH, H-REC-8); PORT on an authorized test network (part D), before which it is not called supported.

**After that, the owner's choice; only AIR W2 is started:**
- **MIRROR on** (§9): needs the switch session, H-PROMISC and H-SPAN
  ([PACKETSHARK_SPAN_GATE.md](../../hardware/PACKETSHARK_SPAN_GATE.md)). Server names and FLOWS gain most from it;
- **AIR W2**, Wi-Fi's health: W2.1 and W2.2 are built (§16), W2.3 (many leaves) waits for its test. H-AIR-2 and
  H-AIR-3 are run (2026-12-28,
  [the gate](../../hardware/PACKETSHARK_R2_GATE.md)); 2.4 GHz reception varies from 3 % to 93 % between access points,
  most likely the channel itself (H-AIR-1, not proven), so W2 may not read a missing frame as an event on 2.4 GHz;
- **CHECK and INSIGHT**: small tests the system makes itself, and verdicts from WHEN; needs an ADR and evidence from the
  field. The 10-minute report on Unit B (2026-12-21) suggested two: a station that only asks for one address again and
  again, and STP heard from another bridge than the LLDP neighbour with a root left at the default priority.

## 7. After 0.7.0: stabilisation

Tested on the host; **not run on a unit**, and in no release.

- **H1**: exports of a reopened capture follow the mode it was made in, HEADERS
  where nothing says it ([EVIDENCE.md](EVIDENCE.md) §3).
- **The filter** lets `renameat2` through with no flag or `RENAME_NOREPLACE`
  only, in the helper and in a recording's writer.
- **The drop** fails closed when the kernel refuses to clear the ambient
  capabilities or to make the helper not dumpable, and reads the latter back.
- **Memory** in a long recording rises because the buffer fills, not from a
  leak; at a few packets a second that takes hours ([RECORDER.md](RECORDER.md) §7).
- **NETWORK** says that it judges DHCPv4, with the DHCPv6 messages beside it.
- **PORT**: a CDP neighbour without a device id is no longer reported as
  changed at every announcement.

**A known limit, kept by the owner (2026-12-25):** rule 44 names a neighbour that advertises a
bridge. An IP phone with a switch port in it can advertise one beside its
telephone bit, and a computer's LLDP agent can list one among what it could be
and has not turned on. Such a device is then named in a HEADERS record, CSV
and report, which the rule's own words did not mean ("a phone or a computer
running an LLDP agent"). That real devices do so is ASSUMED, not seen here.
The rule is not narrowed.

## 8. A capture behind another screen (ADR-016 amendment 11)

KEEP RUNNING WHEN I LEAVE, on setup and on LIVE, off for every START. Tested on
the host; H-BG-1 passed on Unit A 2026-12-26, **H-BG-2 is open**. Not to be in a release before
both have passed ([PACKETSHARK_ACCEPTANCE.md](../../hardware/PACKETSHARK_ACCEPTANCE.md) §4, B5).

| Part | Where |
| --- | --- |
| The session and the model change hands when the app is left, and come back when it is opened | `apps/packetshark/psk_bg.[ch]`, `psk_app.c` |
| The mark over every screen, its sheet with STOP, what is said on waking | `ui/shell/shell_live.[ch]`, `app.h` `pocketos_shell_set_live` |
| A turn waits; an app that runs in portrait only asks first; power off says what it ends | `ui/shell/shell.c`, `shell_power_menu.c`, `apps/system/system_app.c` |
| A row in Controls | `ui/shell/controls.c` |
| The first to go when memory runs out | `tools/capture/pos_capture.c`, before the drop |

The helper's privileges, its filter and the protocol are unchanged.

Limits:
- it ends if the shell crashes; a recording is on the card to its last seconds;
- the mark lies over the middle of the top edge, so over part of what an app has
  there: the middle of Browser's address bar in portrait;
- a dark screen shows no mark; the first thing said when it is lit is that the
  capture runs, or how it ended;
- FULL recordings, AIR behind another screen and a capture that survives a shell
  crash are not in it.

## 9. MIRROR, a mirror port's capture (ADR-016 amendment 12)

Off in every shipped build: the helper refuses it and the app does not offer it.
Tested on the host; **not run on a unit**.

| Part | Where |
| --- | --- |
| The switch, `PPC_MIRROR`, 0 | `core/pocketpcap/ppc_proto.h`; the test kit: `make PPC_MIRROR=1` and `-DPOCKETOS_PPC_MIRROR=ON` |
| Copies recognised | `core/pocketpcap/ppc_mirror.[ch]` |
| Acknowledged but not seen | `core/pocketpcap/ppc_signals.c` |
| Port mode, its sheet, the words | `apps/packetshark/` |
| Whether promiscuous mode was lifted | `apps/packetshark/psk_promisc.[ch]` |
| Tests | `tests/ppc_mirror_test.c`, `tests/pos_capture_mirror_test.py` (real interface as root), the `mirror` part of the app test |

Protocol 15. The privileges and the system call filter are unchanged.

Limits:
- a broadcast or multicast frame that the mirror gives twice is counted twice:
  it could be a loop;
- a copy more than 2 ms after its first is judged as traffic (the figure is
  ASSUMED; H-SPAN measures it);
- under IPv6 two identical packets within 2 ms are called a copy even when both
  were sent, since IPv6 has no identification; that is pure acknowledgements;
- the findings' names in the packet list, on LIVE's tiles and in exports still say
  `NO ANSWER` and `NO DNS REPLY`; the sheets and LIVE's lines say `NOT SEEN`;
- the store is an ordinary capture's until H-ETH-1.
- the driver may join segments before the capture sees them (GRO); whether that
  hides copies on the unit is for H-SPAN.

## 10. A capture live in Wireshark (ADR-016 amendment 13)

`ssh root@UNIT doors capture live | wireshark -k -i -`, with a tap on the unit: [LIVE.md](LIVE.md).
Protocol 16. Tested on the host. On Unit A 2026-12-26, from Windows: H-LIVE-1 and H-LIVE-2 passed but for Linux
and pulled cables, and HEADERS kept up with 90 Mbit/s of large frames
([results](../../hardware/PACKETSHARK_ACCEPTANCE.md)).

Changed with it: the capture filter `NOT MY SSH` now goes by the interface's own link-layer
address, so it leaves out SSH over IPv6 too. Before, it left IPv6 in when the unit had an IPv4 address.

Limits: FULL kept up with 25 Mbit/s and not with 50 over a computer's Wi-Fi; the stream carries no
findings and no marks; a record of such a capture says `live_connection` among what was filtered out.

## 11. Compared with a reference (ADR-016 amendment 14)

A stopped or reopened capture can be kept as a named place's reference, and a later one held against
it: [REFERENCE.md](REFERENCE.md). Protocol 17. Passed on Unit A 2026-12-26 but for two captures on different days
([results](../../hardware/PACKETSHARK_ACCEPTANCE.md)).

Limits: one capture against one, so an unusual hour shows as a difference; not for AIR, MIRROR or a stretch of
a recording; the gateway is IPv4 only; a reference keeps 128 devices, and says when there were more.

## 12. DNS over TCP (phase 6, protocol 18)

Messages inside connections to port 53 are paired, timed and counted with those over UDP, in the DNS sheet, WHEN, the
record and COMPARE. The sheet has a line `n MESSAGES OVER TCP`, which also says how many connections could not be
followed whole. INSPECT shows a layer *DNS OVER TCP* when a segment begins with a message. On Unit A 2026-12-26: PASS on eth0 (HEADERS) and wlan0 (FULL), 8 of 8 messages, times within 0.5 ms of what the asking program measured.

- **Nothing new is kept.** HEADERS has kept up to 1,024 bytes of a segment on port 53 since M1.
- 128 connections at once; the one silent longest gives way. No byte is guessed: a connection is let go rather than
  searched for the next message.
- A list row and an export still read as TCP: a segment is not a message.
- A zone transfer's many answers are counted as one, timed at its first.
- DNS over TLS, HTTPS or QUIC is encrypted, and is not told from other traffic.

## 13. IPv6 neighbour discovery (phase 6, protocol 19)

PORT had the routers, their prefixes and disagreements, DHCPv6 and addresses claimed twice since protocol 11. Added: four
events ([PORT.md](PORT.md)): a probed address that is in use, an address and a router this device asked for and did not
hear, and redirects. A device's sheet in NETWORK shows its IPv6 addresses. On Unit A 2026-12-26: a neighbour not heard was told once and an ordinary router raised nothing;
the other three events are tested on the host only.

- **Nothing new is kept or exported but the events**, which are in the record and in exports as PORT's others are. A
  device's IPv6 addresses are on the screen only: not in the record, an export's table or a reference.
- Only this device's own questions are judged. The answers to others are unicast and do not pass a switch port.
- Most DAD probes go to groups this capture does not join (PORT.md): *in use* is seldom seen for other devices.
- A recording made by this version, opened by an older one, may hold event kinds that one does not know.

## 14. 802.1X (phase 6, protocol 20)

PORT had the requests, their methods, the failures and the counts since protocol 11. Added: four events ([PORT.md](PORT.md)):
traffic that arrives although this device did not answer, an EAP-Success, a second authenticator, and MACsec key agreement
(MKA). The ACCESS sheet says *TRAFFIC ARRIVES ALL THE SAME* in place of *THE PORT MAY ADMIT TRAFFIC ONLY AFTER
AUTHENTICATION* once that is seen. **Tested on the host, not on a unit**: that needs a switch port with 802.1X (P7).

- **Nothing new is kept.** HEADERS keeps EAPOL's header and the EAP header, as before; never an identity, a method's data or a key.
- Doors has no 802.1X client. PacketShark answers nothing and tries no login.
- *Traffic arrives* is not judged when this device sent EAPOL itself, when its MAC is not known, or across frames that
  passed unseen, until the switch asks again.
- Behind a desk switch the frame may come from a neighbour there and not through the port; the event says so.
- A recording made by this version, opened by an older one, may hold event kinds that one does not know.

## 15. Server names (phase 6, protocol 21, ADR-016 amendment 16)

`Server names (TLS)` on setup, off for every START. A TLS client says in its first message which server it wants; that
name is shown on the flow's sheet as `ASKED FOR`, SEEN, before a DNS name. FLOWS' last lines count how many were read and
how many TLS connections gave none. **Tested on the host, not on a unit.**

| Part | Where |
| --- | --- |
| The reader: the client's side from its SYN, over segments and records, lengths and the name only | `core/pocketpcap/ppc_sni.[ch]` |
| 256 names by flow, made only when chosen | `ppc_flow_ask_names`, `ppc_flow.c` |
| `names` before `start`; two figures on `flow`, two fields on `flow.detail` | `ppc_proto.[ch]` |
| Tests | `tests/ppc_sni_test.c`, `tests/pos_capture_sni_test.py`, the fuzz target, the `names` part of the app test, lint |

- **Nothing is stored but on the screen.** The packets kept are the same byte for byte; no record, export, log, reference,
  live stream or companion answer has a name (lint, and a test of the files). A saved FULL capture holds the packets themselves.
- On a switch port it shows this device's own connections. Other devices' need a mirror port, and MIRROR is off (§9).
- Encrypted ClientHello may show a stand-in for the real name. QUIC is not read.
- 64 connections wait at once, 16 KiB and ten seconds each. One out of order, begun before the capture or not seen whole
  gives no name.

## 16. AIR W2: health and facts (protocol 22, ADR-016 amendment 17)

NEARBY says how well each access point is heard, what it says itself of its channel and its stations, and what access
points did that is worth a look. **Tested on the host; HEARD, the channel figures and the cost on Unit B from a temporary
folder ([the gate](../../hardware/PACKETSHARK_R2_GATE.md)). Not installed, and no fact has been provoked on a unit.**

| Part | Where |
| --- | --- |
| HEARD, `SAYS`, retries, the four facts | `core/pocketpcap/ppc_air.[ch]` |
| `air.fact`; fields on `air.begin`, `air.bss` and `air.ch`; the evidence kind `air_fact` | `ppc_proto.[ch]`, `ppc_evid.c` |
| The record, schema version 6 | `ppc_report.c`, [SESSION_RECORD.md](SESSION_RECORD.md) §3.9 |
| The words, and the findings list in AIR | `apps/packetshark/psk_air.c`, `psk_net.c` |
| Tests | `tests/ppc_air_test.c`, `psk_air_test.c`, `ppc_report_test.c`, the app test's AIR part, lint |

- A fact is a note, with the ordinary explanations beside it. It opens the frame that showed it.
- No fact names a station, and none rests on something not heard.
- Under HEADERS a saved record has a network's pseudonym, never its name (rule 117).
- Not built: many leaves (W2.3), facts in the CSV and HTML exports, NEURAL on AIR.
