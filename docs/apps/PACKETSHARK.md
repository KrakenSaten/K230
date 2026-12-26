# PacketShark: a packet analyzer for Doors

**Status: IMPLEMENTED, M0 to R5 on master and in Doors 0.6.0 (M10, Wi-Fi capture in managed mode, merged by pull request #146 on 2026-11-18; M11.1, the DNS and TCP diagnosis (§4b), by pull request #149 on 2026-11-18); M12.1, the network intelligence (§4c: devices, DHCP, ARP, findings with their evidence), merged by pull request #185 on 2026-11-24; N1.0, MARK and a mark's evidence (§4d), merged by pull request #188 on 2026-11-25 and validated on Unit A on 2026-11-25 and 2026-11-26 (§9.16), its wide back target enlarged by pull request #191 (§9.15); N1.1 and N1.2, the intelligence engine and WHEN (§4e), merged by pull request #196 on 2026-11-28; AIR W1, Wi-Fi monitor capture on a USB adapter (§2a), merged by pull request #198 on 2026-12-01; R1.0 and R1.1, the session record SAVE writes beside the capture and the summary after STOP (§4f), merged by pull request #199 on 2026-12-01, validated on Unit B on 2026-12-01 except Ethernet (no cable; §9.19), with ADR-016 amendment 5 accepted by the owner on 2026-12-01; R3, R4 and R5 merged by pull requests #204, #205 (2026-12-02) and #206 (2026-12-03). The line-rate gate on Unit A is not started.** Milestones M0 to M9 of the design package are on master: the capture library and helper, the app with its live counters, traffic graph and protocol distribution, the packet list with its display filter and sort, the inspector and pins, signals, SAVE and the saved captures, the wide layout and the keys. They were developed as four stacked pull requests (#136 M0 to M3, #137 M4, #138 the Large-text fix, #139 M5 to M9) and integrated into master together by the consolidated pull request #141, which supersedes them (§9.6). The limits in §10 still apply, and line-rate behaviour is unmeasured until the line-rate gate. ADR-016 (ownership, privilege, privacy) is **ACCEPTED** (2026-11-16) subject to its documented security constraints, and the explicit libpcap dependency is approved (2026-11-16). DS §59 (protocol colours, dense rows, navigation, launcher place and icon) is **ACCEPTED** (2026-11-16) as the visual baseline; deviations are recorded in DS §59.11. The owner accepted four decisions on 2026-11-15: the helper owns the packets and the shell keeps at most 48 rows (D1), the helper runs at nice 5 (D5), HEADERS is the default for what is kept (D7), and captures stay in memory until SAVE (D10).

PacketShark captures the traffic an Ethernet or Wi-Fi interface sees, counts it, lists, decodes and filters it, marks what looks wrong, and saves a stopped capture when asked. It is **receive-only**: it never transmits, injects, spoofs or redirects anything.

Contents:

1. What is in this version, and what is not
2. What the unit can see
3. Architecture
4. What is kept, and for how long
5. Privilege
6. The line protocol
7. The screens
8. Building and running
9. Validation
10. Known limits and open items

The design package these milestones implement (product spec, architecture, UI/UX, implementation plan, decision log) was written before the code, outside the repository; the parts that bind the code are in ADR-016, DS §59 and this document. The mockups are in [../design/packetshark/](../design/packetshark/).

---

## 1. What is in this version, and what is not

Where all of it stands, its limits and what comes next, on one page:
[packetshark/STATUS.md](packetshark/STATUS.md). Everything that waits for
hardware: [../hardware/PACKETSHARK_ACCEPTANCE.md](../hardware/PACKETSHARK_ACCEPTANCE.md).

| Milestone | Scope | State |
| --- | --- | --- |
| M0 | ADR-016, DS §59, this document, the mockups, the libpcap dependency declaration | Done; ADR-016, DS §59 and libpcap accepted 2026-11-16 |
| M1 | `core/pocketpcap`: the decoder, the row formatter, the `.pcap` reader and writer; `pos-capture decode` | Done, host-tested |
| M2 | `pos-capture session`: live, replay and synthetic sources, the bounded store, counters and bins, the line protocol, the lock, the privilege drop, `pos-capture bench` | Done, host-tested; on Unit A see §9 |
| M3 | The app: setup, START, live counters, HOLD, STOP, DISCARD, the error panel, the launcher entry, the screen kept on | Done, host-tested; on Unit A see §9 |
| M4 | Traffic graph (60 s, logarithmic, stacked by class), a tappable second and its readout, protocol distribution; the per-frame cost measured | Done, host-tested; on Unit A see §9.3 |
| M5 | Packet list, display filter, sort | Done, host-tested; on Unit B see §9.4 |
| M6 | Packet inspector, pins | Done, host-tested; on Unit B see §9.4 |
| M7 | Signals: DNS failures, resets, retransmissions, unreachables, unanswered SYNs | Done, host-tested (§4a, §9.1); on Unit B see §9.5 |
| M8 | SAVE and saved captures | Done, host-tested (§4, §9.1); on Unit B see §9.5. **One file is written, only by a confirmed SAVE of a stopped capture** |
| M9 | Landscape layout of its own, keyboard keys, final icon | Layout and keys done, host-tested (§7, §7a); the layout seen on Unit B (§9.5), the keys not (no keyboard there). The icon is the one the owner accepted with DS §59.8, unchanged |
| M10 | Wi-Fi capture in managed mode: Wi-Fi chosen like Ethernet when it is associated (§2a) | Done, host-tested; on Unit B see §9.7. Numbered M10 by the owner (brief and confirmation, 2026-11-18) |
| M11.1 | Protocol intelligence: DNS transactions (query and answer paired, response time, NXDOMAIN and SERVFAIL, unanswered queries) and TCP connections (handshake and its time, resets by kind, retransmissions by kind), in SIGNALS, a diagnosis sheet and INSPECT (§4b) | Done, host-tested; on Unit B (not installed) see §9.8. Protocol 4. Pull request #149 (merged 2026-11-18) |
| M12.1 | Network intelligence: the devices seen, DHCP exchanges, servers and leases, ARP pairs, conflicts and moves, and a list of findings each with its evidence, on a network overview reached from LIVE (§4c) | Done, host-tested; on Unit B (not installed) see §9.9. Protocol 5. Pull request #185 (merged 2026-11-24) |
| N1.0 | MARK: one tap on LIVE marks a moment; the evidence page says what the capture saw of DHCP, ARP and DNS in the minute before and after it, how much of each window was watched, and links each observation to its packet (§4d). CPU only; no model, no score | Done, host-tested (§9.1); on Unit A 2026-11-25 and 2026-11-26, the second time by the owner's fingers (§9.16). Protocol 6. Pull request #188 (merged) |
| N1.1 | The intelligence engine's first slice ([neural/N1.1.md](packetshark/neural/N1.1.md)): deterministic before/after comparisons around a mark on packet time, loss-aware, with quality and abstention reasons; six replay fixtures; INSIGHT and WHEN mockups. Fed by N1.0's observations | Done, host-tested: `core/pocketpcap/ppc_intel.[ch]` and its test (`make packetshark-test` runs it); linked into the helper since N1.2, never into the shell. Pull request #196 (merged 2026-11-28), with N1.2 |
| N1.2 | WHEN, observation-only: the engine linked into the helper, protocol 7 (`intel`), and on a mark's page the minute before and after compared in five figures (DNS answer time, DNS answers seen, DNS failures, DHCP DISCOVERs, ARP requests), each with how well it was seen and why it cannot be told when it cannot; no verdict words (§4e). Before it, a controlled bench of the engine on real protocol exchanges ([neural/N1.2.md](packetshark/neural/N1.2.md)) | Done, host-tested; **not run on a device**. Protocol 7. Pull request #196 (merged 2026-11-28) |
| AIR W1 | Wi-Fi monitor capture on a USB RTL8822BU adapter (rtw88), receive-only: radiotap and 802.11 decoded, stations by pseudonym, the tuner the one process that changes a channel; NEARBY in NETWORK's place ([packetshark/WIFI_MONITOR.md](packetshark/WIFI_MONITOR.md); ADR-016 amendment 4, accepted 2026-12-01) | Done, host-tested; on Unit B the gate `docs/hardware/AIR_W1_GATE.md` was run (13 of 14 checks pass, G9 partly). Protocol 8. Pull request #198 (merged 2026-12-01) |
| R1.0 | The session record: SAVE writes, beside the `.pcap`, a JSON record of the same name: the capture's settings, counts, coverage and losses, its limits, the findings with the packets they rest on (each in the file, not in it, or expired), the devices, servers and leases or AIR's access points, stations by pseudonym and channels, the marks with their windows and rows, and WHEN's figures without a verdict; no packet text, no host name, no network name under HEADERS. Bounded (192 KiB), deterministic, written whole and renamed after the capture ([packetshark/SESSION_RECORD.md](packetshark/SESSION_RECORD.md); §4f) | Done, host-tested; on Unit B see §9.19 (Ethernet not run). Protocol 9. ADR-016 amendment 5 accepted 2026-12-01. Pull request #199 (merged 2026-12-01) |
| R1.1 | The session summary: after STOP, LIVE opens with SESSION SUMMARY (duration and why it stopped, coverage and loss, devices or networks, findings, marks, limits, and the record SAVE writes or wrote), in both shapes; SAVE unchanged (§4f) | Done, host-tested; on Unit B in both shapes at Large (§9.19). Pull request #199 (merged 2026-12-01) |
| R2 | Vantage and trust: what the measurements cover and where they stop; the losses PacketShark cannot count (below the packet socket, on the air, at a mirror port); limitations, suspicions, ranked fixes and a hardware gate ([packetshark/R2_VANTAGE_TRUST.md](packetshark/R2_VANTAGE_TRUST.md), [../hardware/PACKETSHARK_R2_GATE.md](../hardware/PACKETSHARK_R2_GATE.md)) | Research, host only; its fixes 1 and 6 done in R3; of its gate, H-PERSIST passed on Unit B (§9.21), the rest not run |
| R3 | Trust and durability: no screen or record claims every frame was seen. `NO LOSS COUNTED` replaces `EVERY FRAME SEEN` (summary, evidence windows), WHEN says `WATCHED · NO LOSS COUNTED`, LIMITS names where a loss is not counted, and the record (schema version 2) says where losses are counted (`loss_counted_at`) and where not (`losses_not_counted`). SAVE publishes with `RENAME_NOREPLACE` and syncs the folder, and a failed folder sync is a failed save. START removes abandoned part files, narrowly (§4f, [packetshark/SESSION_RECORD.md](packetshark/SESSION_RECORD.md) §2) | Done, host-tested (§9.20); on Unit B, H-PERSIST passed (§9.21). Schema version 2 and the wording accepted by the owner 2026-12-02. Pull request #204 (merged 2026-12-02) |
| R4 | Findings and navigation: three tabs, LIVE, NETWORK and PACKETS (INSPECT is PACKETS' second page in the tall shape); NETWORK is the network overview, or NEARBY for AIR, as a tab of its own; every finding in one list - the events, the diagnosis worth a look and the per-packet findings - each with its observation and severity, its evidence (or that it has left the buffer), its limits and what else it could be; a device opens what names it; Back from a way to packets returns where it was taken from, the sheet, the scroll and the person's own list filter back; the summary's lines lead to their details ([packetshark/R4_NAVIGATION.md](packetshark/R4_NAVIGATION.md)) | Done, host-tested (§9.22); the owner's finger test on Unit B passed (§9.23). Navigation accepted by the owner 2026-12-02. No helper, protocol or record change. Pull request #205 (merged 2026-12-02) |
| R5 | Reopen: a saved capture opened again, read-only and offline. OPEN beside DELETE among the saved captures; a new helper replays the file by its name through the captures folder (checked: a plain file of the capture identity, no link, writable by no one else, no larger than SAVE writes), confined before a byte is parsed; its record read back and checked before it is believed; the summary from the record, NETWORK, PACKETS and INSPECT from the packets; FULL said in the warning tone; no SAVE, no MARK, nothing to a companion. Protocol 10 ([packetshark/REOPEN.md](packetshark/REOPEN.md); ADR-016 amendment 6, accepted 2026-12-02) | Done, host-tested (§9.24); on Unit B (§9.25) every check passed after one fix; the finger test skipped by the owner. Protocol 10. Pull request #206 (merged 2026-12-03) |
| PORT | Infrastructure intelligence: the switch's own protocols (LLDP with its 802.1, 802.3 and LLDP-MED TLVs, CDP, STP/RSTP/MSTP, 802.1X/EAPOL), VLANs on frames, and IPv6's infrastructure (ND, RA, DHCPv6, duplicate addresses, conflicting routers), received through six link-layer memberships of the capture socket and correlated into a PORT tab: switch, port, VLAN, power, access, spanning tree, routers, each said as ADVERTISED, SEEN or INFERRED, with its packet ([packetshark/PORT.md](packetshark/PORT.md); §4g) | Host-tested; ADR-016 amendment 7 and DS §59.14 **accepted** 2026-12-15; in Doors 0.7.0, not called supported: the gate [../hardware/PACKETSHARK_PORT_GATE.md](../hardware/PACKETSHARK_PORT_GATE.md) has run in part. Protocol 11, record schema 3 |
| FLOW | Traffic intelligence: every IPv4 and IPv6 conversation both ways (4,096 flows), who began it (SEEN by a SYN, else INFERRED), bytes and packets each way, TCP state, rates and a minute's series for the 16 busiest, top talkers, services (INFERRED from ports), names from DNS answers (INFERRED, never in the record); a FLOWS tab with a traffic map, conversations, talkers, services and a flow's sheet linked to its packets ([packetshark/FLOW.md](packetshark/FLOW.md); §4h) | Host-tested; pull request #231; DS §59.15 **accepted** 2026-12-15; in Doors 0.7.0; on Unit A. Protocol 12, record schema 4. SPAN, the mirror-port mode it is built for, is **designed only**: not hardware-validated, not available ([packetshark/SPAN.md](packetshark/SPAN.md); ADR-016 amendment 8 accepted as direction, MIRROR budget provisional, activation on hardware not authorized) |
| EVIDENCE OUT | Evidence that leaves the unit: SAVE in pcapng with PacketShark's findings and marks as comments, filter expressions, exports of the whole capture or a part of it (the packets shown, a flow, a device, a finding, a mark's two minutes, the pins) as pcapng, pcap, CSV or a readable report, CAPTURES and the EXPORT sheet ([packetshark/EVIDENCE.md](packetshark/EVIDENCE.md)) | Host-tested; pull request #233; ADR-016 amendment 9 and DS §59.16 **accepted** 2026-12-16; in Doors 0.7.0; on Units A and B, its files read by Wireshark ([../hardware/PACKETSHARK_ACCEPTANCE.md](../hardware/PACKETSHARK_ACCEPTANCE.md) §10). Protocol 13, record schema 5 |
| RECORDER | Hours on the card: a capture whose stored packets also go to the card as they come, in a folder of its own, with a history of its whole length; a timeline, and any kept stretch opened as a capture ([packetshark/RECORDER.md](packetshark/RECORDER.md)) | Host-tested; pull request #234; ADR-016 amendment 10 (with the owner's clarifications) and DS §59.17 **accepted** 2026-12-16; in Doors 0.7.0; on Units A, B and C, the battery hours and a live interface with drops not run ([../hardware/PACKETSHARK_ACCEPTANCE.md](../hardware/PACKETSHARK_ACCEPTANCE.md) §10). Protocol 14, record schema 5 |
| Behind another screen | KEEP RUNNING WHEN I LEAVE: a capture or a recording goes on behind other apps and a dark screen, with a mark over every screen that stops it; ends with the shell ([packetshark/STATUS.md](packetshark/STATUS.md) §8) | Host-tested; ADR-016 amendment 11 **accepted** 2026-12-25; H-BG-1 to H-BG-4 not run. No protocol or record change |
| Line-rate gate | Unit A at line rate (numbered M10 until 2026-11-18; unnumbered since, owner's decision) | Not started |

Out of scope altogether: LoRa and any transmit path. Wi-Fi monitor mode is not possible on the unit's own Wi-Fi (its driver does not offer it, §2a); AIR W1 offers it on a USB RTL8822BU adapter only, receive-only ([packetshark/WIFI_MONITOR.md](packetshark/WIFI_MONITOR.md)).

## 2. What the unit can see

On a switched network, without a mirror port, an interface receives broadcast, multicast and its own traffic (VERIFIED on Unit A, feasibility study 2026-11-15). That answers "is this network healthy from where I stand" and shows this device's own conversations. Seeing other devices' traffic needs a mirror port, a hub or a tap, and promiscuous mode, which **this version does not offer**: the kernel's reversion of the flag when the socket closes has not been verified on the RTL8152 (§5).

## 2a. Wi-Fi (M10)

A Wi-Fi interface is captured in managed mode, through the same helper, socket, decoder and screens as Ethernet; nothing in the helper or the protocol changed for it.

- **What it sees:** what the driver hands up: this device's own traffic and the network's broadcast and multicast, decrypted, with an Ethernet II header the driver builds (libpcap reports `DLT_EN10MB`, so `notether` does not apply). No 802.11 header, no radio information, no other station's unicast. The same answer as a switch port (§2), one hop from the access point.
- **When it can be chosen:** while it has a carrier, that is, while it is associated. Ethernet stays the default when both have a link (sysd lists `eth` before `wlan`); a tap chooses Wi-Fi, a drop moves the choice to an interface that is still usable, and the tapped interface is chosen again when it comes back. The row names the joined network (netd `wifi.status`, asked only while a Wi-Fi interface has a carrier) and the address.
- **While capturing:** the helper's carrier check (every second) ends the capture with LINK LOST when the association drops, as for a pulled cable. Wi-Fi has no link speed in sysfs, so the status line reads `WLAN0 · WI-FI · HEADERS` where Ethernet shows `100 MBIT/S`.
- **What it never does:** change the interface or its association. netd owns Wi-Fi (ADR-002, ADR-016); promiscuous mode stays off (§5).
- **Monitor mode is not possible on this unit's driver** (VERIFIED on Unit B, 2026-11-18, read-only): the RTL8189FTV's vendor driver `rtl8189fs` v5.7.9 (cfg80211, `CONFIG_CONCURRENT_MODE`, two interfaces wlan0 and wlan1 on phy0 and phy1) advertises the interface types station, AP, ad-hoc, P2P client and P2P GO through nl80211 (`NL80211_CMD_GET_WIPHY`), not monitor; its build configuration (`/proc/net/rtl8189fs/drv_cfg`) has no `CONFIG_WIFI_MONITOR`. libpcap's "can set monitor mode" answer only checks that a phy exists. Enabling it would mean rebuilding the vendor module, which is out of scope.
- **A USB adapter can do monitor mode** (VERIFIED on Unit B, 2026-11-30, runtime-only test, nothing in the product yet): an RTL8822BU adapter on U1 with the upstream rtw88 driver built for the Doors kernel gives a monitor-only phy with radiotap on 2.4 and 5 GHz (`docs/hardware/USB_WIFI_MONITOR_GATE.md`). PacketShark AIR W1 (protocol 8) uses it as a monitor-only radio: `docs/apps/packetshark/WIFI_MONITOR.md`, under ADR-016 amendment 4 (accepted 2026-12-01); its Unit B gate is `docs/hardware/AIR_W1_GATE.md` (run 2026-11-30 and 2026-12-01).

## 3. Architecture

Two processes per capture (DESIGN_DECISIONS D1, accepted):

```
 doors-shell (LVGL thread)                      pos-capture (one per START)
  apps/packetshark/                socketpair     tools/capture/pos_capture.c
   psk_app.c, ui/psk_live.c        text lines      core/pocketpcap/
   ui/psk_sheets.c              <------------->     ppc_source_*  libpcap | file | synth
   psk_session.c  spawn, poll, reap                 ppc_decode    frame -> 96-byte record
   psk_model.c    counters, 48-row cache            ppc_store     summary ring, byte ring, pins
   core/pocketpcap/ppc_proto.c only                 ppc_stats     counters, bins, time base
                                                    ppc_format    row text, on demand
                                                    ppc_proto     the line protocol
```

- **The helper is the model; the shell is a viewport.** Hostile bytes are parsed only in `pos-capture`. The shell links one file of the capture library, the protocol (`tests/packetshark_lint.sh` holds it). A decoder fault takes the helper, and the app says so.
- **The helper pattern is Zabbix's** (ADR-007): `socketpair`, `fork`, `PR_SET_PDEATHSIG` with a parent check, every inherited descriptor closed, stderr to `/dev/null`, `execv`; non-blocking reads from a 33 ms LVGL timer; hello within 3 s; while capturing, silence over 5 s kills it; an over-long line or more than 16 unreadable lines kills it; leaving the app sends `quit`, then SIGTERM, then SIGKILL, in at most 500 ms.
- **One helper serves one capture.** It drops its capabilities once its socket is open, so it cannot open another; NEW CAPTURE and DISCARD end it and the next START spawns a new one.
- **One capture at a time:** an exclusive `flock` on `$POCKETOS_RUNTIME_DIR/capture.lock`, taken before the socket opens and released by STOP.
- **One thread, `poll()`** over the capture descriptor and the socketpair; at most 32 × 256 frames per wake, then the commands are read.
- **nice 5** (D5, accepted): under contention the shell wins the one hart; the cost appears as counted kernel drops, not a frozen panel. Whether that costs drops at line rate is measured in the line-rate gate.
- **Shed mode:** when 50 dispatches in a row come back full, frames are classified and counted (`shed`) but not stored until a dispatch comes back short.
- **The app spawns no helper until START.** Opening PacketShark captures nothing.

Files:

| Path | What |
| --- | --- |
| `core/pocketpcap/ppc_record.h` | The 96-byte record, classes, flags |
| `core/pocketpcap/ppc_decode.[ch]` | Decoder, the HEADERS rule, protocol words |
| `core/pocketpcap/ppc_format.[ch]` | Row text, DNS names (compression, loop and forward-pointer refusal) |
| `core/pocketpcap/ppc_pcapfile.[ch]` | Classic pcap writer (nanosecond) and reader |
| `core/pocketpcap/ppc_store.[ch]` | Summary ring (65,536 records), byte ring (16 MiB, monotonic offsets), 8 pins |
| `core/pocketpcap/ppc_stats.[ch]` | Counters, 120 one-second bins, the clock-step time base |
| `core/pocketpcap/ppc_proto.[ch]` | The line protocol (§6) |
| `core/pocketpcap/ppc_report.[ch]` | The session record (R1.0, §4f): a bounded JSON writer over the tables above, helper only; no allocation, file, clock or packet text |
| `core/pocketpcap/ppc_view.[ch]` | The list's view (M5): the display filter, an index ring of the matching packets kept up as they are stored, the length order (linear-time radix sort, rebuilt at most once a second), the pinned view |
| `core/pocketpcap/ppc_dissect.[ch]` | The inspector's layers, fields and hex text for one stored packet (M6): bounds-checked, allocation-free, fuzzed, helper only |
| `core/pocketpcap/ppc_signals.[ch]` | The findings (M7) and the diagnosis (M11.1): a table of the TCP connections seen (4,096 entries) and one of the DNS queries waiting (1,024), allocated together once at START; the six findings, the unanswered SYN and DNS query decided late (§4a); the diagnosis code of each packet and the running totals (§4b) |
| `core/pocketpcap/ppc_net.[ch]` | The network intelligence (M12.1, §4c): the devices by MAC (256), the IPv4-to-MAC pairs ARP claimed (256), DHCP transactions (64), servers (8), leases (8) and a ring of events (32), in one allocation at START; bounds-checked, no text, fuzzed, helper only |
| `core/pocketpcap/ppc_evid.[ch]` | The evidence history (N1.0, §4d): DHCP, ARP and DNS observations, the last 2,048 in a ring, eight marks with the windows before and after them, and what each second watched; helper only |
| `core/pocketpcap/ppc_intel.[ch]` | The intelligence engine (N1.1; linked into the helper since N1.2, §4e): before/after comparisons around a mark on packet time, with how well each side was seen and why it abstains; helper only, never the shell |
| `core/pocketpcap/ppc_air.[ch]` | AIR (W1, §2a): radiotap and 802.11 decoded to the record, station addresses replaced by pseudonyms in what is stored, the access point, station and channel tables; bounds-checked, fuzzed, helper only |
| `core/pocketpcap/ppc_reread.[ch]` | A saved capture's session record read back and checked before it is believed (R5); helper only, over cJSON |
| `tools/capture/capture_priv.[ch]` | The helper's least privilege (ADR-016 rule 17, amended): the dedicated identity, every capability set emptied, `no_new_privs`, all checked from `/proc/self/status` before a frame is read |
| `tools/capture/capture_tune.[ch]` | The AIR tuner (`pos-capture tune`; ADR-016 amendment 4, rule 27): the one process that may change a monitor radio's channel; it never reads a frame |
| `core/pocketpcap/ppc_source*.c` | Sources: libpcap (`ppc_source_pcap.c`, the only file that includes `<pcap/pcap.h>`), none, file, synth |
| `tools/capture/pos_capture.c` | `pos-capture session`, `decode`, `bench`, `backend`, `tune` |
| `apps/packetshark/` | The app (`psk_app.c`, `ui/`), its helper client and model, `psk_saves.c`: the saved captures listed and deleted by name, never opened (M8), `psk_remote.c`: the figures `capture.status` may carry, and their JSON, and `psk_net.c`: the network intelligence's words (M12.1), with `ui/psk_netview.c`, the network overview, and `psk_summary.c`: the session summary's lines after STOP (R1.1) |

## 4. What is kept, and for how long

- **Decoded:** Ethernet II, 802.1Q and 802.1ad (two tags), 802.3 length frames, ARP, IPv4 (options, fragments), IPv6 (hop-by-hop, routing, fragment, destination options), TCP, UDP, ICMP, ICMPv6 (neighbour discovery, MLD named), IGMP; by port DNS, mDNS, LLMNR, DHCP (message type from option 53), DHCPv6, NTP, NetBIOS-NS, SSDP. Every read is bounds-checked; a header that runs out sets `malformed`; nothing allocates (checked over a million frames).
- **Stored, HEADERS (default; D7, accepted):** link, network and transport headers; plus the whole message, up to 1024 bytes, for ARP, ICMP, ICMPv6, DNS, mDNS, LLMNR, DHCP, DHCPv6, NTP and NetBIOS-NS. No other payload: a plain-text HTTP request leaves nothing of its body in memory (tests: S4). DNS names and DHCP host names are kept; they are what the tool is for, and the setup screen says what HEADERS keeps.
- **Stored, FULL:** everything captured, up to 65,535 bytes a frame, chosen per capture after a confirmation, never remembered.
- **Where:** in the helper's memory (D10, accepted): at most 65,536 records of 96 bytes (6 MiB; 80 bytes before protocol 13) and 16 MiB of stored bytes, allocated once at START. Leaving the app, DISCARD, NEW CAPTURE, or a helper crash discards the packets. **Nothing is written to storage unless a stopped capture is saved** (below).
- **SAVE (M8; ADR-016 rules 9, 10, 16):** on a stopped capture only, after a sheet that says where the file goes, what is in it and that files in `/root` can be read over SSH on this image until a device password is set. The helper (not the shell) writes every packet whose bytes are still in the buffer to one new capture file: since EVIDENCE OUT (protocol 13, [packetshark/EVIDENCE.md](packetshark/EVIDENCE.md) §1; ADR-016 amendment 9; on its development branch, host-tested only) **pcapng** by default, with nanosecond stamps, section comments that say the mode, the source, where losses are counted and where not, what was counted and not stored, HOLD, what left the buffer and the capture filter, packet comments in PacketShark's own words (findings, marks, gaps; never text from a packet) and the statistics at the end; classic pcap (nanosecond stamps) when `save pcap` asks for it. tcpdump 4.99.1 reads both on the build host; Wireshark is not verified there. Names: `capture-YYYYMMDD-HHMMSS.pcapng` (or `.pcap`) in UTC when the clock is set, `capture-NNNN.pcapng` when it is not, a stem whose `.pcapng`, `.pcap` and `.json` are all free, in `/root/Captures` (`$HOME/Captures`; `$POCKETOS_CAPTURES_DIR` for the simulator and the tests). The folder is made 0700, the file 0600, written as `.<name>.part` with `O_EXCL` and `O_NOFOLLOW`, synced and renamed when whole; a failure or leaving mid-save removes the part file. It is refused when the folder is under `/tmp`, when free space is less than the file (pcapng's overhead counted), its record at its largest and a 4 MiB margin, and while a capture runs. It writes 1,024 packets a turn of the helper's loop, so the helper keeps answering. Since R1.0 it writes the session record beside the file (§4f). The file holds what was stored: with HEADERS, headers and plumbing messages, not payload. A pinned packet that left the buffer is not in it.
- **Saved captures, CAPTURES since EVIDENCE OUT:** setup's CAPTURES panel counts the folder's files; CAPTURES (a face of LIVE, §7) lists captures and exports, the newest sixteen, each with when and what (`CAPTURE · PCAPNG · 1.2 MB · WITH ITS RECORD`, `EXPORT · FLOW · CSV · 12 KB`), the free space, and a switch ALL / CAPTURES / EXPORTS where both kinds are there; a file's sheet offers a capture's OPEN (R5), EXPORT… and DELETE, an export's DELETE alone with where it opens. DELETE asks, then deletes: a capture with its record, an export alone. The shell reads names, sizes and dates and unlinks by name inside the folder; only names the helper makes (`capture-` digits and dashes, `.pcapng` or `.pcap`: captures saved before EVIDENCE OUT stay listed and reopen; `export-<stamp>-<scope>.pcapng|pcap|csv|html`), only regular files, never through a link. It never opens or parses a file: OPEN has a new, confined helper reopen it read-only by its name (ADR-016 amendment 6, accepted 2026-12-02; [packetshark/REOPEN.md](packetshark/REOPEN.md)). Design: [packetshark/EVIDENCE.md](packetshark/EVIDENCE.md) §4, DS §59.16 (proposed).
- **How long:** a capture stops by itself after 15 minutes by default (5, 15, 60 minutes, or no limit after a confirmation that is not remembered).
- **Logged:** lifecycle lines only, never an address, a name or a byte of a packet (`pos-capture.log`, `shell.log`; tests: S7).
- **Sent anywhere:** nothing. Neither process has network client code.
- **Readable on the unit's own shell socket:** the capture's state and aggregate figures, as `capture.status` (`docs/api/shell.md`; `psk_remote.[ch]`), only while PacketShark is in front and not behind the lock. Counts, rates, sizes, times, the interface name when it is a plain one (`eth0`, `wlan0`) and three enumerated words; no packet, row, address, name, port, sequence number or file name. It reads the app's model and asks the helper for nothing. The same figures go to the socket's subscribed listeners as `capture.stats`, once a second while a capture runs, and its state as `capture.state`. Off the unit, only gatewayd passes it on, since G1 (pull request #181, merged 2026-11-22; `services/gatewayd/gw_capture.[ch]`, `gw_policy.c`): to a paired companion that holds the `capture_view` scope it serves `capture.status` and the topic `capture`, and with `capture_control` also `capture.hold`, `capture.stop` and `capture.request_start`, and nothing else of the app (ADR-016 amendment 1, accepted 2026-11-22; `docs/api/gateway.md` §9). Figures are raised only while the header says a companion is reading (below).
- **Held and stopped from the shell socket:** `capture.hold` and `capture.stop` do what HOLD, RESUME and STOP on the capture bar do, through the same function, only while PacketShark is in front and not behind the lock, and only in a state whose bar has that button. They cannot start, save, discard or leave a capture. Off the unit only through gatewayd, as above.
- **Asked for from the shell socket (ADR-016 amendment 1, rules 1 and 1a):** `capture.request_start` raises a sheet over setup that names who asks, the interface and the minutes, and waits for a finger. It starts no helper and no capture and changes no choice; START on the sheet (not in its first 1.5 seconds) starts HEADERS with a limit of 5, 15 or 60 minutes and the setup screen's own filter, which the sheet names; the person's own interface and limit come back afterwards. REFUSE or Back refuses, and so do 60 seconds, the lock, an alarm, leaving the app and a withdrawal. Nothing of a request is kept after its sheet or logged. A request may carry a name, and only a cancel that names it takes its sheet down; a cancel never reaches a capture that was started.
- **A companion is reading (rule 20):** for five seconds after a `capture.status` (and after no other request) the header says `· COMPANION` beside the capture state, on every screen of the app (in the wide shape, first in its own top row).
- **The setup rows after START:** once START is tapped, the interface, Keep, Stop after and Filter rows take no tap until the capture is on the screen or setup is back, so the screen never shows a choice the capture was not started with.

## 4a. Signals (M7)

Six findings (five until M11.1), a bit each on the packet's record and a counter each on the `stats` line. They are heuristics on what one interface saw, not a TCP analysis; what kind of reset or repeat a finding is, and whether it is a fault, is the diagnosis's to say (§4b).

| Finding | Decided from | Notes |
| --- | --- | --- |
| DNS FAIL | a DNS or LLMNR response whose code is not NOERROR | mDNS and NetBIOS are not judged; over TCP, on the segment where the answer's header ends |
| TCP RST | a segment with RST | every reset; §4b says which are refusals, aborts, resets after close |
| RETRANS | a segment whose sequence space was already seen in its direction of its connection, or that fills a gap later than a round trip after it appeared (M11.1) | a keep-alive is not counted; since M11.1 a gap filled within a round trip is out of order, not a retransmission; a connection that began before the capture is judged from its first segment seen |
| UNREACH | ICMP destination unreachable; ICMPv6 type 1 | |
| NO ANSWER | a SYN the other end sent nothing back to within 3 s | decided late, twice a second: the mark is added to the stored packet if the buffer still holds it, and counted either way. Named `NO REPLY` on LIVE until M11.1 |
| NO DNS REPLY (M11.1) | a DNS query (UDP port 53) with no answer seen within 5 s | decided late like the SYN; never while frames pass unseen; not a DNS failure (§4b) |

The connection table is 4,096 entries (about 640 KiB since M11.1), allocated once at START; when a probe of eight finds no room the entry silent longest is replaced. Nothing is judged while frames pass unseen: in HOLD and while shedding, waiting SYNs are forgotten rather than called unanswered, and packets counted but not stored carry no finding. Where they show: the SIGNALS panel on LIVE (a tap lists that finding's packets), `!` and `status_warn` on a row's sentence, marks on the list's rail, the finding beside the packet's class in INSPECT and a sentence under the layer it is about (for a retransmission, the packet it repeats and how much earlier, when that packet is within the last 8,192 of the buffer), and a Findings choice in the filter sheet.

## 4b. The DNS and TCP diagnosis (M11.1)

The findings say that something happened; the diagnosis says what, and whether it is a fault. It is built in the helper from the same two tables, as packets are stored, and costs the shell nothing but text.

**DNS transactions.** A query to UDP port 53 enters a table of 1,024 entries keyed by client address and port, server address and port, and query id. Its answer (the same id, the ends swapped) takes it out and is timed from the latest copy of the query. A copy sent again is a retry and restarts the wait. mDNS and LLMNR queries are not entered: no answer is how those protocols say "not here".

| What | Decided | Severity in the sheet |
| --- | --- | --- |
| Answered | the answer to a query this capture saw; its time | OK; `! CHECK` when the slowest took a second or more |
| NXDOMAIN | response code 3 | note: a confirmed answer, not a network fault |
| SERVFAIL; REFUSED or another code | response codes 2; 5 and the rest | warning |
| Not answered within 5 s | no answer seen 5 s after the latest copy, judged twice a second (NO DNS REPLY, a finding) | warning, said as "not proof of a DNS failure": the query or answer may be lost, the answer may have come in on another interface, or the server is down |
| Answered late | an answer after the query was called unanswered; the query is remembered 30 s for it | counted with the unanswered |
| Answer without its query | no query in the table: sent before START, while held, on another interface, or forgotten | note; neither timed nor judged |
| Waiting | asked less than 5 s ago; after STOP, "not answered when it stopped" | note; never called unanswered |

**TCP connections.** The M7 table (the five-tuple, 4,096 entries) also follows each handshake: the SYN, the SYN-ACK that acknowledges it, and the segment from the SYN's sender that acknowledges the SYN-ACK. The connection time runs from the first SYN to that segment.

| What | Decided | Severity |
| --- | --- | --- |
| Opened | the handshake completed; timed when its first SYN was seen | OK |
| Refused | a reset from the other end while the SYN waits | note: "the host is reachable … not a network fault" |
| Reset of an open connection | a reset of a connection open or opening | warning |
| Reset after close | a reset after a FIN or an earlier reset | OK: usually normal |
| Reset of a connection not seen | a reset that is the first packet of its connection | note |
| SYN not answered | the M7 finding | warning |
| Retransmission | bytes seen before (kept apart: already acknowledged by the receiver, spurious), or a gap filled later than a round trip (the original never came by) | note; warning from 3 and one in a hundred segments |
| Out of order | a gap filled within a round trip: the connection's handshake time when measured, else 3 ms | OK, not a finding |
| Without handshake; one way | first seen without its handshake; three segments or more in one direction only (asymmetric routing, or the other direction on another interface) | note |

**Where it shows.** SIGNALS has a DNS and a TCP line under the six cells (in the wide shape, under TRAFFIC): the severity's word and a summary, problems first. A tap opens the diagnosis sheet: what the diagnosis rests on (interface, time, kernel drops, times frames passed unjudged, entries the tables had to let go), then each line with its explanation; `LIST` shows its packets in PACKETS (a finding, or a diagnosis the view filters on), `OPEN` shows the slowest answer or handshake in INSPECT. INSPECT says, under the DNS or TCP layer, what the packet was: `ANSWER TO #88 · 84.8 MS AFTER IT`, `ANSWERED BY #91 AFTER 84.8 MS · NOERROR`, `HANDSHAKE COMPLETE · CONNECTED 5.8 MS AFTER SYN #160`, `CONNECTION REFUSED · THE ANSWER TO SYN #172, 0.9 MS AFTER IT … NOT A NETWORK FAULT`, `OUT OF ORDER … REORDERING, NOT LOSS`. The packet it names is looked for within the 8,192 packets around it.

**Confidence and incomplete captures.** Nothing waiting is judged once frames pass unseen (HOLD, shedding): waiting SYNs and queries are let go and counted as unjudged, gaps forgotten, and a handshake under way is no longer timed. A missing answer is never a failure, and an answer whose query was not seen is never timed. Kernel drops are named in the sheet ("a missing answer may be one of them"). A replayed or stopped capture does not judge what was still waiting.

**Resources.** Both tables in one allocation at START: 4,096 connections × 160 B and 1,024 queries × 56 B, about 700 KiB, never grown; a full DNS table lets the oldest go (answered-late candidates first), unjudged. Work per packet is a hash probe of at most eight entries; the late decisions scan both tables twice a second only while something waits; the `diag` line (36 figures) goes once a second and costs one pass over the connection table. On Unit B at 2,000 synthetic packets a second the shell used 4.0 % of the hart and the helper 0.9 % (§9.8).

## 4c. Network intelligence (M12.1)

The findings and the diagnosis are about conversations. This is about the network they run on: who is on it, who hands out addresses, and whether two things claim to be the same. It is built in the helper as packets are stored, from frames the capture already has. **It sends nothing: no ARP request, no DHCP message, no scan** (ADR-016 rule 2).

**Devices.** Every unicast MAC seen as a frame's source, with its frames and bytes (256 entries; the one silent longest is replaced when a probe of eight finds no room). Its IPv4 address is taken only from what ties an address to that MAC: its own ARP sender fields, or a DHCP ACK for it. An IP packet's source address is not used: everything from beyond the router arrives with the router's MAC. A device is marked THIS DEVICE (it sent the frames the capture calls outgoing), DHCP SERVER (it answered as one, not as a relay) and ROUTER (a DHCP server named its address as the router, and ARP tied that address to its MAC), and carries the host name its DHCP request gave (letters, digits, dot, dash and underscore; anything else reads `?`).

**ARP.** Requests, replies, gratuitous ARP and probes (a request with no sender address, RFC 5227) are counted apart. Every sender address is a claim that an IPv4 address is at a MAC, kept in a table of 256.

| What | Decided | Severity |
| --- | --- | --- |
| Probed address is in use | an address claimed by another MAC within 10 s of a probe for it | note: a device about to take the address must back off (RFC 5227), but switches also probe only to see who is there; if the prober takes it anyway, that is the next line |
| Two MACs claim one address | an address goes back to the MAC it had just left while the other spoke within the last minute | warning, called a *potential* duplicate: failover pairs, a device on two interfaces and forged ARP look the same |
| Address moved | an address is claimed by another MAC than before, once | note: a lease given to another device, a replaced adapter, a failover |
| Router's address at another MAC | the same, of the address a DHCP server named as the router | warning, with both readings: a replaced router, or what ARP spoofing looks like |
| No ARP reply | this device asked for an address three times or more and saw no reply 2 s after the last | note; warning when it is the router's address. Other devices' requests are never judged: their replies are unicast and do not pass here |
| Asking for many addresses | one station asks for 32 or more of 64 address buckets within 10 s | note: a scanner, a monitoring system, a busy router (a device known as the router is not listed) |
| Sender is not the frame's source | the ARP sender MAC differs from the Ethernet source | note: proxy ARP and bridges; a forged message can look like it |

Gratuitous ARP and probes are normal and make no event by themselves.

**DHCP.** Messages are paired into exchanges by transaction id and client MAC (64 entries): DISCOVER, OFFER, REQUEST, ACK. The servers seen answering (8), named by their server identifier, each with its MAC, what it gives (router, DNS, mask, lease time) and its counts; the last eight leases with address, client, server, time and host name.

| What | Decided | Severity |
| --- | --- | --- |
| Second DHCP server | a second server identifier answers | warning: a pair set up to share the work, or one nobody meant to have; the sheet marks every server and shows what each gives (which was seen first says nothing) |
| Refused (NAK) | a server answers NAK | note: routine for a device that arrives with a lease from another network |
| Declined | a client sends DECLINE | warning, the one thing called confirmed: the client's own check found the address in use |
| DISCOVER or REQUEST not answered | no OFFER (no ACK or NAK) within 10 s of the first copy, **only when the answer would have passed this interface**: the request is this device's own, or the server must broadcast the answer (the broadcast flag set, no relay, and no address of the client's to answer to; RFC 2131 §4.1) | warning, said as "not proof of a fault" |
| Not judged | every other request: its answer is unicast to another device | counted, a note; never called unanswered |
| Very short lease | a lease under two minutes | note |

**Events.** What is worth telling is kept in a ring of 32, each with a severity (note or warning), up to two addresses and two MACs, the packet that showed it, when it was first and last seen and how often; the same thing seen again is counted on the event that is there. A new event takes a free place, else the oldest note's, else the oldest warning's (counted).

**Where it shows.** LIVE has a NETWORK line under DNS and TCP: `2 TO CHECK · 14 DEVICES · 1 DHCP SERVER`. A tap opens the **network overview**, LIVE's second face (the tabs, the state and the capture's buttons stay): four figures and the traffic mix; FINDINGS, the events and the warning lines of the DNS and TCP diagnosis in one list, warnings first; DIAGNOSIS, a line each for DHCP, ARP, DNS and TCP; DEVICES, the eight that sent the most. A finding opens a sheet in four parts: what was seen (with its addresses), what it may mean, the evidence (`OPEN` shows the packet in INSPECT) and the packets around it (`LIST`: the ARP messages that name the address, or every DHCP message). The DHCP and ARP lines open their own sheets, as DNS and TCP do. A device with a known address lists the packets to and from that address; one known only by its MAC takes no tap (a MAC does not filter IP packets, §10).

From the simulator on the synthetic source (documentation addresses only): the overview in portrait, its devices, a finding's sheet, the DHCP sheet, and the overview in the wide shape.

![Network overview, portrait: figures, traffic mix and findings](packetshark/m12-network-portrait.png)
![Network overview, portrait: the diagnosis lines and the devices by bytes sent](packetshark/m12-network-devices-portrait.png)
![A finding's sheet: what was seen, what it may mean, its evidence](packetshark/m12-finding-portrait.png)
![The DHCP sheet: exchanges, servers and what each gives, leases](packetshark/m12-dhcp-sheet-portrait.png)
![Network overview in the wide shape](packetshark/m12-network-landscape.png)

**Confidence.** Every sheet says first what it rests on: one interface, for so long, passive, and that a switch port shows broadcasts and this device's own traffic. An observation is told apart from what it may mean in every finding, and one thing only is called confirmed: a client's own DECLINE. A server's message is taken only from a BOOTREPLY and a client's only from a BOOTREQUEST; a renewal under a transaction id used before is an exchange of its own. Nothing waiting is judged once frames pass unseen (HOLD, shedding): DHCP waits, this device's ARP waits and probes are let go and counted. A stopped or replayed capture does not judge what was still waiting.

**Resources.** The three tables are one allocation of about 40 KiB at START and never grow. Work per frame is one hash probe of at most eight entries for the source MAC; an ARP or DHCP frame adds one or two more. The late decisions scan 64 transactions and 16 waits twice a second, only while something waits. The totals (33 figures) go with the diagnosis once a second; the lists (at most 8 devices, 4 servers, 6 leases, 12 events, under 4 kB of text) are sent only when asked, and the app asks once a second only while the overview or one of its sheets is on screen. Figures: §9.1 (host) and §9.9 (Unit B).

## 4d. Marks and their evidence (N1.0)

The findings (§4a to §4c) are the capture's own idea of what is worth a look. A **mark** is the person's: "it happened just now". One tap on MARK stamps the moment, and the evidence page says what the capture saw of DHCP, ARP and DNS in the minute before it and the minute after. It is the first, small slice of the WHEN question in the NEURAL design (draft pull request #186), reduced by the owner on 2026-11-25 to a CPU-only vertical slice for DHCP, DNS and IPv4 address troubleshooting from an ordinary network port. Nothing of #186's engine, models or KPU is in it, and it has no WHO or WHY screen.

**The rule of every line.** An observation is a packet that was seen, said as that and with the packet's number. What it may mean comes after it, as a sentence that says "may". A reply that was not seen is **never called missing or unanswered**: a request says whether its reply could pass this interface at all, and a window says how much of it was watched. There is no health score, no confidence figure and no diagnosis. (The network intelligence's own "not answered" findings, §4c, are made only for requests whose answer would have passed this interface; they are not repeated here.)

**What is observed.** As packets are stored the helper notes, in 32 bytes each: every DHCP message (DISCOVER, OFFER, REQUEST, ACK, NAK, DECLINE, RELEASE, INFORM); every ARP request, reply, probe and announcement, and the two ARP events of §4c that concern an address (it changed MAC; two MACs claim it); and the DNS messages the DNS diagnosis (§4b) follows: a query, a repeated query, an answer and a failure code. An observation keeps when it was seen, its packet's number, a MAC and at most two IPv4 addresses, the DHCP transaction id or the DNS id and response code, the lease or the response time, and six flags: this device's own; broadcast; a request whose reply would pass this interface; routine (another station's ordinary ARP); a DNS answer with no matching question to time it by (never seen, or no longer held: the DNS diagnosis keeps 1,024 questions, for 30 s at most); over IPv6. **No name and no byte of a payload** is kept: HEADERS stays what it was.

**The history.** The last 2,048 observations, in a ring. With the eight marks it is one allocation of 74,776 bytes at START that never grows. At a few observations a second - an ordinary access port - that is minutes; on a segment that makes more than 34 a second it is less than the minute a window asks for, and the window then says `OLDEST NOT KEPT`.

**A mark** is a moment on the session's clock (milliseconds since START, which also runs before the first packet and stands still once the capture has stopped). A capture holds its **eight newest**; a ninth replaces the first, and the page says so. Each owns two windows of up to 60 s:

| | Before the mark | After the mark |
| --- | --- | --- |
| Filled | once, from the history, when the mark is set | as packets arrive, until 60 s have passed or the capture stops |
| Shorter than 60 s when | the capture started less than a minute before (`THE CAPTURE STARTED THEN`) | still filling (`STILL OPEN`), or the capture stopped (`THE CAPTURE STOPPED THEN`); a mark on a stopped capture has `NOTHING AFTER` |
| Counted | every observation in it, by kind | the same |
| Kept as rows | the twelve nearest the mark, routine ARP at most three of them | the first twelve, routine ARP at most three |
| How much was watched | for each second: watching, on HOLD, or counting only (shedding); and the frames the kernel reported lost in it | the same |

**Visibility is part of the evidence.** A window says `NO LOSS COUNTED` (R3; `EVERY FRAME SEEN` before: a frame lost before the capture's socket, in the interface, its driver, its bus or on the air, is counted nowhere), or what was not: `! 312 FRAMES LOST`, `! LOSSES UNKNOWN`, `ON HOLD 14 S`, `COUNTING ONLY 5 S`, `OLDEST NOT KEPT`. An observation made while frames were being lost stays on the page: what was seen was seen, and the page adds that a request or a reply may be among what was lost. Nothing is observed during HOLD, and the seconds on HOLD are told. Two windows that hold nothing say so in one sentence, and only a window that was watched whole is called quiet - with what that leaves out: what other devices sent to each other.

- *Counting only.* When the helper falls behind it counts frames without analysing them (shedding). The history is told at both edges of such an episode, and every frame that bypasses analysis marks its own second, by its own timestamp. A burst of a few milliseconds between two of the helper's 250 ms ticks is therefore `COUNTING ONLY 1 S`, never `EVERY FRAME SEEN`. The same holds for a frame stamped before a mark but only counted after it: it reaches the window before.
- *Frames lost.* What was lost is known only where the kernel's and the interface's counters were read: every 250 ms, at the MARK itself, for every answer of evidence and at STOP. Every reading is told to the history, made or not. What a reading reports is placed in its second, so the mark splits exactly: what was reported up to it is in the window before, what was reported later in the window after, every lost frame once. When readings fail, what the next good reading reports is placed by the two good readings around the failures, never by a fixed allowance: between them inside one window, it is that window's; between them across the mark, it may be from either side, so it is counted in neither window, the windows say `FRAMES LOST AT THE MARK`, and the limits give the number once with the two readings' times; across a window's far end, it may be from outside the window, so it is told apart: `40 LOST NEAR ITS START` (or `END`). Until a reading succeeds, the windows it touches say `! LOSSES UNKNOWN` and the limits say since when (`Since 04:57 ...`, `Since the start ...`) - however long that takes, and for good if the capture stops first (`From 04:57 ... until the capture stopped`). A window whose losses are not known is never `EVERY FRAME SEEN`, and two empty windows are then no quiet minute: whether frames were lost is not known. The history keeps the last 16 such spells of failed readings; past that, a window that may have lost an older one says `LOSS RECORD INCOMPLETE`. The window after closes what it saw with the clock, at 60 s, but its count of lost frames only with a reading at or past its end (or STOP): a reading at the end is the window's; the first past it reports what was lost since the last reading inside the window, so it is told apart (`3 LOST NEAR ITS END`), and nothing read later is the window's. A reading that fails there leaves the window's losses not known, as anywhere else. The window after's count is kept as each reading is told, not summed again from the history's 64 seconds, so a spell of failed readings longer than that keeps what was known before it. The start of the window before is still told by whole seconds.

**What the capture could see.** Two things limit a whole capture, and the evidence carries both (protocol 6, `ev.begin`):

- *The capture filter.* Only a live source applies one; a replay and the synthetic source pass every frame they have and are reported as `all`. Of the presets only `DNS AND DHCP` (`names`: ports 53, 67, 68, 5353, 5355, 546, 547) keeps one of these protocols out, ARP. `IP AND ARP` (`ip`: `ip or ip6 or arp`) keeps ARP, as its name says, and `NOT MY SSH` keeps all three. The page always names the filter, under the two windows: `CAPTURE FILTER · EVERYTHING`, `CAPTURE FILTER · NOT MY SSH`. A quiet minute under a filter is said of the traffic it let in, naming it: "for these protocols, the traffic its filter (NOT MY SSH) let in was quiet".
- *An analysis that could not start.* The DNS observations come from the DNS diagnosis' table, the DHCP and ARP ones from the network intelligence's tables (§4b, §4c). Should either allocation fail at START, the capture runs without it.

A protocol the capture could not see is never `NONE SEEN`. The counts give it one line, `NOT CAPTURED` (its filter kept it out) or `NOT ANALYZED` (its analysis could not start), with `-` for its figures. Each window names it (`ARP NOT CAPTURED`, `DNS NOT ANALYZED`), and the filter is named on its own line (before R3 it qualified the rest: `EVERY CAPTURED FRAME SEEN`). An empty side names the protocols it could see (`NO DHCP OR DNS SEEN`), or says `NOTHING COULD BE OBSERVED`. The limits say which filter or analysis was missing. A quiet minute is said only of the protocols the capture could see, and not at all when it could see none of them; then the protocols it could not see are said for what they are, apart: "ARP was kept out by the filter. DNS was not analyzed."

**What one port sees.** On a switch port without a mirror, and on a Wi-Fi station, the capture has this device's own traffic and what is sent to every station (§2). So:

| Seen | Usually not seen |
| --- | --- |
| every DISCOVER, and a REQUEST that is broadcast | an OFFER or ACK to another device, unless the client asked for a broadcast reply or the server broadcasts anyway |
| every ARP request, probe and announcement | the ARP reply to another device's request |
| this device's own DNS questions and their answers | every other device's DNS, in both directions (a question that is seen is said as another device's, whose answer may never pass here) |

Each DHCP request row therefore ends with one of three sentences: its reply comes back to this port (this device's own); it asks for a broadcast reply, so the reply would pass this port; or its reply goes to that device alone, and not seeing one here says nothing. The page's last panel says the same in general, and then whatever limited these two windows in particular. The counts list a protocol's ordinary exchange even at zero - DISCOVER, OFFER, REQUEST and ACK; an ARP request and reply; a DNS query and answer - so `DISCOVER 3 · OFFER 0` is on the page as two counts side by side, with the sentence about visibility next to it, and no verdict.

**MARK on the screen.** On LIVE, while a capture is on the screen in any state (capturing, HOLD, stopped), a strip of its own above the capture bar: `MARK THIS MOMENT`. FILTER, HOLD or RESUME and STOP stay exactly where they were, and so does every panel of LIVE. One tap sends the helper `mark` and, in the same breath, asks for that mark's evidence; the page opens when the answer is there (on the host about a tenth of a second after the finger goes down, §9.1), so the tap is answered with what was seen. Should the answer be late the page opens without it after 0.4 s and says it is reading. The capture goes on: nothing else is sent, and the helper does not pause. Once a capture has a mark, a second button beside MARK counts them (`2 MARKS ›`) and reopens the newest. In the wide shape both are in the top row before the capture's buttons, as `MARK` and the count. **Once a capture has stopped or is being saved, MARK leaves the wide top row** (owner's decision, 2026-11-25), so the state's line has the room it had before N1.0; the count stays while there are marks, so their evidence, its arrows and every packet the buffer still holds are a tap away, as before STOP. The tall shape keeps MARK on a stopped capture (a mark set then stands where the capture stopped) and shows it disabled while SAVING. The key `M` marks on LIVE wherever MARK is offered, and nowhere else.

**The evidence page** is LIVE's third face, as the network overview is its second: the tabs, the state, MARK and the capture's buttons stay. From the top:

- `Mark 2 of 3`, arrows to the mark before and after, BACK; then when it was set: `04:13 INTO THE CAPTURE · 14:02:12 · ON HOLD` (the time of day only when the unit's clock is set).
- **WHAT WAS WATCHED**: the two windows side by side, each its length, what cut it short or keeps it open, and how much of it was seen.
- **OBSERVED · MESSAGES COUNTED**: DHCP, ARP and DNS in their hues, a line a kind, BEFORE and AFTER.
- **OBSERVATIONS · TAP FOR THE PACKET**: the rows before the mark, a line for the mark itself, the rows after. A row has its protocol, the time from the mark (`-12.4 S`, `+3.1 S`), `PACKET 1 204`, what was seen (`DISCOVER · 02:00:5e:00:00:21`), and one or two sentences. A tap opens that packet in INSPECT, with PACKETS showing every packet and standing at it, so its neighbours are a row away; Back returns to PACKETS, then to the page. Under the rows, `DHCP, ARP AND DNS IN PACKETS` lists those three classes from where the evidence begins.
- **WHAT THIS CAN AND CANNOT TELL**: the limits, in sentences.

**Expired evidence.** A row's packet lives in the capture buffer and leaves it as the buffer turns (§4); the mark's counts and rows do not. Each answer says what the buffer still holds of every row's packet. When it is gone the row stays, says `! ITS PACKET HAS LEFT THE BUFFER`, loses its chevron and takes no tap; when only its bytes are gone it says `ITS BYTES HAVE LEFT THE BUFFER · THE SUMMARY REMAINS` and still opens. A pinned packet does not expire.

**Session-local.** Marks and their evidence live in the helper, with the capture. Since R1.0 a SAVE writes them into the session record beside the capture (§4f, ADR-016 amendment 5); otherwise they are not written anywhere, not in the `.pcap`, not sent to a companion (`capture.status` is unchanged), and they go with the capture on DISCARD, NEW CAPTURE, leaving the app or a helper crash. The log gets one line a mark - its number and its time into the capture, no address.

**Resources.** One observation is a 32-byte copy into the ring and, for each mark whose window is open, one count and at most one row copy. Host bench: decode with the network intelligence 20 to 22 ns a frame, with the history 21 to 23 ns (§9.1; no device figure). A frame only counted while the helper sheds costs one comparison more; a MARK costs one read of the drop counters. The evidence is asked for only while its page shows: once a second while the window after the mark is filling, every five seconds after that (for what the buffer still holds), and once when the capture changes state. An answer is at most 28 lines, under 4 kB, queued whole like the network intelligence's lists. LIVE alone asks for nothing. In the shell the page is some 350 objects, and a layout pass walks every object of the active screen, hidden or not; LIVE and PACKETS force one at every poll that changed something. So the page waits on a screen of its own, which is never loaded, and is on the active screen only while it shows: a capture that is never marked pays nothing for it (measured, §9.1).

From the simulator (documentation addresses only): MARK on LIVE; the repeated-DISCOVER fixture replayed and marked; a live capture's evidence in the wide shape and at text size Large; a window with frames lost; a row whose packet has left the buffer; a capture that could not see ARP or analyse DNS; and a stopped capture in the wide shape, MARK gone from the top row and the count of marks still there.

![LIVE with MARK above the capture bar](packetshark/n1-live-portrait.png)
![A mark's evidence: three DISCOVERs of another device, none of whose replies could pass this port](packetshark/n1-evidence-portrait.png)
![The evidence in the wide shape, the window after the mark still open](packetshark/n1-evidence-landscape.png)
![The evidence at text size Large](packetshark/n1-evidence-large-portrait.png)
![A window in which frames were lost: what was seen stays, and the loss is said](packetshark/n1-loss-portrait.png)
![A row whose packet has left the buffer](packetshark/n1-expired-portrait.png)
![What the capture could not see: ARP kept out by the DNS AND DHCP filter, DNS not analysed, frames lost at the mark - none of it NONE SEEN](packetshark/n1-coverage-portrait.png)
![Losses not known: the counters could not be read since before the mark, so neither window says every frame was seen and no quiet minute is concluded; the capture filter named under the windows](packetshark/n1-unknown-portrait.png)
![A stopped capture in the wide shape: no MARK in the top row, the state's line whole, the count of marks and the evidence still there](packetshark/n1-stopped-landscape.png)

## 4e. WHEN: before and after a mark, compared (N1.2)

N1.0's evidence page lists what was seen around a mark. N1.2 adds, at the top of the same page, what the NEURAL engine (`core/pocketpcap/ppc_intel.[ch]`, frozen in N1.1 after G0) makes of the two minutes: the minute after the mark against the minute before it, and the minute before against the two minutes before that. It is **observation-only**: the engine decides, but the shell shows no verdict (`PSK_IN_VERDICTS 0`). Verdicts wait for field evidence and the owner's decision ([neural/N1.2.md](packetshark/neural/N1.2.md) §3).

**What it shows** (DS §59.12):

- a summary (`5 OBSERVED · 2 WITH LIMITS`, `WINDOW STILL FILLING`) and `OBSERVATIONS ONLY, NO VERDICTS YET`;
- SEEING: each window's watched seconds, HOLD, counting only, seconds no longer held, frames lost or `LOSSES NOT KNOWN`, and `NOTHING ADDRESSED TO THIS DEVICE SEEN` when only one direction was visible;
- five comparisons, each with its figures before and after, an evidence line (`WATCHED · NO LOSS COUNTED`, `WATCHED WHOLE` before R3; `WATCHED WITH LIMITS`, or `NOT ENOUGH EVIDENCE` with the reason) and the packets it rests on with their state (`#830 GONE (EXPIRED)`). The five are:
  - DNS ANSWER TIME;
  - DNS ANSWERS SEEN;
  - DNS FAILURES;
  - DHCP DISCOVERS;
  - ARP REQUESTS.

**The rule of every line stays N1.0's.** A DNS answer that was not seen is never called missing. Where fewer were seen than before, the line adds `AN ANSWER BY ANOTHER PATH IS NOT SEEN HERE`: the N1.2 bench showed answers returning by another route read as fewer answers.

**Where it is computed.** In the helper, from the frames and observations N1.0 already sees:

- one allocation of 55,000 bytes at START, before the privilege drop;
- a few nanoseconds a frame on the build host;
- direction by the interface's MAC on a live capture.

The shell asks with `intel` (protocol 7) each time it asks for a mark's evidence.

## 4f. The session record and the summary after STOP (R1.0, R1.1)

A saved capture keeps its account (design and schema: [packetshark/SESSION_RECORD.md](packetshark/SESSION_RECORD.md); privacy rules: ADR-016 amendment 5, accepted 2026-12-01).

- **The record.** SAVE writes, beside `capture-X.pcapng` (or `capture-X.pcap`), `capture-X.json`: schema `doors.packetshark.session` version 1 (version 5 since EVIDENCE OUT: the capture object names the file's format, `pcapng` or `pcap`; a reopen reads versions 1 to 5). It holds the capture's settings and clock, the counts, how much was seen (losses, counting only, HOLD, what expired from the buffer, what the filter kept out, what could not be analysed), the limits as words, the findings with the packets they rest on, the DNS and TCP diagnosis and the network's devices, servers and leases (Ethernet) or the access points, stations and channels (AIR), the marks with their windows, counts and rows, and WHEN's figures. Every packet it names says whether the file holds it (and as which frame), holds only its summary, or lost it to the buffer.
- **What it never holds.** No text from a packet (no DNS or DHCP host name, no payload), no network name under HEADERS (the session's pseudonym of it, as the export writes it; a FULL record names networks as its FULL file does, owner's decision 2026-12-01), never a probed name, no real AIR station address, no verdict.
- **How it is written.** By the helper, from its own tables, only by SAVE: both names picked free together; the record built twice by the same writer (once to list the packets it names, once with their frame numbers), at most 192 KiB, written whole under a part name through the folder's descriptor, synced, and renamed after the capture. A record that cannot be written leaves nothing and costs the capture nothing; the app says why. Deleting a saved capture deletes its record.
- **What "seen" covers (R3).** No line, page or record says every frame was seen. The capture counts what it can: drops at its socket, frames only counted, HOLD, what left the buffer, what the filter kept out. A frame lost before the socket is counted nowhere: in the interface, its driver and its bus (neither the unit's Ethernet nor its Wi-Fi drivers report receive losses where libpcap reads them), on the air (AIR hears one channel at a time, and not every frame on it), or at a mirror port's source. So COVERAGE says `NO LOSS COUNTED`, LIMITS adds `LOSS BEFORE CAPTURE NOT COUNTED` (AIR: `RADIO AND DRIVER LOSS NOT COUNTED`), and the record names the places (`losses_not_counted`). Why: [packetshark/R2_VANTAGE_TRUST.md](packetshark/R2_VANTAGE_TRUST.md) §2 (pull request #203).
- **Durability (R3).** Each part is synced, renamed without replacing anything, and the folder synced after the renames; a folder that cannot be synced is a failed save, and what was renamed is removed again. A crash leaves parts only, or the capture with its record's part, or the whole pair. Each START removes abandoned parts (a name SAVE makes, a single-name regular file of the capture identity or root, untouched for 10 minutes; never a link, a folder, a capture or a record).
- **The summary.** When the capture stops, LIVE opens with SESSION SUMMARY: DURATION, COVERAGE, SEEN, FINDINGS, MARKS, LIMITS and RECORD, a line each, from the figures the app already has (the first two findings are named from the network intelligence's list, asked for once at STOP). AIR names no finding (amendment 4, rule 29). It writes nothing; SAVE is still the capture bar's button, with its sheet.

## 4g. PORT: the jack and the infrastructure around it

PORT says where a wired jack goes and what serves it, from what the switch and the routers send anyway; it transmits nothing (rule 2). The design, the protocols, the tables and events, the wire lines and the record are in [packetshark/PORT.md](packetshark/PORT.md); the rules it needs are ADR-016 amendment 7 (**accepted** 2026-12-15: link-layer memberships, HEADERS for the switch's protocols, identity text in the record, absence is not a fault).

- **What reaches it.** On a wired Ethernet capture the helper adds six link-layer memberships to its capture socket before the privilege drop (the bridge group, the PAE group, LLDP, CDP, PVST+, DHCPv6 servers and relays). They program the adapter's receive filter only, send nothing, and leave with the socket (DOCUMENTED; on the unit: gate H-PORT, not run). Managed Wi-Fi, AIR, a replay and the synthetic source join nothing.
- **What it shows.** A PORT tab between LIVE and NETWORK: CONNECTED TO (switch, port, description, where it came from), tiles for LINK, VLAN, POWER, ACCESS, SPANNING TREE and ROUTERS, TO CHECK, NEIGHBOURS, IPv6 and its limits; a PORT line on LIVE and in the summary after STOP. Every line is ADVERTISED (what a device says of itself), SEEN (observed here) or INFERRED (a correlation, with "may").
- **What it never says.** That an absence is a fault: a switch that announces nothing, an access port without BPDUs and a network without IPv6 are ordinary.
- **Limits.** One interface, passive. The presets `IP AND ARP` and `DNS AND DHCP` keep every layer 2 control frame out, and PORT says so. DAD is mostly invisible (its probes go to solicited-node groups the capture does not join). Power is what the switch advertises, never a measurement (the unit has no PoE circuit). Tagged frames on an access port are rare; a trunk shows them.

## 4h. FLOW: the conversations a capture saw

FLOW counts every IP conversation the capture stores, both directions in one entry, and shows who talks to whom, how much, how fast and over what, with the packets that prove it. It reads frames the capture already has, keeps no more than the store does and needs no change to ADR-016. Design and protocol: [packetshark/FLOW.md](packetshark/FLOW.md); visual design DS §59.15 (**accepted** 2026-12-15).

- **SEEN and INFERRED.** Addresses, ports, counts, first and last packet and TCP flags are SEEN. Who began a flow is SEEN only by its SYN; otherwise it is INFERRED (the first packet's sender, or the side on an ephemeral port). A service is always INFERRED from a port. A name is INFERRED from a DNS answer this capture saw, shown in the session and never written to the record. A flow whose frames passed unseen (HOLD, shedding, kernel drops) is PARTIAL.
- **What one port sees.** On a switch port: this device's conversations and other stations' broadcast and multicast. Other stations' unicast needs a mirror port: SPAN, designed in [packetshark/SPAN.md](packetshark/SPAN.md) and not offered.
- **Bounded.** 4,096 flows, 512 talkers, 256 names and 16 series in one allocation of 934,624 bytes at START; one hash probe a frame. Host bench: 83 to 194 ns a frame from 64 to 10,000 concurrent flows; a tick with the table full 10.7 us; a page of 24 flows 28 to 40 us. **None is a K230 figure.**
- **On the screen.** A FLOWS tab between NETWORK and PACKETS: a traffic map (this device at the centre, the busiest addresses around it, lines by bytes in the protocol's hue; EXPAND puts it on the full screen, every address whole), CONVERSATIONS, TALKERS and SERVICES, and a flow's sheet (its ends and how each is known, bytes each way, the TCP timeline, the last minute, its packets). LIVE and the summary have a FLOWS line; NETWORK's devices, INSPECT's packets and PORT's routers lead to their flows.

## 5. Privilege

All Doors processes run as root (docs/ARCHITECTURE.md). The capture helper does not stay root: it applies **least privilege before it reads untrusted data** (ADR-016 rule 17, amendment 2, 2026-11-28; `tools/capture/capture_priv.c`).

1. **When a session opens**, it closes every descriptor it inherited, so only stdin and stdout (the shell's socketpair) and stderr (`/dev/null`) remain. Then it opens its log.
2. **At START, still as root**, it:
   - takes its lock and opens the capture source;
   - prepares its captures folder and keeps a descriptor to it. The folder is made 0700 if missing and refused if it is a link. An existing folder is handed to the capture identity only if it is already the identity's, or a root-owned `Captures` in a parent that only root can write. Any other folder a path names is refused and left as it is.
3. **Before the first frame is read**, it:
   - sets `no_new_privs` and clears the bounding set;
   - gives itself a network namespace of its own: the capture socket it holds keeps working, and any socket made later reaches no network;
   - leaves uid 0 for its own identity `pos-capture`, uid and gid 65532 with no supplementary groups (defined in the image, used numerically);
   - empties every capability set and marks itself not dumpable. A kernel that refuses to clear the ambient set or to mark it refuses the capture.
4. **It proves it.** It reads `/proc/self/status` back, checks that uid 0 cannot be taken back, and reports `note caps ...` and `note identity switched uid=65532 gid=65532 groups=0`. Any step that fails, or any check that does not read back as expected, **refuses the capture** (`error privilege`, logged without a packet). No frame is processed, and the helper ends at once, because a failed step may have left it partly privileged.
5. **It sets its parent-death signal again**, which the identity change clears, so it still dies with the shell.
6. **It installs its system call filter** (amendment 3), for the rest of its life, and proves it (`Seccomp: 2`, a refused `socket()`), reporting `note seccomp filter=2 receive-only=source`. From then on:
   - the capture socket only receives: no write, `sendto`, bind, connect, socket option (no promiscuous membership, no new filter) or `ioctl` on it;
   - files are named with `renameat2` and no flag, or `RENAME_NOREPLACE`; any other flag (exchanging two names, a whiteout) ends the helper, and a recording's writer too;
   - no socket is made and no descriptor copied, and no program runs;
   - any call outside the helper's few ends it at once (SIGSYS), which the app reports as `FILTERED (SIG 31)`, not as a crash.

   After STOP the socket's number is kept taken, so a save never gets it. A failure refuses the capture as in step 4.

The log keeps the descriptor opened in step 1 and is never rotated or reopened by the helper.

**What this leaves a decoder fault.** It holds `pos-capture`, the descriptors already open (the capture socket, the lock, the log and the captures folder) and the filter's few calls.

- *It still can:*
  - receive on the capture socket and read its counters;
  - write lines to the shell and to its log (it cannot truncate the log);
  - create, write, rename or delete regular files in its folder, but not links or folders;
  - read what any user may read.
- *It cannot:*
  - send a frame, rebind the socket, set it promiscuous or change its filter;
  - make a socket, copy a descriptor, run a program or map executable memory;
  - open root's files or device nodes, or write anywhere else;
  - become root again.

The image sets `fs.protected_hardlinks` and `fs.protected_symlinks` to 1 (`/etc/sysctl.d/60-doors-links.conf`). The app lists only single-name regular files in the folder (no links, no second names). A helper started without root (the host tests) has no identity to leave: it still drops what it holds, checks it and says so (`note identity unprivileged ...`).

**SAVE** writes through the folder's descriptor (`openat`, `renameat`, `fstatvfs`), so it needs no path into `/root`. New captures belong to `pos-capture`, 0600, in its 0700 folder. Captures saved before amendment 2 keep their owner. The shell, which is root, lists and deletes all of them as before.

**Verified.**

- On Unit A, before amendment 2 (§9.2): every capability set, the bounding set included, read 0 with `NoNewPrivs: 1` while the capture ran (VERIFIED).
- The identity change, VERIFIED on the host as root (`make packetshark-priv-test` under `wsl -u root`): uid and gid 65532, no groups, no capabilities, `no_new_privs`, not dumpable; its own network namespace; root's files and a root-owned 0660 device node refused; no raw socket; uid 0 refused; no inherited descriptor left, including one above 1023; SAVE into the prepared folder; a folder that is not a `Captures` folder refused; the helper dying with its parent; a forced failure refusing the capture and ending the helper.
- A live capture on the host's `eth0` with a libpcap build (`POS_CAPTURE_PRIV_LIVE=eth0`): frames read after the change, promiscuous mode never set, the capture saved as `pos-capture`. Under the filter: `Seccomp: 2`, and the drop counters still read (the evidence knows its losses).
- The filter, VERIFIED on the host as root and without (`tests/capture_priv_test.c`): on a real AF_PACKET socket, sending, binding, connecting, promiscuous membership, filter changes and `ioctl` are refused; so are new sockets, `sendmsg`, descriptor copies and executable memory. `prctl`, `execve`, `ptrace`, `kill` and the x32 ABI end the process with SIGSYS. Every PacketShark helper test runs under it. The riscv64 build's call numbers match the target glibc (VERIFIED by disassembly).
- **On Unit A (28 November 2026)**, VERIFIED, with the build installed for the run and then restored exactly:
  - The filter test on the image's kernel: refused calls are refused, other calls end the process, and the kernel logs each kill.
  - Ethernet and Wi-Fi with a physical START: `/proc` shows uid and gid 65532, no capabilities, `Seccomp: 2` and a network namespace of its own. Promiscuous mode is never set, and the drop counters read.
  - MARK, its evidence, HOLD, RESUME, STOP (also through the Companion methods), SAVE as the identity's 0600, and an earlier root capture left as it was. Leaving the app leaves no helper.
  - The link settings apply through `S02sysctl`.
  - Not verified on the unit: deleting a saved capture from the app (host-tested).

**Release checklist (next image build).** Amendments 2 and 3 were validated with the helper and the shell installed on a 0.5.0 image. The next release build must also:

1. carry `/etc/sysctl.d/60-doors-links.conf` and the `pos-capture` account (65532, `POCKETOS_USERS` in the `pocketos` package). The helper uses the number, so it works without the account;
2. on the release candidate, with a physical START: confirm that a capture saved as `pos-capture`, and one saved before amendment 2 (root's), are listed, open nothing, and can be deleted from the app;
3. read `fs.protected_hardlinks` and `fs.protected_symlinks` as 1 after a cold boot;
4. confirm that a capture ended by unplugging the cable reports the link loss, not `FILTERED`.

Promiscuous mode is not offered in this version: the app shows OFF and takes no tap on the row, and the helper refuses a start that asks for it. A test kit's build has it as MIRROR (ADR-016 amendment 12; [packetshark/STATUS.md](packetshark/STATUS.md) §9): libpcap sets it by socket membership, and the kernel takes it back when the socket closes (tested on the build host for every way a capture ends; on the unit it is gate H-PROMISC, not run).

## 6. The line protocol

Tab-separated lines of at most 1024 bytes on the helper's stdin and stdout (`core/pocketpcap/ppc_proto.h` is the reference). Commands may also be typed with spaces, so the helper can be driven by hand from a serial console:

```
$ pos-capture session
hello	1	0.4.0	pcap
state	idle	none	-	0	1
start eth0 headers 0 all 900
note	caps	dropped bnd=empty
state	capturing	none	eth0	100	1
stats	250	12	12	0	0	0	0	1834	0	0	1	12	12	0	0	...
window 1 tail 9 0
rows.begin	1	0	3	12	1	12
row	4	1203466	2011	in	4	ARP	60	0	02:..	broadcast	Who has ...
...
stop
quit
```

Since M12.1 (protocol 5) there is also the command `net <req>` and the events `net` (the 33 figures of `struct ppc_net_totals`, once a second with `diag`, on stop, and before each answer), and the answer to `net`, queued whole: `net.begin <req>`, `net.host <mac> <ip|-> <flags> <pkts> <bytes> <name|->`, `net.srv <ip> <mac> <relayed> <offers> <acks> <naks> <seq> <lease_s> <router|-> <dns|-> <mask|->`, `net.lease <ip> <mac> <server> <lease_s> <rel_us> <seq> <name|->`, `net.evt <kind> <sev> <count> <seq> <first_us> <last_us> <ip|-> <mac|-> <ip2|-> <mac2|->`, `net.end <req>`. An address on these lines is dotted IPv4 or a colon MAC the helper wrote; the parser refuses anything else in its place, and a name is made printable ASCII.

Since N1.0 (protocol 6) there are the commands `mark` and `evid <req> <id>` (id 0: the newest mark), and the events `mark <id> <first> <at_ms> <state> <seq> <wall_s>` (the answer to `mark`, queued, never dropped) and the answer to `evid`, queued whole: `ev.begin <req> <id> <first> <last> <at_ms> <state> <seq> <wall_s> <now_ms> <cfilter> <unanalyzed> <edge_lost|-> <edge_from|-> <edge_to|->` (the wall clock at the mark, at STOP for a mark set after it; the capture filter the source applied; a hex mask of the classes whose analysis could not start, among DNS 4, DHCP 8 and ARP 10; the losses at the mark: `0 - -` read at the mark, `<lost> <from> <to>` lost between two good readings on either side of it, `- <from> -` not known since the good reading at `from`), two of `ev.win <side> <flags> <span_ms> <watched_s> <held_s> <shed_s> <lost> <kept> <more> <k1..k18> <lost_near> <unknown_from|->` (side 0 before the mark, 1 after; the eighteen counts by kind; what was lost in a spell reaching past the window's far end; since when its losses are not known, `-` when they are; flag 16: spells the history could not keep), each followed by its rows `ev.obs <side> <kind> <flags> <t_ms> <seq> <alive> <mac|-> <ip|-> <ip2|-> <a> <b>` (alive: 0 the packet has left the buffer, 1 its row remains, 2 whole), and `ev.end <req>`. A mark that is not held is refused with `error nomark`, a mark before START with `error state`.

Since R1.0 (protocol 9) there is the event `record <done|fail> <bytes> <name|code>`, sent just before `saved done`: the session record SAVE wrote beside the capture, or why it did not (`nospace`, `io`, `toolarge`, `refs`); the capture is saved either way.

Since R5 (protocol 10) the command `reopen <name>` (a saved capture's name, never a path) opens a capture SAVE wrote, read-only, instead of `start`; when its file has been read to its end the helper says `reopened <name> <record> <schema> <keep> <medium> <lost> <known> <counted-only> <held> <expired> <bytes-expired> <marks> <duration-ms> <started-utc|-> <stopped-by> <interface|->`, where `<record>` is `none`, `ok`, `bad`, `newer`, `other`, `mismatch`, `toolarge` or `unreadable` and the figures are the record's only when it is `ok` ([packetshark/REOPEN.md](packetshark/REOPEN.md) §2).

Since FLOW (protocol 12) there are the commands `flows`, `flow`, `flowof`, `talkers` and `services`, the `view` command's optional ninth word (a flow's id), the totals `flow` (23 figures, once a second with `diag`, `net` and `port`) and the answers `flows.*`, `flow.detail`, `flow.series`, `flow.end`, `flow.of`, `talk.*` and `svc.*`; field orders in `core/pocketpcap/ppc_proto.h`, section FLOW, and [packetshark/FLOW.md](packetshark/FLOW.md) §3. A note `flow.bytes <n>` says the tables' size at START.

Since EVIDENCE OUT (protocol 13) there are the commands `vexpr <view-id> <time|newest|len> <expr|->` (the view's expression: the rest of the line, compiled by the helper and ANDed with what `view` set; `view` keeps it, `vexpr` keeps the chips, `-` clears it), `xcount` and `export <req> <scope> <format> <table> <id> <from_ms> <to_ms> <arg|-> <expr|->` (`struct ppc_export_spec` in its order, enums as numbers; the table `5`, SERVICES, was added after PORT) and `save`'s format word; and the answers `vexpr.ok <view-id> <canonical|->`, `vexpr.bad <view-id> <pos> <why>` (the byte of the expression and an upper-case reason; the view stays as it was), `xcount <req> <packets> <whole> <summary_only> <expired> <bytes>` (whole and summary only add up to packets), `export.run <req> <done> <total>`, `export.done <req> <done> <total> <bytes> <omitted> <name>` and `export.fail <req> <nospace|io|empty|toolarge|state|badscope|view>`. An expression is printable ASCII with spaces, never a tab or a control byte, at most 255 bytes; every line has exactly its fields. Field orders in `core/pocketpcap/ppc_proto.h` and `ppc_proto.c`, section EVIDENCE OUT; the expressions in [packetshark/EVIDENCE.md](packetshark/EVIDENCE.md) §2. **Exports** ([packetshark/EVIDENCE.md](packetshark/EVIDENCE.md) §3; ADR-016 amendment 9, accepted 2026-12-16; host-tested only): the helper answers `xcount` and `export` only for a stopped capture (a reopened one once its replay has ended), never while it captures, holds or saves, and one export at a time; anything else is `export.fail <req> state`, and `save` is refused while an export is written. `xcount` answers at once and writes nothing: the scope's packets held, of them whole and summary only, a finding's packets that are gone (0 for other scopes), and the file's size at most. `export` is refused before a byte is written when its scope does not resolve (`badscope`: a flow, an event or a device the tables do not hold, an expression beside the scope, FLOW or FINDING in AIR), when SHOWN names a view the list no longer shows (`view`: SHOWN is the packet list by its view id, matched by the list's own filter), holds nothing to write (`empty`: no packet with its bytes for a packet file, no row for a CSV, no packet held or named for a report), is larger than 64 MiB (`toolarge`), or the folder has less room than that size and 4 MiB (`nospace`). Then one `export.run` line, the file written 1,024 packets or rows a turn of the helper's loop with `export.run` progress, and `export.done` (packets or rows written of the total; the bytes on the disk; `omitted`, the scope's packets not in the file: summary only and expired for a packet file, expired for a CSV or a report), or `export.fail` with `nospace` or `io`. The file is `export-YYYYMMDD-HHMMSS-<scope>.<pcapng|pcap|csv|html>` in UTC (`-2`, `-3` ... when a name is taken; `export-NNNN-<scope>...` when the clock is not set), 0600 in the captures folder, written as SAVE writes: a part file made through the folder's descriptor, synced, renamed without replacing, the folder synced. A failure, `quit`, `discard`, a signal or the shell going removes the part file; a part left by a helper killed outright is swept by a later START as SAVE's are.

Since PORT (protocol 11) there are the command `port <req>`, the totals `port` (the 30 figures of `struct ppc_port_totals`, once a second with `diag` and `net`, on stop and before each answer), `port.id` (the identity PORT headlines, queued whole when it changes), and the answer, queued whole: `port.begin`, at most 8 `port.nbr`, 4 `port.stp`, 1 `port.dot1x`, 16 `port.vlan`, 8 `port.rtr`, 16 `port.pfx`, 4 `port.d6`, 12 `port.evt`, and `port.end`. Field orders: `core/pocketpcap/ppc_proto.h`, section PORT. The note `port.joined <hex>` says, once at START, which groups the source joined.

Since N1.2 (protocol 7) there is `intel <req> <mark> <pair>` (mark 0: the newest; pair 1 the minute after the mark against the minute before, pair 0 the minute before against the two before it). Its answer is queued whole and never logged: `in.begin <req> <mark> <pair> <at_ms> <now_ms> <final>`, two of `in.vis <side> <from_ms> <to_ms> <watched_s> <held_s> <shed_s> <gap_s> <frames> <lost_lo> <lost_hi> <loss_known> <own_in> <own_out>` (side 0 the reference, 1 the window compared), five of `in.cmp <metric> <verdict> <quality> <reason> <notes> <n0> <n1> <k0> <k1> <stat0> <stat1> <und0> <und1> <p_e6> <ref:alive|-> x4`, and `in.end <req>`. At most 816 bytes. A mark that is not held is refused with `error nomark`.

Commands: `start <iface> <headers|full> <promisc> <all|ip|names|noself> <limit_s>`, `hold <0|1>`, `stop`, `discard`, `view <id> <time|newest|len> <classes> <host|-> <port> <pinned> [<signals> [<diag>]]` (M5: the list's display filter and sort; M7: a hex mask of findings; M11.1: one diagnosis code), `marks <req> <buckets>` (M7: which of at most 64 equal parts of the view hold a finding), `save` (M8), `window <req> <tail|seq:N|rank:N|us:N> <before> <after>` (at most 48 rows of the view), `inspect <req> <seq> <step>` (M6: one packet, or its neighbour in the view), `pin <seq> <0|1>`, `stats`, `quit`. Events: `hello`, `state`, `stats` (4 Hz; `match` is the view's count), `bin` (each elapsed second), `rows.begin`/`row`/`rows.end` (`rows.begin` carries the anchor's rank, `row` its flags: pinned, bytes gone), `pkt.begin`/`pkt.ends`/`layer`/`field`/`hex`/`pkt.end` (the inspector's packet, queued whole), `pinned`, `finding <layer> <text>` (inside a packet), `detail <layer> <text>` (M11.1: the diagnosis of the packet, inside it), `diag` (M11.1: the 36 figures of `struct ppc_diag`, once a second while capturing and on stop), `marks`, `saved <run|done|fail> <packets> <total> <bytes> <name|code>`, `error <code> <text>`, `note`, `bye`. Protocol 10 (R5: `reopen`, `reopened`; protocol 9 was R1.0: `record`; protocol 8 AIR W1: the air plan, `medium`; protocol 7 N1.2: `intel`; protocol 6 was N1.0: `mark` and `evid`; protocol 5 was M12.1: `net` both ways; protocol 4 was M11.1: a sixth counter on `stats`, `diag`, `detail`, the view's diagnosis; protocol 3 was M7 and M8, protocol 2 M5): the shell and the helper are installed together, the shell refuses a helper of another protocol. It refuses it at the hello and says what each side speaks, on setup (`! HELPER PROTOCOL 9 · THIS SHELL NEEDS 10 · INSTALL THEM TOGETHER`) and once in the log, with the two numbers only. Unknown words are ignored on both sides for robustness; that is not compatibility between versions (`ppc_proto.h`). Packet-derived text is ASCII; the inspector's own words may carry two UTF-8 marks, the middle dot and the right arrow (`ppc_sanitize_marks`), and nothing else. Snapshot lines (`stats`, `bin`) are dropped and counted (`ui_skipped`) when the shell has not read the previous ones; answers are queued in a 64 KiB buffer or refused with `error busy`. Sequence numbers start at 1 and are never reused; a packet that left the store is simply not there.

## 7. The screens

Portrait: five tabs, LIVE, PORT, NETWORK, FLOWS and PACKETS (R4; PORT since the PORT phase, §4g, FLOWS since FLOW, §4h, both absent for AIR; INSPECT is PACKETS' second page: a row opens it, Back returns to the list), and a capture bar at the foot. Landscape has a shape of its own (§7a). The header's hint always states the capture: `NOT CAPTURING` (`SIMULATED` in the simulator), `CAPTURING · ETH0`, `HOLD · ETH0`, `STOPPED · ETH0`, `CAPTURE ENDED`.

| View | What it shows | Bar |
| --- | --- | --- |
| Setup | READY or NO LINK; the interfaces from sysd (`system.status.network`; Ethernet with a carrier and Wi-Fi while associated are selectable, Wi-Fi with its network's name from netd, §2a); capture options (stored bytes, stop after, capture-filter preset, promiscuous OFF); the privacy note; CAPTURES, the folder's captures and exports counted, a tap to CAPTURES | START CAPTURE |
| CAPTURES (EVIDENCE OUT; [packetshark/EVIDENCE.md](packetshark/EVIDENCE.md) §4) | LIVE's face, as a mark's evidence is, on setup and on a stopped or reopened capture (never while one runs): `Captures` and BACK; what the folder holds and the free space; ALL / CAPTURES / EXPORTS where both kinds are there; a row per file, the newest first: when, what (a capture's format, size and record; an export's scope, format and size); a tap opens the file's sheet: a capture's OPEN, EXPORT… (reopen, then the EXPORT sheet) and DELETE (with its record), an export's DELETE alone and where it opens (Wireshark or tcpdump, a web browser, a spreadsheet, on a computer); how a file leaves (SSH or the card; nothing is sent). Wide: what the folder holds beside its files. BACK, Back and the LIVE tab return to LIVE | as LIVE's |
| The EXPORT sheet (EVIDENCE OUT) | A sheet over the app, for a stopped or reopened capture only: WHAT (the scope in words, a switch to PINNED and the whole capture), AS (PCAPNG, PCAP, CSV and its table, REPORT; CSV and REPORT describe the whole capture and say so), WHAT IT HOLDS (`xcount`: in scope, with their bytes and in the file, summary only and not in it, expired, an estimated size), PRIVACY, WHERE; EXPORT, then its progress, its file and `OPEN CAPTURES ›`, or why it was refused. Reached from the summary (`EXPORT… ›`), PACKETS' bar, a flow's EVIDENCE, a device's, a finding's and a TO CHECK item's sheet, PORT's last slab, a mark's page and a capture in CAPTURES, each with its scope set | - |
| Capturing, hold | CAPTURING or HOLD chip, interface, link speed, stored-bytes mode, elapsed; a banner for kernel drops, shedding, or what HOLD is counting. TRAFFIC: packets per second, throughput, the graph of the last 60 seconds (DS §59.5) and a readout of the selected or newest second (`03:55 · 6 885 PKT · TCP 99%`, `00:06 · HELD · 300 PASSED`); a tap on a column selects that second, a second tap clears it; the readout's `› PACKETS` opens PACKETS. PROTOCOLS: each class's packets in the newest second and its share of the session's stored packets, a tap opens PACKETS. SESSION: packets, bytes, dropped, buffer fill. SIGNALS: the six findings' counts, each a tap to its packets; the DNS and TCP diagnosis lines, each a tap to its sheet (§4b; wide: under TRAFFIC); the NETWORK line, a tap to the network overview (§4c). Above the bar, MARK THIS MOMENT and, once there is a mark, the count of marks (§4d) | FILTER, HOLD or RESUME, STOP |
| NETWORK (M12.1's overview; a tab since R4) | `Network overview`; what it rests on; SEEN ON THIS INTERFACE (devices, DHCP servers, ARP pairs, to check; the classes' shares); FINDINGS, every finding in one list (R4: the events, the DNS and TCP diagnosis worth a look, the per-packet findings), at most eight rows, each in three lines - `! CHECK` or `NOTE` and what was observed, its evidence, its limits and what else it could be - a tap to its sheet or its packets, then what kept the list from being complete; DIAGNOSIS (DHCP, ARP, DNS, TCP), each a tap to its sheet; DEVICES, at most eight by bytes sent, with roles, name, MAC, frames, bytes and share, each a tap to what names it and its packets (R4). For AIR, `Nearby`: access points, channels, stations by pseudonym, and the findings' word that AIR draws none. Without a capture it says where its contents come from. Wide: figures and findings beside diagnosis and devices. LIVE's NETWORK (NEARBY) line, the tab and key 2 open it; Back returns to LIVE | the state's buttons |
| A mark's evidence (N1.0) | LIVE's third face, in LIVE's place under the same tabs: `Mark 2 of 3`, the arrows to the other marks and BACK; when it was set; WHAT WAS WATCHED (the window before and the window after); OBSERVED (DHCP, ARP and DNS messages counted before and after); OBSERVATIONS, at most twelve a side, each a tap to its packet in INSPECT, and the three classes' packets in PACKETS; WHAT THIS CAN AND CANNOT TELL. Wide: windows, counts and limits beside the observations. Back, BACK, the LIVE tab and key 1 return to LIVE (§4d) | MARK and the marks' count; the state's buttons |
| Stopped | STOPPED and why (BY YOU, TIME LIMIT, LINK LOST); after SAVE its progress, then `SAVED · n PACKETS · size · name`, or why it was not saved. The summary ends with `EXPORT… ›` and `CAPTURES ›` (EVIDENCE OUT). SAVE's sheet chooses PCAPNG (the default) or PCAP | SAVE (primary until saved), NEW CAPTURE, DISCARD |
| PACKETS (M5) | FILTER, the filter in words (the chips' words, then the expression's canonical text) and the count (`312 OF 48 417 PACKETS`), the sort (`TIME ↓` oldest first, `TIME ↑` newest first, `LEN ↑` largest first), FOLLOW; the column heads; a window of 56 px rows (time and gap, direction, protocol word in its class hue, source → destination, length, the row's sentence, `PIN` on a pinned row); a rail that jumps anywhere in the view; `FOLLOWING THE NEWEST` or `VIEW HELD AT #n`, and where the buffer starts. A drag moves the list a row per 56 px and holds it; a tap opens the row in INSPECT. The filter sheet: the EXPRESSION (EVIDENCE OUT: a field the system keyboard types into, APPLY and CLEAR, the helper's reason under it at its character when it is wrong, quick terms from the packet and the flow, a help line), one protocol class or all, the host and port a FILTER BY set, PINNED ONLY, the findings, and the three filters told apart (capture, display, an export of the packets shown) | FILTER while following, `LIVE ↓ n` (the newer packets) while held, `EXPORT…` on a stopped or reopened capture; the state's buttons |
| INSPECT (M6) | The packet's number, class and time, gap, direction, bytes on the wire and stored, PINNED; PIN, previous, next (the list's order); the two ends as slabs that filter on their host; the layers (the deepest open) with 36 px field rows that select; the stored bytes in hex (at most 512), the selected field's bytes marked | FILTER BY (the selected field's host, port or class); the state's buttons |
| Helper stopped | The error panel: what happened and its signal, that the interface was released, that the packets went with the helper and nothing was written; the last session's figures | NEW CAPTURE |

FULL, no time limit, SAVE, deleting a saved capture or an export, DISCARD, NEW CAPTURE with packets, and Back with packets in memory each ask first, the safe choice accented; the last three say whether a saved file stays. The screen stays on while PacketShark is in front (`awake_apps`, ADR-016 rule 14), and the power key leaves it on while a capture runs, is on hold or is starting, and says why, so a capture never runs behind a dark panel. The one exception is a recording to the card: the owner may put the screen out over it, and the first thing said when it wakes is that it runs (amendment 10, rule 64; `tests/capture_screen_shell_test.sh`). A capture chosen to KEEP RUNNING WHEN I LEAVE is another (amendment 11, rule 78): the timer and the power key both put the screen out over it, and it too is spoken of first on waking.

**A turn of the screen during a capture.** Turning the screen (the rotation setting, or the keyboard attached or removed in Automatic) restarts the shell, which would close PacketShark and discard its capture without asking. So while a capture's packets are in memory - capturing, held, saving, or stopped - PacketShark holds turns off (`pocketos_shell_hold_turn`, `docs/api/shell.md` `turn_waiting`); setup, the error panel and a reopened capture, whose file is on disk, do not. A turn asked for meanwhile waits, and a sheet says so once a capture: `Turn the screen after this capture?`, that turning now stops the capture and removes its packets from memory, whether a saved file stays (as LEAVE and DISCARD say it), and that the screen turns when the capture ends. KEEP CAPTURE (accented) or Back leaves the capture as it was and the turn waiting; TURN NOW turns at once, and the capture stops and its packets go with the app, as LEAVE's do. Whatever ends the capture - DISCARD, NEW CAPTURE, TURN NOW, a helper that ends, or leaving PacketShark - lets the turn go: the shell turns at once and comes back in PacketShark on setup (on the launcher after leaving). A turn put back before then (the keyboard attached and removed again) is never applied.

Screenshots of every state, both orientations: `PACKETSHARK_SHOTS=<dir>` on `packetshark_app_test`.

## 7a. The wide shape and the keys (M9)

**Wide (mockup 08, DS §59.7).** Chosen from the room (wider than tall and at least 900 px), not from the orientation. The shell builds no header in landscape (`POCKETOS_HEADER_NONE_LANDSCAPE`); the app's own top row starts at the display's top edge, clear of the corners: a back slab (the Back action: it asks before leaving a capture), LIVE, NETWORK and PACKETS (R4: each as wide as its word, at least `POCKETUI_TOUCH_MIN`), the state chip with one line of the session (`ETH0 · 00:04:13 · 48 417 PKT · 0 DROPPED`, shortened where it does not fit: with MARK in the row on LIVE a running capture keeps its elapsed time; once the capture has stopped MARK leaves the row and the line has its room back, and where the count of marks remains a line that still does not fit keeps where and why it ended, then why alone; the mark that a companion is reading is fitted with the line, so neither is cut by dots), and the capture's buttons, all 92 px high (`PSK_TOP_H_WIDE`, DS §59.18; 72 px before, and 56 until the owner's finger test of 2026-12-16; in the tall shape the tabs are 72 px, `PSK_TOP_H`, and tabs and buttons answer 4 px beside themselves). What a finger hits is not what is drawn: invisible targets (`ui/psk_edge.c`) share the row from glass to glass, Back with the display's left corner, the last button with the right one, neighbours meeting in the middle of their gap, each reaching 12 px (`PSK_TOP_REACH`) below the row, over the pages' top padding, where no page has a control; none is over the state. A press shows on the control and as a bar under the row, a finger that slides off does nothing, and under a sheet the targets are gone. They lie in a box of the app's root, because LVGL finds a tapped object inside its parent's area only; this replaces the back slab's own holder (finding H6 of the finger test on Unit A, 2026-11-26; §9.15). FILTER is in the row on PACKETS alone; its key works everywhere. The tall shape is unchanged. Under it LIVE is two columns: the rate, the totals and the larger graph; the classes' shares as one strip with the largest named, the buffer's line, and NEEDS A LOOK, a row for each finding that was counted (DS §59.18). PACKETS is the list with the inspector beside it: a row is one 40 px line (time, word, addresses, length, sentence), a tap fills the inspector without leaving the list, and a selected field offers FILTER BY in the top row. There is no INSPECT tab. The same objects serve both shapes; they are moved, not built twice.

**Keys.** A keyboard does what the screen's controls do and no more: no key starts a capture, answers a sheet or deletes a file.

| Key | Does |
| --- | --- |
| Esc | one level back (the Back action) |
| 1, 2, 3, 4, 5; Tab | LIVE, PORT, NETWORK, FLOWS, PACKETS, as the tabs are on the screen (FLOW; for AIR, which has neither PORT nor FLOWS, 1, 2, 3 as before; before R4: LIVE, PACKETS, INSPECT); the next tab, and INSPECT after PACKETS once a packet is open in the tall shape |
| Space; S | HOLD or RESUME; STOP |
| F | the filter sheet |
| Up, Down | PACKETS: the previous or next packet of the list (the list follows it); INSPECT: the previous or next field |
| Left, Right | INSPECT and the wide shape: the previous or next packet |
| Home, End | PACKETS: the oldest end; the newest (FOLLOW) |
| Enter | PACKETS: the selected packet in INSPECT; INSPECT: FILTER BY the selected field |
| P | PIN or unpin the inspected packet |
| M | LIVE: MARK this moment, wherever MARK is offered (N1.0, §4d) |

The key table is this milestone's reading of "keyboard keys": the design package's own table is outside the repository, so it is for the owner to confirm or change.

## 8. Building and running

```sh
# host: helper and every PacketShark suite
make tools/capture/pos-capture packetshark-test
make packetshark-san-test                  # ASan + UBSan, fuzz 60 s
make tools/capture/pos-capture packetshark-n1-test   # MARK and its evidence alone (N1.0)
make packetshark-intel-test                  # the intelligence engine alone (N1.1; packetshark-test runs it too)
# host build with a live source: point it at libpcap headers and a library
make PACKETSHARK_PCAP=1 PACKETSHARK_PCAP_CFLAGS=-I<dir with pcap/pcap.h> \
     PACKETSHARK_PCAP_LIBS=<path to libpcap.so> tools/capture/pos-capture
# simulator: captures synthetic traffic by default
cmake -S ui/shell -B <build> -DLVGL_DIR=<lvgl> -DPOCKETOS_DISPLAY=sdl && cmake --build <build>
SHELL_BIN=<build>/pocketos-shell bash tests/packetshark_shell_test.sh
# the evidence page alone, both shapes (PACKETSHARK_SHAPE=portrait or landscape: one of them)
PACKETSHARK_ONLY=n1 SHELL_BIN=<build>/pocketos-shell bash tests/packetshark_shell_test.sh
# EVIDENCE OUT's screens alone (CAPTURES, the EXPORT sheet, the EXPRESSION, SAVE's format)
PACKETSHARK_ONLY=evidence SHELL_BIN=<build>/pocketos-shell bash tests/packetshark_shell_test.sh
```

The image builds `pos-capture` with libpcap (`PACKETSHARK_PCAP=1` in `platforms/k230/package/pocketos/pocketos.mk`; the package selects `BR2_PACKAGE_LIBPCAP`, the same 1.10.5 the toolbox's tcpdump already put in the image). `-DPOCKETOS_WITH_PACKETSHARK=OFF` builds the shell without the app.

Overrides: `POCKETOS_CAPTURE_HELPER` (the helper's path), `POCKETOS_CAPTURE_SOURCE` (`synth:PPS[:SEED]`, `file:PATH`, or empty for the chosen interface; for tests the synthetic source also takes `crash=N`, `step=N,S` and `burst=N,MS`, N frames due at once MS after the start), and for a replayed file alone `POCKETOS_CAPTURE_SELF_MAC` (the MAC to take as this device's, so the replay's frames have a direction; a pcap file carries none). `tests/ppc_evid_mkfixtures <dir>` writes the five evidence fixtures as pcap files. Fixtures: `tests/ppc_mkfixtures <dir>` writes the decoder fixtures (documentation addresses and example.net names only); their expected rows are `tests/data/packetshark/*.expected`. No real capture is ever committed.

## 9. Validation

### 9.1 Host (build host, x86-64, WSL Ubuntu 22.04, GCC 11.4)

| Suite | What it covers | Result |
| --- | --- | --- |
| `ppc_decode_test` | each protocol; QinQ and extension headers; fragments; HEADERS keeps no HTTP payload and the whole DHCP message; every cut of four frames on the heap; DNS compression, loop, forward pointer, label limit; a million frames with no allocation | pass |
| `ppc_pcapfile_test` | write and read back; byte-swapped microsecond files; damaged files refused | pass |
| `ppc_store_test` | seq never reused; both rings evict independently; a pin whole after 200,000 packets (F7); allocation failure | pass |
| `ppc_stats_test` | seen = stored + held + shed (T1); bins; a 56-year clock step and one back leave relative time continuous (T3) | pass |
| `ppc_proto_test` | every command and event round-trips; damaged lines refused; longest lines fit | pass |
| `ppc_fuzz` | decode + store rule + format + DNS names on mutated fixtures (no libFuzzer on this host: its own mutation driver); 60 s under ASan and UBSan in `packetshark-san-test` | no finding |
| `pos_capture_test.sh` | every fixture against its expected rows and against the host's tcpdump; a session through a pipe; busy lock; SIGTERM; clock step; time limit; damaged replay; S4, S5, S7; the bench | pass |
| `psk_model_test`, `psk_session_test` | the model; the graph's ladder at 0, 1, 9, 10, 99, 100, 1 000, 10 000 and 1 000 000 and that it never falls; the 60-second window; the readout of a busy, quiet and held second; the client against the real helper: crash, hang, no hello, missing helper, protocol damage, abandon under 500 ms, twenty cycles with no child or descriptor left | pass |
| `packetshark_app_test`, `packetshark_shell_test.sh` | every M3 state in both orientations; targets and safe area; confirmations; crash and `kill -9` shown within a second; twenty opens and closes leave no helper, timer or object. M4: LIVE within 2 px of mockup 01's boxes (status, traffic, graph, protocol cells, session, tabs, bar); every class drawn in its own hue (snapshot); a tapped column moves the readout to that second and stays on it; held seconds marked at the baseline; the readout and a protocol open PACKETS; nothing clipped or overlapping in every theme and display mode and every text size; at 8 000 synthetic pps the poll's work under 4 ms (host: 0.2 to 1.0 ms) | pass |
| `ppc_signals_test` (M7) | each finding and what must not be one (keep-alive, bare ACK, the other direction, a query, NetBIOS, a later fragment); the sequence space wrapping; a SYN reported once at 3 s and never while frames pass unseen; 20,000 connections through 16 entries; the late mark in the store and the views that filter on findings; Ethernet padding not counted as payload | pass |
| M7 to M9 in the suites above | `pos_capture_test.sh`: the five counters, views of findings, marks, SAVE refused while capturing and under `/tmp`, two saves two files, 0700/0600, no part file left (also after a quit mid-save), the file read back packet for packet by `pos-capture decode` and by tcpdump, the log naming no file. `psk_session_test`: the same through the app's client, the finding line under the TCP layer, and the saved captures listed and deleted (another file, a link, a path and a missing name refused). `packetshark_app_test`: SIGNALS and a tap to its packets, the rail's marks, the inspector's finding, SAVE's sheet and outcome, the saved list and its delete confirmation, every key, the wide shape's top row, columns and one-line rows. The fuzz target judges findings on every mutated frame | pass |
| `packetshark_lint.sh` | receive only; one libpcap include; the hot path allocates and formats nothing; the findings allocate once and format nothing; the shell links only the protocol; two files created (the lock, and SAVE's, new and never followed); packets written to SAVE's file and nowhere else; the saved captures listed and deleted, never opened; no key starts a capture, answers a sheet or deletes; no log line from a packet | pass |

| M11.1 in the suites above | `ppc_signals_test`: a query and its answer timed from the latest copy, a retry, an answer with another id or port not taken, an answer never asked for, unanswered at exactly 5 s and once, a late answer timed, response codes counted apart, nothing judged after frames passed unseen, mDNS and LLMNR not entered, IPv6, the 30 s memory, 5,000 queries through 1,024 entries; a handshake timed (and from the first of two SYNs), a SYN-ACK whose SYN was not seen, a handshake whose middle passed unseen, refused, aborted, after close and unseen resets, retransmissions seen, spurious and unseen, out of order against 3 ms and against a 40 ms handshake, one-way connections. `ppc_proto_test`: the sixth finding, the view's diagnosis both ends, the largest `diag` line, every figure in its place, damaged lines, `detail`. `pos_capture_test.sh`: six counters, a `diag` line a second and on stop, DNS answered, timed, unanswered and failed, TCP connected, timed and refused from the synthetic source (which now carries transactions and handshakes). `psk_model_test`: the summary and lines, their severities and ways, singular counts, no share from a few segments. `packetshark_app_test`: the six cells, the two lines and their severity, both sheets (nothing clipped), LIST to unanswered queries and refused connections, OPEN to the slowest handshake, the inspector's sentences, the filter sheet naming a diagnosis, Back closing the sheet, in both shapes. The fuzz target checks codes and table bounds on every mutated frame | pass (WSL Ubuntu 22.04, 2026-11-18; `packetshark-san-test`: 6.7 million inputs in 60 s under ASan and UBSan, no finding; the app test three times in a row) |

| M12.1 in the suites above, and two of its own | `ppc_net_test` (78 checks): requests, replies, gratuitous ARP and probes counted apart; a move a note, the first MAC claiming again a potential duplicate, a change back after a minute not one; a claim during a probe a note that the probed address is in use, the prober's own announcement and a late claim not; this device's three requests unanswered after 2 s and once, another station's never; a sweep at forty addresses in four seconds and not over eighty; the sender mismatch; DISCOVER to ACK as one exchange with its server, lease, name and roles; the router marked only once ARP ties its address to a MAC, and its move a warning; a unicast-answered DISCOVER, a relayed one and a REQUEST from a client that has an address never waited for, a renewal under a used transaction id judged on its own, an ACK in a BOOTREQUEST and a server without an address not taken, a broadcast one unanswered at exactly 10 s from its first copy and once, a late OFFER counted, this device's own judged without the flag, a REQUEST without ACK; NAK, DECLINE, a second server, a short lease, an ACK to INFORM, a relay; nothing judged after frames passed unseen; every cut of a DHCP ACK on the heap, an option longer than the frame, a host name of control bytes; 5,000 stations through 256 places, 1,000 transactions through 64, the ring of 32, nine servers through eight. `psk_net_test` (71): every `net` line both ways, a bad address or kind neither written nor read, the largest totals line; the model takes only the whole answer to the newest request and drops it with the helper; the summaries, the DHCP and ARP sheets and every event's four lines, each a whole sentence that fits its buffer; what was seen names the addresses; only a client's DECLINE is called confirmed and nothing is called an attack; the findings as one list, warnings first; the device lines, shares and filters. `packetshark_app_test` (72 more checks, both shapes): LIVE's NETWORK line and that LIVE alone asks for no list; the overview in LIVE's place with tabs, state and buttons kept; figures, findings, diagnosis and devices; every row a 56 px target; nothing clipped at any text size; a finding's sheet, its packet in INSPECT and its ARP packets in PACKETS; the DHCP and ARP sheets, a lease's ACK; a device's packets; the poll under 4 ms with the overview showing; HOLD said on the page; Back one level at a time; a stopped capture still read; NEW CAPTURE starts from nothing. The fuzz target runs the network intelligence on every mutated frame and checks its tables' bounds and its events' kinds; `packetshark_lint.sh` holds one allocation, no text, no unbounded loop and one place that asks for the lists | pass (WSL Ubuntu 22.04, 2026-11-24; `make packetshark-test`; `packetshark_app_test` 566 checks; `packetshark-san-test` on the final code: 6.5 million fuzz inputs in 60 s under ASan and UBSan, no finding) |

| N1.0 in the suites above, and three of its own | Five fixtures written before the analysis (`tests/ppc_evid_fixtures.h`): repeated DHCP discovery, a complete local DNS transaction, an invisible third-party reply, an observed event during packet loss, a mark followed by silence. `ppc_evid_test` (78 checks) plays them into the history with their own marks, HOLD and lost frames: counts and rows of each window, the visibility of each second, an observation during loss kept, a quiet minute watched whole, the same fixture played twice giving the same answer byte for byte, two observations of one packet in order, more observations than the 2,048 the history holds, routine ARP held to three rows, the ninth mark replacing the first, a mark 1.5 s after START, on HOLD and after STOP. `pos_capture_evid_test.sh` (44 checks) replays the five through the real helper against committed answers (`tests/data/packetshark/evid-*.expected`), twice, and without the MAC named; then live on the synthetic source: `mark` answered at once while the capture goes on, the window after growing, a mark on HOLD, STOP closing the window, a mark after STOP, a mark not held refused, the ninth mark, a row's packet opened by its number, and a log that names no address. `psk_ev_test` (120 checks) takes those committed answers through the parser and the model and checks every word the page would say of them, then the answers no replay gives (frames lost, HOLD, counting only, a window open, cut by START or STOP, or without length, a quiet minute with and without loss, expired packets, every kind with any flags): no verdict word, no percentage, no sentence cut by its buffer. `ppc_proto_test` (83): the two commands and five events both ways, damaged lines refused, the longest lines fit. `packetshark_app_test` part `n1` (101 checks tall, 106 wide): MARK a full target above the bar with LIVE's panels and the capture bar still within 2 px of mockup 01; one tap opens the evidence and the capture goes on; the page's words are the words module's, row for row; a mark near START, on HOLD, near STOP and on a stopped capture; a row to INSPECT, to its neighbours in PACKETS and back to the page; the three classes in PACKETS; a row whose packet left the buffer says so and takes no tap; nine marks; frames lost and a quiet minute shown from the helper's own lines; nothing clipped at Small, Medium and Large. `packetshark_lint.sh`: the history allocates once and formats nothing, an observation is 32 bytes of figures and addresses, no name or payload reaches it, the evidence is asked for in one function and never while its page does not show, a mark sends the helper nothing else, and the words name no missing reply, fault, score or percentage | pass |

`ppc_dissect_test` also checks that every MAC filter the inspector offers matches its own packet. Until 2026-11-18 a broadcast ARP request offered FILTER BY on its Ethernet destination, which listed nothing (§10); when the synthetic source put such a packet under the inspector, the FILTER BY check of `packetshark_app_test` failed intermittently.

Host bench (`pos-capture bench`, x86-64, not a device figure): decode 32 ns/frame, decode + store 95 ns, one row of text 443 ns. Device figures: §9.2. M12.1 adds two lines to the bench: decode with the network intelligence (15 ns a frame beside 8 ns for the decoder alone on the 2026-11-24 host) and the size of its tables (40,368 bytes; 40,384 since N1.0, which gave the tables a listener). N1.0 adds two more: decode with the network intelligence and the evidence history (22 ns a frame beside 20 ns without the history and 12 ns for the decoder alone, 2026-11-25 host), and the size of the history and its marks (74,568 bytes; 74,776 since the review of #188, §9.11). N1.0 in the app, on the host with the synthetic source: from the finger going down on MARK to its evidence on the screen 103 to 115 ms, of which the test's own tap is 100; the poll's work with the evidence page showing 0.3 to 0.8 ms at 2,000 and at 8,000 pps with eight marks held (the same bound as LIVE's, 4 ms); the one poll that lays out a new mark's two dozen rows 1.6 to 5.9 ms; no frame dropped or shed. With the evidence page not on the screen, the poll's worst case at 8,000 pps over five captures each, same host and build tree: LIVE 0.4 to 1.0 ms (master e6aae88f: 0.9 to 1.2 ms), PACKETS following 1.5 to 3.6 ms (master: 3.1 to 3.9 ms). Before the page was taken off the active screen the same measurement read 1.3 to 1.8 ms and 4.3 to 5.9 ms: the cost of some 350 hidden objects in every forced layout pass, found by this comparison and removed. The 4 ms bound on PACKETS is close to what master itself needs on this host (3.9 ms in one of five), so that check can fail on a busy host without a change in the code. **None of this is a device figure** (N1.0 on Unit A: §9.16).

### 9.2 Unit A, M0 to M3 (2026-11-16)

Doors 0.4.0 (`21baeef0`) on Unit A, eth0 up at 100 Mb/s on the owner's LAN. Built from `6755ab9a` against the v0.4.0 SDK sysroot and run from a non-persistent kit in `/tmp` (the kit's shell was built with the simulator's test hooks, so `shell.tap` could press its buttons from the console; the image build has none). The installed system was restored and checked byte for byte afterwards. The full record is outside the repository (`K230-artifacts/packetshark-m0-m3/REPORT.md`); no capture and no address from it is in the repository.

| Check | Result | Class |
| --- | --- | --- |
| Real capture on eth0, 30 s | 91 frames (ARP including the unit's own replies, switch RRCP, NDP router advertisements, SSDP, UDP), 0 kernel and 0 interface drops; protocol words and µs gaps as expected | VERIFIED |
| Capabilities while capturing (S9) | `CapInh`, `CapPrm`, `CapEff`, `CapBnd`, `CapAmb` all 0; `NoNewPrivs: 1` | VERIFIED |
| Priority (D5) | nice 5 | VERIFIED |
| Interface flags (S2) | `0x1003` before, during and after: never promiscuous | VERIFIED |
| Capture socket (S1) | present only between START and STOP or the helper's end (`/proc/net/packet`) | VERIFIED |
| `kill -9` of the helper (S3) | socket released, flags unchanged; the app shows the error panel and stays usable | VERIFIED |
| Lock, down interface, missing interface | `busy`, `down`, `nodev` | VERIFIED |
| Capture-filter presets on eth0 | `ip`, `names`, `noself` start and stop cleanly | VERIFIED |
| Memory with both rings full (P3) | 315,000 synthetic frames at ~19,860 pps, FULL: peak RSS 23.2 MB (budget 32 MiB), 0 drops | VERIFIED |
| Bench, C908 | decode 158 ns/frame; decode + store 688 ns; one row of text 4.7 µs (libpcap dispatch not included) | VERIFIED |
| App: open, START, HOLD, RESUME, STOP, Back → LEAVE | header hint follows each state; opening captures nothing; LEAVE ends the helper | VERIFIED |
| Screen held awake | while PacketShark is in front only | VERIFIED |
| Ten open → START → home cycles | no helper left, shell descriptors unchanged (14), shell RSS +128 kB | VERIFIED |
| CPU, quiet LAN, LIVE showing | shell 1.3 % of the hart, helper 0.05 % | VERIFIED |
| Other services | sysd, netd, radiod, meshcored unaffected (same PIDs) | VERIFIED |
| Logs | lifecycle lines only; no address | VERIFIED |
| Carrier lost while capturing | not tested (needs the cable pulled) | — |
| Line rate (P1, P2) | not tested (the line-rate gate, needs an authorised isolated traffic source) | — |

Two labels were corrected after this run (`a0d26736`: "KILLED (SIG 9)" instead of "CRASHED (SIG 9)" for SIGKILL, "MBIT/S" for the link speed); they are host-tested and were not redeployed.

### 9.4 Unit B, M5 and M6 (2026-11-16)

Doors 0.3.6 base image on Unit B with the PacketShark binaries replaced (portrait, Carbon, text size Large). Unit B's eth0 has no carrier, so everything below ran on the helper's synthetic source (`POCKETOS_CAPTURE_SOURCE=synth:N`, generated inside the helper, nothing transmitted), from a non-persistent kit in `/tmp` (a shell built with the simulator's test hooks, driven by `shell.tap` and screenshots), then the build was installed with a rollback kit. Built from `f98f089b` against the rm69a10 SDK sysroot and Unit B's own libpcap; no firmware flashed. The record is outside the repository (`K230-artifacts/packetshark-m5-m6/REPORT.md`).

| Check | Result | Class |
| --- | --- | --- |
| PACKETS following at 2,000 pps, buffer full and turning | rows in their class hues, the filter in words under the buttons at Large, `BUFFER FROM` moving | VERIFIED |
| Sort, FOLLOW, the filter sheet (one class, PINNED ONLY), FILTER BY on a port | as on the host; FOLLOW disabled in the length order | VERIFIED |
| INSPECT: layers, fields, hex, a field selected, PIN | as on the host; a pinned packet stays in PINNED ONLY after the buffer dropped it | VERIFIED |
| STOP: list and inspector still browsable | VERIFIED | VERIFIED |
| `kill -9` of the helper on INSPECT | error panel, PACKETS says the packets went with the helper, INSPECT disabled, shell descriptors back to 14 | VERIFIED |
| Five open → START → PACKETS → inspect → home cycles | no helper left, descriptors 14 → 14, RSS unchanged | VERIFIED |
| Helper, 8,000 pps, a length-ordered window every 250 ms for 10 s | 0 shed, 0 drops, 0 skipped snapshots, no `busy` | VERIFIED |
| Bench, C908 (`pos-capture bench`) | a filter over a full store (65,536) 2.4-3.1 ms, the length order 14.9 ms, one packet dissected 52 µs; decode 160 ns, decode + store 742 ns (unchanged) | VERIFIED |
| Shell cost, 2,000 pps, PACKETS following | 8.3 % of the hart (helper 0.7 %); worst poll 15 ms and worst frame 28 ms in the minute holding START. Before the repaint fix in `f98f089b`: 18.7 % and 44-64 ms | VERIFIED |
| Capabilities, nice | `dropped bnd=empty`, nice 5 | VERIFIED |
| Live capture on eth0, landscape, physical touch and drag | not tested (no carrier; driven by IPC; rotation not changed) | — |

### 9.5 Unit B, M7 to M9 (2026-11-16)

Unit B (Doors 0.3.6 base image, portrait, Neon, text size Large), eth0 cabled at 100 Mb/s on the owner's LAN. Built from `ef4e055d` against the rm69a10 SDK sysroot and Unit B's libpcap, and **installed** (shell and helper together, protocol 3) with a rollback kit, `/root/packetshark-m79-ef4e055d/RESTORE.sh`, which puts back the shell and helper that were there. The checks ran from a non-persistent test-hooks shell in `/tmp` driven by `shell.tap` and screenshots, first on the synthetic source, then on eth0; the test shell was removed afterwards and the installed shell opens PacketShark. Traffic for the eth0 run was made on the unit itself: pings, three lookups of names under `.invalid`, a connection to a closed port on the gateway and one to a documentation address (192.0.2.1). No capture left the unit; both saved files were deleted through the app. The record is outside the repository (`K230-artifacts/packetshark-m7-m9/`).

| Check | Result | Class |
| --- | --- | --- |
| Synthetic, 2,000 pps: a tap on TCP RST lists the resets, each row with `!` | 88 of 49,500, as on the host | VERIFIED |
| A retransmission in INSPECT | `! RETRANSMISSION` beside the class; under TCP, open, `! RETRANSMISSION OF #76653 · 28.0 MS EARLIER` | VERIFIED |
| Rail marks, the Findings row of the filter sheet | drawn; as on the host | VERIFIED |
| eth0: DNS failures | 6 (three NXDOMAIN lookups, A and AAAA) | VERIFIED |
| eth0: a reset | 1, the gateway's RST to the closed port | VERIFIED |
| eth0: an unanswered SYN | marked 3 s later on the first SYN to 192.0.2.1: `! SYN NOT ANSWERED WITHIN 3 S`; its four repeats listed as retransmissions | VERIFIED |
| eth0: an unreachable | none arrived (the gateway answered a UDP probe with nothing) | not verified |
| SAVE, synthetic, buffer full | sheet with the SSH warning; 65,536 packets, 5.8 MB, in 1.4 s; folder `drwx------`, file `-rw-------`; the unit's tcpdump reads 65,536 frames, `pos-capture decode` the same | VERIFIED |
| SAVE by a helper without capabilities (ADR-016 rule 17 with rule 9) | `CapPrm`, `CapEff`, `CapBnd` 0 and `NoNewPrivs: 1` while it wrote to `/root/Captures` | VERIFIED |
| SAVE, eth0 | 409 packets, 22.8 kB; tcpdump reads 409, the reset among them | VERIFIED |
| After SAVE | bar shows SAVED; DISCARD says the file stays; setup counts `1 · 5.8 MB` | VERIFIED |
| Saved captures | listed with size and `JUST NOW`; KEEP keeps the file, DELETE removes it and the row | VERIFIED |
| Logs | `capture: saving`, `capture: saved n packets in a file of n B`; no address, name or file name in either log | VERIFIED |
| Interface flags, capture sockets | `0x1003` throughout; no helper and no capture socket left after home | VERIFIED |
| Wide shape (`--rotation landscape` for the run) | the top row at the panel's top edge clear of its corners; LIVE in two columns; one-line rows with the inspector beside them; a tap on a row fills the inspector | VERIFIED |
| Wide shape at Large | SESSION goes two by two and SIGNALS is below the fold until LIVE is scrolled; the top row's session line shortens to `SYNTH0 · 00:07` | VERIFIED (a limit, §10) |
| Cost, 2,000 pps | PACKETS following, portrait: shell 10.5 % of the hart, helper 1.2 % (M5-M6 measured 8.3 % and 0.7 %; the difference was not broken down); wide, list held with the inspector: 6.7 % and 1.1 %. Shell RSS 16 MB, 15 descriptors with a helper, 14 without | VERIFIED |
| Keys | not tested: no keyboard on the unit | — |
| SAVE refused for lack of space, a save cut short by leaving, physical touch | not tested on the unit (host-tested) | — |

### 9.3 Unit A, M4

Doors 0.4.0 (`21baeef0`) on Unit A, landscape, Neon theme, eth0 up at 100 Mb/s on the owner's LAN. The kit was built from `135d8dc4`: the shell with the simulator's test hooks, `pos-capture` with libpcap, both against the v0.4.0 SDK sysroot. It ran from `/tmp`, as in §9.2, with `POCKETOS_LOG_LEVEL=debug`. Synthetic traffic is generated inside the helper (`POCKETOS_CAPTURE_SOURCE=synth:N`), so nothing was transmitted. Afterwards the installed system was restored and checked byte for byte. The full record is outside the repository (`K230-artifacts/packetshark-m4/REPORT.md`).

| Check | Result | Class |
| --- | --- | --- |
| Graph, readout, protocols on eth0, 2 min | drawn; panel titles in the border as on the host; at about 8 pkt/s the columns sit below the landscape fold (§10) | VERIFIED |
| Interface flags, eth0 run | `0x1003` throughout; the capture socket was gone after LEAVE (3, as before) | VERIFIED |
| CPU, eth0 (quiet LAN), LIVE showing | shell 1.4 % of one hart, helper 0.05 % | VERIFIED |
| CPU, `synth:2000` (2,003 pps measured) | shell 1.5 %, helper 0.55 % | VERIFIED |
| CPU, `synth:8000` (8,020 pps measured) | shell 1.6 %, helper 0.9 %; 0 drops, 0 shed | VERIFIED |
| Worst poll and frame per minute | eth0: 5.4 ms and 10.0 ms in the minute holding the app's opening and START, then 0.6 ms and 4.7 ms. `synth:2000`: 3.0 ms and 7.4 ms. `synth:8000`: 3.3 ms and 7.9 ms. The synthetic minutes include START | VERIFIED |
| RSS | shell 15.5 MB; helper 5.9 MB (eth0), 20.7 MB (2,000 pps), 23.2 MB (8,000 pps, rings filling) | VERIFIED |
| Three captures, each ended with STOP and LEAVE | no helper left; 3 packet sockets | VERIFIED |
| Logs | no address in the helper's log; no error in the shell's | VERIFIED |
| Column tap on the device | not driven (`shell.tap` presses by text, not by position); host-tested | — |

How the cost is measured: the sysroot's LVGL is built without the performance monitor (`LV_USE_PERF_MONITOR` 0, and the toolchain is not changed for it), so the app times its own poll (reading the helper's lines and painting) and a frame from the display's `LV_EVENT_REFR_START` to `LV_EVENT_REFR_READY`, keeps the worst of each and writes them once a minute at `POCKETOS_LOG_LEVEL=debug` (`packetshark: worst poll … us, worst frame … us in the last minute`). Nothing is logged at the default level.

### 9.7 Unit B, M10 Wi-Fi (2026-11-18)

Unit B (Doors 0.3.6 base image with master `851b549a`'s shell and `pos-capture` `50e424f4`, landscape), wlan0 associated to the owner's 2.4 GHz network (WPA2, 72 Mb/s, -53 to -58 dBm), eth0 cabled at 100 Mb/s on the same subnet. Only the shell changed: built from this branch against the rm69a10 SDK sysroot and **installed** with a rollback kit, `/root/packetshark-m10-wifi-9e82bd6c/RESTORE.sh`, which puts back master `851b549a`'s shell (exercised once, then installed again); `pos-capture` is the installed one, unchanged (protocol 3). The checks ran from a non-persistent test-hooks shell in `/tmp` driven by `shell.tap` and screenshots. Traffic was made on the unit itself over wlan0: pings to the gateway, DNS lookups from a socket bound to wlan0's address (one name under `.invalid`), an HTTP request, a connection to a closed port on the gateway, three UDP datagrams to an unused port, a 45 s download. One capture was saved, read back with the unit's tcpdump and deleted; no capture left the unit. The record is outside the repository (`K230-artifacts/packetshark-m10-wifi/`).

| Check | Result | Class |
| --- | --- | --- |
| Driver and capture backend | `rtl8189fs` v5.7.9 on SDIO; libpcap 1.10.5 opens wlan0 as `EN10MB`; the existing helper captures it unchanged | VERIFIED |
| Monitor mode | not among the driver's nl80211 interface types; no `CONFIG_WIFI_MONITOR` in its build (§2a) | VERIFIED (not possible) |
| Setup (final build `9e82bd6c`; the checks below it ran on `5d70102e`, which differs only in the not-connected wording) | eth0 `LINK UP` chosen by default; wlan0 `CONNECTED`, `WI-FI · <network> · <address>`; wlan1 (the driver's concurrent-mode twin) `DOWN`; a tap chooses wlan0 | VERIFIED |
| LIVE on wlan0 | counters, graph, protocol shares (TCP, UDP, DNS, DHCP, ARP, ICMP, IPv6, other), session figures; status line `WLAN0` | VERIFIED |
| ICMP | 5 echo requests out and 5 replies in, directions right; INSPECT: Frame, Ethernet II (wlan0's MAC), IPv4 | VERIFIED |
| DNS | three queries and their answers on wlan0; the NXDOMAIN answer marked `!` and `! DNS FAILURE` in INSPECT | VERIFIED |
| TCP | the HTTP exchange (16 segments, handshake to FIN) and the gateway's RST, marked `!` | VERIFIED |
| UDP | the three datagrams to the unused port (read back from the saved file) | VERIFIED |
| Display filter | ICMP 10 of 346, DNS, TCP 18 of 421, UDP 170 of 432, ALL | VERIFIED |
| Capture filter `DNS AND DHCP` on wlan0 | 15 packets, DNS, mDNS and DHCPv6 only; the pings sent meanwhile not captured | VERIFIED |
| SAVE on wlan0 | 590 packets, 61.8 kB, 0700/0600; tcpdump reads 590 and finds each flow above; the file deleted afterwards | VERIFIED |
| START, STOP, NEW CAPTURE, four captures in a row | one helper each, none left after; wlan0 stays chosen across NEW CAPTURE | VERIFIED |
| Switching to eth0 | eth0 chosen by a tap, captured: 74 packets, ICMP both ways, status line `ETH0` | VERIFIED |
| Association dropped while capturing (`wpa_cli disconnect`) | the capture ended within a second (the helper checks the carrier once a second), `link: carrier lost`, LINK LOST on screen; setup moved the choice to eth0 and showed wlan0 not connected; after `wpa_cli reconnect` (5 s) wlan0 was CONNECTED and chosen again | VERIFIED |
| Load, 45 s download on wlan0 | about 1,100 packets/s (10 Mbit/s), 57,101 packets, 0 dropped; shell 3.4 % of the hart, helper 0.2 %; helper RSS 10 MB, shell 16 MB | VERIFIED |
| Privilege and flags (ADR-016) | helper capabilities 0, `NoNewPrivs: 1`, nice 5; wlan0 flags `0x1003` before, during and after; the capture socket gone after each capture | VERIFIED |
| Other services | sysd, netd, radiod, meshcored, wpa_supplicant unaffected (same PIDs) | VERIFIED |
| Portrait shape, keys, physical touch | not tested on the unit (portrait host-tested) | — |
| Wi-Fi at line rate, roaming between access points while capturing | not tested | — |

On this unit the PC's SSH session runs over eth0: the unit answers ARP for both addresses on both interfaces (`arp_ignore` 0), so the LAN reaches wlan0's address through eth0's MAC, and the resolver's queries leave on wlan0 with eth0's address and are answered on eth0. Hence the DNS check used a socket bound to wlan0.

### 9.8 Unit B, M11.1 (2026-11-18)

Unit B (Doors 0.3.6 base image with M10's shell `9e82bd6c` and `pos-capture` `50e424f4` installed, landscape, Neon, text size Large), eth0 at 100 Mb/s and wlan0 associated, both on the owner's LAN. **Nothing was installed:** the shell (with the simulator's test hooks) and the helper, both built from `54732f93` against the rm69a10 SDK sysroot and Unit B's libpcap, ran from `/tmp`, driven by `shell.tap` and screenshots; the installed shell was stopped for the run and started again, and both installed binaries were checked unchanged afterwards. No firmware was flashed and Unit A was not touched. Traffic was made on the unit itself: DNS queries from a socket bound to the interface (to the LAN's resolver: a good name, a slow one, two names under `.invalid`; to 192.0.2.53, where nothing answers), the system resolver, HTTP to the gateway, its closed port 81, and port 81 of 192.0.2.1. One capture was saved, replayed through the same helper to read every line, and deleted. The record is outside the repository (`K230-artifacts/packetshark-m11/`).

| Check | Result | Class |
| --- | --- | --- |
| Helper on the unit | protocol 4, build `54732f93`, backend pcap; capabilities dropped (`bnd=empty`), nice 5 | VERIFIED |
| Synthetic, 2,000 pps: SIGNALS, both sheets, LIST to refused connections | six cells; `DNS ! CHECK` and `TCP ! CHECK` under TRAFFIC; sheets with every line and explanation | VERIFIED |
| eth0, DNS | 7 queries, 5 answered (18 ms average, 85 ms slowest), 2 NXDOMAIN called "a confirmed answer, not a network fault", 2 unanswered marked NO DNS REPLY after 5 s and called "not proof of a DNS failure" (the query to 192.0.2.53, and one to the resolver that tcpdump confirms had no answer) | VERIFIED |
| eth0, TCP | 3 of 5 connections opened, 2.5 ms average; the gateway's RST to port 81 `CONNECTION REFUSED · THE ANSWER TO SYN #172, 0.9 MS AFTER IT … NOT A NETWORK FAULT`; the SYN to 192.0.2.1 unanswered at 3 s, its four repeats `HANDSHAKE STEPS SENT AGAIN`; an upstream RST for it 36 s later, also a refusal, the delay stated; handshakes timed (`CONNECTED 5.8 MS AFTER SYN #160`) | VERIFIED |
| Replay of the saved eth0 capture | every line as live, read from the helper's `detail` lines; the two unanswered queries `NO ANSWER IN THIS CAPTURE · NOT JUDGED` because the file ends within their 5 s: an incomplete capture is not called unanswered | VERIFIED |
| wlan0 | the resolver's A and AAAA queries left on wlan0 and were answered on eth0 (this unit's ARP flux, §9.7): 2 unanswered on wlan0, explained as "the answer may have come in on another interface", while the lookup succeeded; HTTP to the gateway opened in 13 ms, port 81 refused, one retransmission seen | VERIFIED |
| Cost | 2,000 pps synthetic: shell 4.0 % of the hart, helper 0.9 %, helper RSS 6.3 MB, shell 16 MB, 15 descriptors; eth0 (quiet): 4.4 % and 0.1 %; wlan0: 3.8 % and 0.1 % | VERIFIED |
| Cleanup | after each capture and at the end: no helper left, 3 packet sockets as before, eth0 and wlan0 flags `0x1003` throughout, no address in the helper's log, sysd, netd, radiod, meshcored and wpa_supplicant running | VERIFIED |
| A controlled data retransmission | not tested: the image has neither `tc` nor `iptables` to drop a segment; SYN repeats and one natural retransmission were seen, data retransmission kinds are host-tested | — |
| Portrait on the unit, keys, physical touch, the wording fix of `ff3fefa1` | not tested on the unit (host-tested; `ff3fefa1` changes only the sheet's words for counts of one and small samples, seen wrong on this run) | — |

### 9.9 Unit B, M12.1 (2026-11-24)

Unit B (Doors 0.3.6 base image with master `14ae78ab`'s shell and `pos-capture` `90fd6f7d` installed, landscape, Neon, text size Large), eth0 at 100 Mb/s and wlan0 associated, both on the owner's LAN. **Nothing was installed and no firmware was flashed:** the shell (with the simulator's test hooks) and the helper, built from `4234cb78` against the rm69a10 SDK sysroot and Unit B's libpcap, ran from `/tmp`, driven by `shell.tap` and screenshots; the installed shell was stopped for the run and started again, both installed binaries were checked unchanged afterwards and the kit was removed. Unit A was not touched. PacketShark sent nothing; the traffic it observed was the LAN's own broadcasts and what the unit itself made with its ordinary tools: `arping` and `ping` to the gateway, `ping` to an address checked to be unused, and one DHCP exchange by `udhcpc` with a script that changes nothing. Screenshots and addresses stay outside the repository (`K230-artifacts/packetshark-m12-1/`).

| Check | Result | Class |
| --- | --- | --- |
| Helper on the unit | protocol 5, backend pcap; capabilities 0, `NoNewPrivs: 1`, nice 5 | VERIFIED |
| Synthetic, 2,000 pps: LIVE's NETWORK line, the overview, a finding's sheet, its packet in INSPECT, the DHCP and ARP sheets, HOLD, STOP | as on the host, at text size Large in the wide shape; `! CHECK` with the findings the synthetic source carries | VERIFIED |
| eth0, DHCP | this device's DISCOVER, OFFER, REQUEST and ACK paired as one exchange, `1 OF 1 ACKNOWLEDGED`; one server with its MAC, router, DNS, mask and 24 h leases; the lease listed with its client; `OK` | VERIFIED |
| eth0, ARP | 9 pairs and 62 requests in 31 s; the three requests for the unused address reported as the note `NO ARP REPLY FOR AN ADDRESS`; an address that did answer ARP (checked with `ip neigh`) reported nothing | VERIFIED |
| eth0, a healthy LAN | `TO CHECK 0`: 12 devices, no warning in 50 s | VERIFIED |
| wlan0 | the same exchange and requests over Wi-Fi: 23 devices, one server, `1 OF 1 ACKNOWLEDGED`, the note for the unused address, no warning | VERIFIED |
| Cost, 2,000 pps synthetic | LIVE showing: shell 4.6 % of the hart, helper 0.9 %; the overview showing (lists once a second): 3.2 % and 0.9 % (M11.1 measured 4.0 % and 0.9 % on LIVE). Helper RSS 16 to 19 MB as the rings fill, shell 16.4 MB, 15 descriptors | VERIFIED |
| Cost, eth0 with the overview showing | shell 2.5 %, helper 0.1 %; helper RSS 6.0 MB, shell 16.4 MB | VERIFIED |
| Logs | no address in the helper's or the shell's log | VERIFIED |
| Cleanup | no helper left, 3 packet sockets as before, eth0 and wlan0 flags `0x1003` throughout, sysd, netd, radiod, meshcored and wpa_supplicant running, the installed shell and helper unchanged | VERIFIED |
| A second DHCP server, a NAK, a DECLINE, two MACs for one address, a probed address in use, a moved router | not tested on the unit: they need a second server or a second station misbehaving on the owner's LAN, which this run did not make. Host-tested (§9.1) and seen on the unit from the synthetic source | — |
| The UI in both shapes, a second run of the same build from `/tmp` (`--rotation portrait` for the tall shape), synthetic 2,000 pps, text size Large, driven by `shell.tap` | LIVE's NETWORK line opens the overview; the three tabs and the capture bar stay and work; a finding opens its sheet; LIST shows the 14 ARP packets that name the address (`ARP · HOST 192.0.2.77`); OPEN shows the ARP packet with that sender in INSPECT; a device lists its packets (`HOST 192.0.2.10`); the DHCP sheet; BACK and the LIVE tab return to LIVE; a row below the fold is reached by scrolling to it; nothing cut or overlapping in the pictures; no error in the shell's log | VERIFIED |
| Physical touch and finger scrolling, the same build from `/tmp`, landscape, synthetic 2,000 pps | passed, as reported by the owner at the unit (2026-11-24); one capture started, no error in the shell's log. What was tapped is not recorded | VERIFIED (owner) |
| Keys | not tested: the unit has no keyboard | — |

### 9.10 N1.0, MARK and its evidence: host only (2026-11-25)

Build host (x86-64, WSL Ubuntu 22.04, GCC 11.4), the simulator's panel in both shapes, the real helper on the synthetic source and on the replayed fixtures. **No unit was used: nothing here is a device result.** Each line of the owner's brief, how it was checked, and the result.

| Asked for | Checked by | Result |
| --- | --- | --- |
| Fixtures before the analysis: repeated DHCP discovery, a complete local DNS transaction, an invisible third-party reply, an observed event during packet loss, a mark followed by silence | `tests/ppc_evid_fixtures.h`, five scenes of documentation addresses built frame by frame; played by `ppc_evid_test`, written as pcap files by `ppc_evid_mkfixtures`. They were written before `ppc_evid.c`, and committed with it in one commit, so the history does not show the order | PASS |
| A clear, one-tap MARK on LIVE | `packetshark_app_test` n1: MARK a full 56 px target inside the safe area, above the capture bar (tall) or in the top row (wide), at Small, Medium and Large; the key `M` | PASS |
| Immediate acknowledgement, capture controls preserved | n1: one tap opens the mark's evidence, 103 to 115 ms after the finger goes down (the test's tap is 100 ms); still CAPTURING, the counters rise, HOLD, RESUME and STOP work from the page; LIVE's status, TRAFFIC and the capture bar within 2 px of mockup 01 with MARK on the screen | PASS |
| Owner's decision, 2026-11-25: no MARK in the wide top row after STOP or while SAVING; the status line's room restored; marks and their evidence still reachable after STOP, retained packets still open in INSPECT | `packetshark_app_test` part `journey`: master's own check of the wide stopped line (`SYNTH0 · BY YOU`) passes unchanged. Part n1, wide: after STOP no MARK, the line whole and uncut, `M` marks nothing, the count opens the newest mark, the arrows step back, a row opens its packet in the inspector beside the list, LIVE shows the evidence again; the same while SAVING; the tall shape keeps MARK after STOP; the unit turned on a stopped capture: tall offers MARK again at once, wide takes it away again (LIVE is repainted when its shape changes) | PASS (focused reruns only: journey 82 checks, n1 193 checks, lint; the full suite was not repeated for this change) |
| A small, bounded, CPU-only history of DHCP, ARP and eligible DNS | `ppc_evid_test` (ring of 2,048, eight marks, twelve rows a side, routine ARP three); `packetshark_lint.sh` (one allocation of 74,776 bytes, no text, no unbounded loop, no clock, no socket); no model, no KPU: nothing of #186 is linked | PASS |
| Before and after windows, labelled; the observations; the visibility limits | `psk_ev_test` (every word of the page from the helper's committed answers and from built ones), n1 (`page_is_models`: the page shows the words module's text and nothing else; `packetshark_lint.sh`: the page file holds headings only) | PASS |
| Observations linked to their packets in PACKETS and INSPECT | n1: a row opens its packet in INSPECT (the packet's number and protocol are the row's), PACKETS stands at it among its neighbours, Back returns to the page; the three classes listed in PACKETS. `pos_capture_evid_test.sh`: a row's packet opens in the inspector by its number | PASS |
| Expired evidence said explicitly | n1 at 8,000 pps: when the buffer has turned, the row says `! ITS PACKET HAS LEFT THE BUFFER`, has no chevron and takes no tap; its counts and words stay. `psk_ev_test`: gone, and bytes gone | PASS |
| Marks near START, during HOLD, near STOP | `ppc_evid_test` (1.5 s after START, on HOLD, STOP closing the window, after STOP); `pos_capture_evid_test.sh` (the same through the helper, live); n1 (the same on the screen, with what each window says) | PASS |
| Marks during periods without relevant traffic | `ppc_evid_test` (the silence fixture: the window after is whole, watched throughout, empty); `psk_ev_test` (the sentence, and its other form when part of the time was not watched); n1 (the page for such an answer, put into the model as the helper words it) | PASS, with a limit: no live capture was quiet in the app test, since the synthetic source always carries these protocols |
| Session-local | `packetshark_lint.sh` (two files are created, as before: the lock and SAVE's capture; `capture.status` reads the same members); n1 (DISCARD ends the marks); `pos_capture_evid_test.sh` (the log names no address) | PASS |
| HEADERS privacy kept | `packetshark_lint.sh`: an observation is 32 bytes of figures and addresses; no DNS name, payload or stored byte reaches the history | PASS |
| Capture performance kept | `pos-capture bench`: 22 ns a frame with the history beside 20 ns without; n1: no frame dropped or shed at 2,000 and 8,000 pps with eight marks held; the page's poll 0.3 to 0.8 ms against the 4 ms bound; a new mark's page laid out in one poll of 1.6 to 5.9 ms | PASS on the host. **NOT TESTED on a device** |
| Facts apart from interpretation; no missing reply inferred; no score, percentage or automatic diagnosis | The unseen-reply and repeated-DISCOVER fixtures: no OFFER or ACK is counted or made up, each request says its reply is not for this port, and the limits say so in general. `psk_ev_test` and n1 search every text for fifteen verdict words and `%`; `packetshark_lint.sh` does the same on the source | PASS |
| Valid observations kept during packet loss or incomplete visibility | `ppc_evid_test` (500 frames reported lost: every row kept, the loss told with the window); `psk_ev_test` and n1 (`! 312 FRAMES LOST` beside the rows) | PASS |
| Replay consistency | `ppc_evid_test`: every fixture played twice gives the same mark byte for byte, and again with the clock told four times as often; `pos_capture_evid_test.sh`: each replay twice against its committed answer | PASS |
| Portrait, landscape and Large text | n1 in both shapes; the page, MARK and LIVE audited for clipped or overlapping text at Small, Medium and Large; screenshots in §4d | PASS in the simulator. Not seen on the panel |
| No regression in the rest of PacketShark | `make packetshark-test` (the host suites and the lint), `make packetshark-san-test` with a 5 s fuzz (ASan and UBSan), and `packetshark_app_test` whole, once each | PASS (figures in the pull request) |

Not done, and why: no unit was touched (the brief forbids it), so the helper's cost on the K230, the page's layout time there, MARK under a finger on the panel and the readability of the page at arm's length are all open. The line-rate gate is as it was.

### 9.11 N1.0, the review of pull request #188: host only (2026-11-25)

Five findings of a CHANGES REQUIRED review, each with the case that shows it, resolved on the same host as §9.10. "Reviewed" is the code at `624aeded`, the reviewed commit, which these were measured against beside the fix.

| Finding | Resolution | Regression evidence | Result |
| --- | --- | --- | --- |
| P1: the active capture filter and the analyses' start-up were not in the evidence, so a protocol the capture could not see read `NONE SEEN`, `EVERY FRAME SEEN` was unqualified, and a quiet minute was concluded regardless | `ev.begin` carries the filter the source applied (only a live source applies one) and the classes whose analysis could not start; the page says `NOT CAPTURED` or `NOT ANALYZED` with `-` figures, `EVERY CAPTURED FRAME SEEN` under a filter, names what an empty side could see, and draws a quiet conclusion only of what it could see. An observation of a class the capture cannot see is not taken | `ppc_evid_test`: the presets' exclusions read from their expressions (DNS AND DHCP keeps ARP out; IP AND ARP keeps it); `ppc_proto_test`: the fields both ways, damaged ones refused; `psk_ev_test`: ARP kept out by DNS AND DHCP, the IP AND ARP preset, DNS analysis failed, DHCP and ARP analysis failed, nothing visible at all; `pos_capture_evid_test.sh` with `tests/pos-capture-testhooks`: the real helper without the DNS table, the network's tables or both reports 4, 18 or 1c and observes nothing of those classes, and the shipped helper ignores the switch; a synthetic source asked for DNS AND DHCP reports `all` and counts ARP; `packetshark_app_test` n1: the page in both shapes at three text sizes | PASS |
| P1: count-only bursts shorter than the 250 ms tick left no trace | the helper tells the history at both edges of shedding, and every frame only counted marks its own second (`ppc_evid_bypass`) | `ppc_evid_test`: 80 ms counted between two ticks, told as frames or as edges, is a second counted only; the tick alone would not see it; a late frame reaches the window before. `pos_capture_evid_test.sh`: 20,000 frames due at once (`burst=20000,1500`) make the real helper shed and recover with no 250 ms line in between, and the window before says a second counted only. The reviewed helper, given only the `burst=` option, sheds the same and reports 0 such seconds | PASS |
| P2: frames lost in the mark's second were counted in both windows | the counters are read at the MARK; the mark keeps what its second had then; the window after counts from it. Unreadable at the mark: what is reported within a second is told once, apart, as of uncertain timing | `ppc_evid_test`: losses read before, at and after a mark within one second: 150 before and 110 after for 260 lost; unreadable at the mark: 150, 80 told apart, 30; a mark on a second's edge; a mark after STOP. The reviewed history counts the same sequence as 150 and 230, 380 for 260 lost | PASS |
| P2: an unmatched DNS answer was said to have a question "not seen" | "No matching question is available to calculate response time." | `ppc_evid_test`: the real decoder and DNS tracker, an answer after 20,000 other questions pushed its question out, and one after 30 s: both unmatched, no response time; one after 19 s still timed. `psk_ev_test`: the sentence, and "not seen" in no row | PASS |
| P2: a mark set after STOP took the wall clock of the moment it was set | the history keeps the wall clock of STOP, and a later mark takes it with the elapsed time of STOP | `ppc_evid_test`: a mark five and ten minutes after STOP stands at STOP on both clocks; no clock at STOP gives none. `pos_capture_evid_test.sh`: a mark 3 s after STOP through the real helper | PASS |

Run for these changes: `make packetshark-test`, `make packetshark-n1-test`, `make packetshark-san-test` (ASan and UBSan, the fuzz shortened to 5 s), the n1 and journey parts of `packetshark_app_test` in both shapes. The other suites were not run again. Cost: the evidence path 21 to 23 ns a frame against 21 to 22 ns for the reviewed helper, alternated on one host (noise); the history 74,776 bytes against 74,568. **No device was used.**

### 9.12 N1.0, the follow-up review of pull request #188: host only (2026-11-25)

The follow-up review accepted the shedding, DNS wording and post-STOP timestamp fixes of §9.11 and asked for two more. Resolved on the same host; "previous" is `e8d68c63`, the reviewed head.

| Finding | Resolution | Regression evidence | Result |
| --- | --- | --- | --- |
| P1: the loss counters' availability was not tracked: a window could say `EVERY FRAME SEEN` while they could not be read, a fixed 1,000 ms after the mark stood in for the real readings, and losses reported after a long failure, or never, were placed as if read on time | every reading of the counters (the 250 ms tick, MARK, each answer of evidence, STOP) goes through one function, which tells the history whether it was made (`ppc_evid_counters`). Losses are placed by the good readings around them: inside a window, that window's; across the mark, counted once in neither, with both readings' times (`ev.begin` `<lost> <from> <to>`); across a window's far end, apart (`lost_near`); while no reading succeeds, not known since the last good one (`- <from> -`, `unknown_from`), for good if the capture stops first. `PPC_EV_EDGE_MS` is gone. A window whose losses are not known says `! LOSSES UNKNOWN` (a warning), never `EVERY FRAME SEEN`, and no quiet minute is concluded. 16 spells kept in the history's one allocation; more: `LOSS RECORD INCOMPLETE` | `ppc_evid_test`: failed at the mark and back 3 s or 20 s later (counted at the mark with both readings, unknown until then); repeated failures inside the window before; a spell begun before the window (near its start); one ended after the window after (unknown, then near its end, unknown cleared); an open spell after the mark; STOP while failing, and a mark after STOP in the same spell; never read; a spell that lost nothing; a mark without a reading of its own; more spells than the ring holds. `ppc_proto_test`: the new fields both ways, readings out of order and dashes in the wrong places refused. `psk_ev_test`: every case's words, the limits' times, no cut line at the page's buffers. `pos_capture_evid_test.sh` with `tests/pos-capture-testhooks` (`POS_CAPTURE_TEST_STATS_FAIL=<from>,<to>[,<lost>]`): readings failing from 1 s to 3 s with a mark at 2 s are `-` since 750 ms, then 40 counted between 750 and 3000 ms in neither window; three failures before a mark at 2.5 s put their 25 in the window before; STOP while failing stays `-`, 1.2 s later too, and a mark after STOP is `-`; the shipped helper ignores the switch. `packetshark_app_test` n1: a page whose losses are not known, both shapes, three text sizes | PASS |
| P2: the active capture filter was named only when it kept a protocol out, and a quiet minute did not say it was of what the filter let in | the page names the filter on every paint under the two windows (`CAPTURE FILTER · <name>`, `psk_ev_filter`); a quiet minute under a filter is "the traffic its filter (X) let in was quiet"; a protocol kept out is "kept out by the filter", one whose analysis could not start "not analyzed", in separate sentences | `psk_ev_test`: the filter line with and without a filter; quiet minutes under NOT MY SSH, IP AND ARP, none; ARP kept out and DNS not analyzed at once. `packetshark_app_test` n1: the filter line shown on every injected and replayed page, equal to the words module's. `packetshark_lint.sh`: the page paints the filter every time and never hides it | PASS |

A window's own line says `LOSSES UNKNOWN` without the time: LVGL breaks a caption at a colon (`LV_TXT_BREAK_CHARS`), and the narrow window column split `04:57` over two lines. The time is in the limits. The page's buffers for the limits and a window's line grew to 2,048 and 256 bytes so that every limit at once is never cut.

Run for these changes: `make packetshark-n1-test` (`ppc_evid_test` 97, `ppc_proto_test` 88, `psk_ev_test` 150, `pos_capture_evid_test.sh` 52 with the test-hooks helper, `packetshark_lint.sh` 87), `make packetshark-test` (1,141 ok, no compiler warning), `make packetshark-san-test` (ASan and UBSan, the fuzz shortened to 5 s: 1,053 ok, no sanitizer report), the n1 (225 checks) and journey (82) parts of `packetshark_app_test` in both shapes. The first sanitizer run stamped a recovery reading 2,999 ms where the end-to-end test asked for 3,000: the test had taken the hook's clock (from START) and the capture's (from its first frame) as one. It now checks the readings' order around the mark and allows the clocks' origins 100 ms; three sanitizer runs and the plain build pass. The other suites were not run again. Cost: the evidence path 19 to 21 ns a frame against 21 to 22 ns for the previous helper, alternated five times on one host (noise); the history 75,624 bytes against 74,776, still one allocation at START. **No device was used.**

### 9.13 N1.0, the window closure check of pull request #188: host only (2026-11-25)

The check found that the helper's `read_drops` ticks the history before it tells it the reading, and a tick past the end of the window after closed the window's count of lost frames before the reading that reports the end's losses was told. Reproduced in `ppc_evid_test` on `71760a36`, the helper's order (tick, then reading) and the other:

| Case | `71760a36` | Fixed |
| --- | --- | --- |
| 23 read inside the window; a tick past its end; 7 read at 70.35 s (the window ends at 70.3 s, the reading before was at 70.1 s) | window 23, near its end 0: the 7 omitted | window 23, near its end 7 |
| The same, the reading before the tick | window 30: the 7, possibly from after the end, counted in it | window 23, near its end 7 |
| A reading at the end itself, 5 more | window 23: the 5 omitted | window 28 |
| The reading at closure fails | losses known (unknown 0) | not known since 70.1 s |
| The reading at closure fails, STOP before any succeeds | losses known | not known for good |
| Readings later in the end's own second, after it, and a spell begun after the end | not added (the window was frozen) | not added |

Fix (`ppc_evid.c`): what the window after saw still closes with the clock; its count of lost frames is final only once a good reading at or past its end has been told, or at STOP (`loss_done`). A reading past the end closes the count before it is booked, and what it reports goes near the window's end. The limits sentence for that case now names the two readings ("between the last good reading of the counters inside the window after the mark and the first after its end"). `read_drops` is unchanged: the closure no longer depends on the order of the tick and the reading.

Regression evidence: `ppc_evid_test`, 16 new checks (113 in all): the reading after a tick past the end, the tick and the reading at one time in both orders, a reading at the end itself and the ones after it, the reading at closure failing (unknown since the last good reading, still so while failing, near its end on recovery and nothing added after), a tick past the end before the failing reading, STOP while failing, STOP inside the window. `packetshark_lint.sh` (88): the count is final only after a reading at or past the end or STOP, and a reading past it closes the count before it is booked; the rule fails on `71760a36`. `psk_ev_test` 150 (the generalised sentence). Run: `make packetshark-n1-test`, and `ppc_evid_test` and `psk_ev_test` built with ASan and UBSan. The app test and the other suites were not run again: the page code did not change. The history's size is unchanged (the new byte fills padding). **No device was used.**

### 9.14 N1.0, the bounded-history check of pull request #188: host only (2026-11-25)

At `5d1afb8c` the window after's count of lost frames, until a reading at or past its end settled it, was summed again at every tick from the history's ring of the last 64 seconds. A spell of failed readings that began at the end outlasted the ring, which then no longer held the seconds the known losses were read in. Reproduced by extending §9.13's fixture (23 known, the reading at closure failing, readings failing every 250 ms after it): recovered at 140 s, the window said **0** lost, 17 near its end; STOP at 140 s in the same failure, **0** lost, not known.

Fix (`ppc_evid.c`): the window after's count is kept as each reading inside it is told and each spell inside it closes, never summed again from the ring; nothing else changes. The boundary still settles once: a reading at the end is the window's, the first past it is near its end, a spell ended by the reading at the end is the window's, in either order of tick and reading. No memory is added.

Regression evidence: `ppc_evid_test`, 9 new checks (122 in all): failing for 70 s past the end, the 23 kept at every tick; recovered at 140 s, 23 and 17 near its end, nothing added afterwards; STOP at 140 s in the same failure, 23 and not known for good; a reading at the end before its tick, and a spell ended by the reading at the end in both orders, each counted once. Every earlier check passes unchanged. `packetshark_lint.sh` (89): `after_refresh` takes nothing from the ring; the rule fails on `5d1afb8c`. Run: `make packetshark-n1-test`, `ppc_evid_test` built with ASan and UBSan. **No device was used.**

### 9.15 H6, the wide back slab's target (2026-11-26)

The physical finger test on Unit A (2026-11-26) found the wide shape's back slab hard to hit: 72 × 56 px at x 50, against the display's top edge and beside the 50 px rounded corner that landscape has at the top (DS §21.1). The owner used the BOOT key instead (finding H6). Same host as §9.10; "master" is `ff95ab99`.

**First version, `5920f5a4`, on Unit A.** The slab's own click area reached 8 px around it, and the top row kept an 8 px strip under its controls that the pages gave up from their top padding (LIVE's 8 to 0). The owner's fingers on Unit A, landscape, Large: Back on the first tap from setup, from LIVE with a capture (it asked; STAY and LEAVE both right), from PACKETS with INSPECT open and from a mark's evidence; the LIVE tab beside it and the eth0 row under it did not go back; PACKETS, INSPECT and the evidence page as on `aac2218c`. But **LIVE's panel titles lost their upper half** (TRAFFIC · LAST 60 S, PROTOCOLS · SESSION, and on setup INTERFACE and PRIVACY): a title sits on its panel's top line and reaches up into the page's padding, and with none left the page's edge cut it. The host checks had not seen it: no label was cut by its own box, only by a box around it. `aac2218c` was put back on Unit A (report: `C:\K230-artifacts\packetshark-n1-mark\h6-5920f5a4\REPORT.md`).

**This version.** The pages and the top row's height are master's again. The slab lies in an invisible, untappable holder of the app's frame, 88 × 64 px, over the pages and under the sheets, and its extended click area fills the holder (LVGL finds a tapped object inside its parent's area only, so in the 56 px row its click area could not reach lower); a spacer keeps its place in the row. Nothing new is drawn, so the titles that reach into the page's padding show as before, and a finger anywhere on the target presses the slab itself. An intermediate design, a tappable transparent object over the slab, failed the layout audit (DS §46.6): a control lying over part of a panel's title. The holder is not a control and the slab's own box does not reach the title, so the audit passes. Host only:

| Asked for | Checked by | Result |
| --- | --- | --- |
| The LIVE and setup titles whole in the wide shape at Small, Medium and Large | part `back` (`PACKETSHARK_ONLY=back`, also in the whole test), new: no label's ink cut by a box around it (LVGL draws a child inside its parent's area, or its extended draw area where the parent lets children out, at every level; the ink from the top of the tallest letter, as `lv_draw_label` places it; a scrollable box's foot is where its content scrolls on). Setup and LIVE capturing, and PACKETS with INSPECT, the network overview and a mark's evidence, at every text size, on the reference panel and on Unit A's landscape; setup in the tall shape | PASS. On `5920f5a4`'s code it fails exactly LIVE's and setup's titles (their ink from y 58 or 59, the page's edge at 64); on master's it passes, with no other label cut anywhere |
| A target of at least `POCKETUI_TOUCH_MIN` (64) each way, reaching away from the corner | part `back`: where a finger finds Back (the slab's click area inside every box around it up to the frame, on the display), on the reference panel (30 px corners, rotation 90) and on Unit A's landscape (rotation 270, 50 px top corners as `shell_display.c` resolves them), at every text size. Unit A: the slab x 50 to 121, y 0 to 55; the target x 42 to 129, y 0 to 63, 88 × 64 px, the whole slab in it, a 64 px square from the slab's own left edge clear of the corner; short of LIVE (x 130) and above LIVE's content (y 64) | PASS |
| Real taps | part `back`, through the test's LVGL pointer: the middle and the target's edges are Back; under it, past it toward LIVE, past its side and on LIVE are not; a finger on its far corner presses the slab and lets it go. With a capture running, the far corner is Back from PACKETS (to LIVE), from a mark's evidence (to LIVE) and on LIVE (it asks before leaving) | PASS |
| The pages and the tall shape unchanged | part `back`: LIVE, PACKETS, INSPECT, the network overview and a mark's evidence start 8, 12, 14, 8 and 8 px under the row's controls; tall, a 56 px row, no slab and no target, the pages' padding 14, 12 and 14. The wide and tall screenshots of the whole test, master's against this version's: the static wide screens (setup, no link, the FULL and LEAVE sheets) identical pixel for pixel, and the top 81 rows of the live ones (the slab, the tabs, the panel titles; LIVE capturing, on HOLD and stopped, at Large, PACKETS, INSPECT, a mark's evidence) too; below that only the live figures differ, as between any two runs | PASS |
| The check pins the fix | part `back` with the same test built against master's app code: the target's size and the three taps with a capture running fail (10 of 30, one the STAY tap on a sheet that never opened), everything else passes; against `5920f5a4`'s: the four title checks fail (4 of 28) | as intended |
| The existing PacketShark checks | the whole `packetshark_app_test`, run alone: 819 checks, none failed, against master's 791 (the 28 of part `back` added), both shapes, every text size, the layout audit (DS §46.6) everywhere; parts `journey` (82, as on master, master's wide stopped line unchanged) and `n1` (225), both shapes; `packetshark_lint.sh`; `packetshark_shell_test.sh`'s real shell opening PacketShark in both orientations; no compiler or LVGL warning | PASS |

One check is a timing bound this host sits at: portrait PACKETS at 8,000 pps, worst poll under 4 ms. Portrait does not change in either version, and master's own whole test measured 3,975 µs for it once and failed it once at 4,177 µs; the first version's once at 4,039 µs; this version's run passed at 3,945 µs.

**No device was used for this version.** Not tested: Unit A again, which has to show the titles whole and the target still hit (the owner will check). Within 8 px under the slab a tap or drag is Back even where a scrolled page shows something there. The target cannot reach lower without lying over what LIVE shows.

### 9.16 N1.0 on Unit A (2026-11-25 and 2026-11-26)

Unit A (Doors 0.4.0 base image) with the shell and `pos-capture` of `aac2218c` installed together, eth0 at 100 Mb/s and wlan0 associated on the owner's LAN, landscape and portrait, text size Large. On 2026-11-25 the screen was driven through the shell's own input paths: keys by `shell.key`, and taps injected as root into the touchscreen's input device, as the owner chose. On 2026-11-26 the owner operated the unit with their own fingers. Controlled traffic came from the unit (DNS lookups, ARP, a one-shot DHCP exchange whose lease was never applied) and, on Ethernet, DNS queries from a PC. The record, with screenshots, is in pull request #188's description.

| Check | Result |
| --- | --- |
| Wi-Fi and Ethernet capture | PASS |
| MARK and its windows: the counts equal the controlled traffic (DHCP 1/1/1/1; DNS QUERY 8, ANSWER 6, FAILURE 2 on each side); the window before cut at START; the window after filling, then 60 s; `EVERY FRAME SEEN` | PASS |
| A row to PACKETS and INSPECT, and back | PASS |
| HOLD, a mark on HOLD, RESUME; several marks and their arrows; STOP; SAVE; NEW CAPTURE | PASS |
| The four capture filters on a live source, the page naming each (`ARP NOT CAPTURED` under DNS AND DHCP) | PASS |
| The 15-minute stop limit, reached on HOLD: both marks and their evidence kept | PASS |
| Portrait and landscape at Large | PASS |
| 10 minutes on eth0 with five marks: 10,194 packets, no drop, nothing shed; the first mark's windows both 60 s and `EVERY FRAME SEEN` | PASS |
| The owner's fingers (2026-11-26): every function above | PASS, with finding H6 (§9.15) |

Measured on Unit A: the whole system at 4 to 8 % CPU while capturing on eth0 at a mean of 17 packets a second (4 to 5 % idle); at about 206 packets a second the shell at 2 to 8 % of one core (8 % while PACKETS follows) and the helper at 0.17 to 0.3 %; the shell's RSS 16.6 MB throughout and the helper's 6.0 to 9.6 MB as its buffer filled; free CMA unchanged during every capture; no kernel or interface drop in any run; a shell request answered in 10 to 30 ms while capturing, and in 79 ms right after MARK.

Findings, none blocking: at Large an address, a MAC or a decimal number can break across lines at a dot or a colon; a DNS query addressed to this device reads "may never pass this port", which held on Unit A (its answers leave by its other interface) but not on a unit with one interface. Not validated: line rate; pull request #191's back target on the device; the unit's own DNS on Ethernet (its route to the resolver was Wi-Fi); promiscuous mode (not offered).

### 9.17 N1.2, the bench and WHEN: host only (2026-11-28)

Recorded in [neural/N1.2.md](packetshark/neural/N1.2.md):

- the controlled bench of the frozen engine on real protocol exchanges, 63 sessions, with its results and limits;
- the findings E1 and E2;
- replay parity between the helper and the bench replay;
- the engine's cost in the helper;
- protocol 7's bounds;
- the WHEN panel in both shapes at three text sizes.

No unit was touched.

### 9.18 R1.0 and R1.1, the session record and summary: host only (2026-12-01)

On the build host (WSL Ubuntu 22.04, GCC 11.4): `make packetshark-test` and `make packetshark-san-test` pass with three new suites, `tests/ppc_report_test.c` (the writer: JSON validity by an independent strict parser, determinism, references, privacy, bounds with every table full: 126 KB Ethernet, 133 KB AIR, of 192 KiB), `tests/psk_summary_test.c` (the summary's lines, the `record` line in the model) and `tests/pos_capture_record_test.sh` (28 checks through `pos-capture`: both files 0600, every reference against the saved file, expiry, AIR HEADERS and FULL with the record's pseudonyms found in the file, an empty capture, `quit` and `kill -9` mid-save, a record that cannot be written). `packetshark_app_test` checks the panel after STOP in the tall shape and for AIR, the save sheet, two files after SAVE and DELETE removing both. Nothing was run on Unit A or Unit B; the plan is [packetshark/SESSION_RECORD.md](packetshark/SESSION_RECORD.md) §6.

### 9.19 R1.0 and R1.1 on Unit B (2026-12-01)

The R1 shell and `pos-capture` were installed over the AIR W1 kit, with a rollback that was exercised once. Managed Wi-Fi, AIR HEADERS and AIR FULL captures were each marked, stopped, summarised and saved. Each record was checked against its `.pcap`: frame count, size, every reference, and the frames the findings name. HEADERS records hold no network name, and their pseudonyms are the file's. The FULL record names networks as its file does. No record holds a real station address or a queried DNS name. The helper stayed confined (uid 65532, `Seccomp: 2`, no audit kill). SAVE was refused with 2 MiB free, leaving nothing behind. DELETE removed each capture with its record. One cosmetic finding at text size Large (caption column, `.JSON` break) was fixed in `24e0e5f5` and re-shot in both shapes. **Ethernet was not run: eth0 had no carrier, and the owner chose to skip it (2026-12-01).** The details are in [packetshark/SESSION_RECORD.md](packetshark/SESSION_RECORD.md) §6.1.

### 9.20 R3, trust wording and SAVE durability: host only (2026-12-02)

On the build host (WSL Ubuntu 22.04, GCC 11.4): `make packetshark-test` passes (1,567 checks), `make packetshark-san-test` (ASan, UBSan) passes, `packetshark_app_test` passes (767 checks), and `make packetshark-priv-test` as root passes with the new owner check. The helper and the shell cross-build for the K230 (rm69a10 SDK sysroot; `renameat2@GLIBC_2.28`). New checks:

- the record's loss scope for Ethernet, managed Wi-Fi, promiscuous, AIR and a replay, and no record saying "every";
- no summary line claiming every frame;
- a failed sync of the capture, of the record and of the folder, and a disk filling mid-capture (test-build switches);
- the abandoned-part sweep: what it removes and what it keeps (a recent part, a link and its target, a file with a second name, a folder, other names, captures and records, a part dated in the future);
- a helper killed mid-save, its part kept while recent and removed once abandoned;
- a crash between the two renames;
- as root, owners: the capture identity's and root's parts removed, another user's kept;
- lint: the save path's syncs and publication, the switches in the test build alone, the sweep through the folder's descriptor.

Nothing was run on Unit A or Unit B.

### 9.21 R3 on Unit B: H-PERSIST (2026-12-02)

R3 (`58d764ab`) was installed on Unit B over R1 with the owner's approval: doors-shell `d53ccc0f`, `pos-capture` `676767ac`. The rollback, `/root/r3/kit-58d764ab/RESTORE.sh`, puts back R1's pair. The test is H-PERSIST of the R2 gate (`docs/hardware/PACKETSHARK_R2_GATE.md`, pull request #203). `pos-capture` ran as the shell runs it: as root, into `/root/Captures`, on its synthetic source. Nothing was captured from a network. Each record was checked against its capture on the unit with `tests/pos_capture_record_test.sh`'s reader and tcpdump.

| Check | Result |
| --- | --- |
| SAVE after a loaded capture: 8,000 packets a second, FULL, 12 s, both rings full and turning, one mark | **PASS.** 44,334 packets, 16.9 MB, saved in 1.63 s; record 21 KB, schema 2. Packet count and size match, 76 references with 0 bad, 30,464 expired. tcpdump reads 44,334 frames. Both files 0600, owned by the capture identity, in a 0700 folder |
| `kill -9` mid-save (FULL) | **PASS.** One 3.7 MB part left (0600, the identity's), and no visible file. The next START kept it, because it was recent ("left 1 part file(s) that are recent or not ours"). Dated 11 minutes back, the following START removed it ("removed 1 abandoned part file(s)") and left the saved pair alone. The log names no file |
| Power cut during repeated SAVEs | **PASS, 5 of 5.** A stopped FULL capture with full rings was saved again and again, one save every 1.5-2.5 s, the newest two pairs kept. The owner removed power by hand for about 5 s. After each boot: three pairs, all whole: counts, sizes and references matched, and tcpdump read every frame without an error. No record lacked its capture, and no part file was left. The third pair each time was the save published just before the cut (made durable by the folder sync). ext4 replayed its journal on both partitions, with no error |
| An extra cut while idle (the first loop had ended) | Not counted. The two pairs on disk survived intact |

**What it does not show.** No cut left a part file. A part created in the last moments before a cut did not survive the journal replay. So the sweep of a part left by a power cut was not seen on the unit; the sweep was shown on parts left by `kill -9`. The SAVE timing (1.63 s for 16.9 MB) is for this unit's SD card.

**State left.** R3 installed. `/root/Captures` empty. The test files are in `/root/r3`.

### 9.22 R4, findings and navigation: host only (2026-12-02)

On the build host (WSL Ubuntu 22.04, GCC 11.4):

- `make packetshark-test` passes, with `psk_net_test`'s 21 new checks of the findings overview and a device's observations.
- `packetshark_app_test` passes in portrait and landscape, with the new `r4` section and the M12.1, AIR, key and shape checks brought to the three tabs.
- `make packetshark-san-test` passes.

What was checked, design and figures: [packetshark/R4_NAVIGATION.md](packetshark/R4_NAVIGATION.md) §8. Nothing was run on Unit A or Unit B; what needs the hardware is in its §9.

### 9.23 R4 on Unit B: the owner's finger test (2026-12-02)

R4 (`8ed3a0b5`) was installed on Unit B over R3 with the owner's approval: doors-shell `de6dcc1b`, `pos-capture` `3092b195`. The rollback, `/root/r4/kit-8ed3a0b5/RESTORE.sh`, puts back R3's pair. A screenshot after the install showed LIVE, NETWORK and PACKETS in the wide top row at text size Large.

The owner ran the finger test of [packetshark/R4_NAVIGATION.md](packetshark/R4_NAVIGATION.md) §9 and reported **all passed** (2026-12-02):

1. the three tabs' targets, the wide ones included;
2. the wide top row after STOP, with the state's line whole;
3. a finding to its packets and a packet, then Back and Back to NETWORK as it was left, with the list's filter back;
4. the summary's lines as targets;
5. a device's sheet and its packets;
6. AIR's Nearby on the NETWORK tab.

What the owner tapped item by item, the orientations and the text sizes were not recorded beyond that report. NETWORK's CPU cost on the C908 was not measured.

### 9.24 R5, reopening a saved capture: host only (2026-12-02)

On the build host (WSL Ubuntu 22.04, GCC 11.4):

- `make packetshark-test` passes, with two new suites: `ppc_reread_test` (28 checks) and `pos_capture_reopen_test.sh` (39 checks).
- `psk_summary_test` passes, with the reopened capture's lines.
- `make packetshark-priv-test` passes as root, with the reopen owner checks.
- `packetshark_app_test` passes in portrait and landscape, with the new `r5` section.
- `make packetshark-san-test` passes.
- The helper and the shell cross-build for the K230.

Details: [packetshark/REOPEN.md](packetshark/REOPEN.md) §5. Nothing was run on Unit A or Unit B; what the hardware needs is in its §7.

### 9.25 R5 on Unit B (2026-12-02)

R5 was installed on Unit B over R4 with the owner's approval; the rollback is `/root/r5/kit-816b6c48/RESTORE.sh`, and the first kit's RESTORE was exercised. Captures were saved on the unit and reopened:

- Wi-Fi HEADERS and FULL, AIR HEADERS and FULL, and a full 16.9 MB FULL buffer each reopened with their record read (schema 2).
- A capture without a record reopened as `none`, and one with a schema 1 record as `ok 1`.
- Both files were unchanged after every reopen.
- The full capture reopened in 0.24 s with a peak of 23 MB.
- The helper was confined (uid 65532, Seccomp 2, no capabilities, no socket), and no interface was opened.
- The screen showed the FULL warning and the summary from the record.

One defect was found and fixed (`816b6c48`): a large reopen shed packets. Details: [packetshark/REOPEN.md](packetshark/REOPEN.md) §7.1. **The finger test was not run: the owner chose to skip it (2026-12-02).**

### 9.6 Integration into master (2026-11-16)

Pull request #141 merged the four stacked branches (head `27115c45`) onto master `f8939dbb`, which already had the RIFT Activity graph and shell notices (#140), without conflicts. Two test expectations were brought up to date: the SPDX header on three PacketShark test scripts (`tests/license_audit_test.sh`) and PacketShark as the ninth app of the Apps folder (`tests/launcher_folder_shell_test.sh`, `tests/launcher_groups_shell_test.sh`). On the merged tree, built on the host and for the K230 (v0.4.0 SDK sysroot, `pos-capture` with libpcap, the shell in Release), `make packetshark-test`, `packetshark_shell_test.sh`, `packetshark_lint.sh`, `rift_lint.sh`, `home_layout_test`, `shell_ipc_test.sh`, `vision_shell_test.sh`, `license_audit_test.sh` and `build_outputs_test.sh` passed. The RIFT, launcher, DeskBuddy, notices and text-size shell tests failed exactly the checks they fail on master `f8939dbb`, which are unrelated to PacketShark. The merged build was not run on a unit; the unit results above are from the milestone branches.

## 10. Known limits and open items

- **The killed-mid-save host check, made exact (2026-12-15):** `tests/pos_capture_record_test.sh` kills the helper with `kill -9` once its first `saved run` line appears. It used to require that no capture had been published. On a fast or loaded host the save of its 50,000 packets can be done before the kill lands, and the check then failed while the files were a whole, valid pair; FLOW's richer synthetic traffic made that more frequent. On a quiet host it measured 40 of 40 mid-save, with and without PORT. The check now asserts R3's guarantee itself: no record without its capture, and a capture under its final name reads whole (all the packets `saved done` named). Five runs in a row pass, against master and against FLOW's helper.
- **The line-rate gate is not started:** behaviour at line rate (drops, the shell's frame time under load, GRO records) is unmeasured on the hardware and needs an authorised, isolated traffic source. Its plan is H-ETH-1 and H-ETH-2 of `docs/hardware/PACKETSHARK_R2_GATE.md`. `LOST` counts only drops at the packet socket's ring: neither the RTL8152 nor rtw88 reports its own receive losses where libpcap reads them, so since R3 the screens say `NO LOSS COUNTED`, never `EVERY FRAME SEEN`, and the record names where a loss is not counted (R2 report §2, §4f).
- **Owner decisions:** ADR-016 accepted 2026-11-16 subject to its security constraints, which bind every later milestone (in particular: promiscuous mode not offered until its reversion is verified on the hardware; capabilities dropped before a frame is parsed). The libpcap dependency approved 2026-11-16. DS §59 accepted 2026-11-16 after the owner reviewed the mockups; minor adjustments for readability, touch accuracy or LVGL rendering on Unit A are allowed and recorded in DS §59.11.
- M7 to M9 ran on Unit B (§9.5) except the keys (no keyboard there), a real ICMP unreachable, and SAVE's failure paths. The shell and helper must be installed together (protocol 3).
- The unanswered SYN is `NO ANSWER` on LIVE and in INSPECT since M11.1 (it was `NO REPLY` on LIVE).
- The diagnosis (§4b) is heuristic, from one interface: mDNS and LLMNR transactions are not followed; DNS over TCP is followed from a connection's SYN by its messages' lengths and headers alone, and a connection begun before the capture, with a segment missing or out of order, or whose next header lies past the 1,024 bytes HEADERS keeps, is said not to be followed whole; a DNS server that answers from another address than it was asked at is not matched; a gap is one per direction (a second gap before the first is filled is not tracked); out of order and retransmitted are told apart by time alone; a reset long after an unanswered SYN still counts as a refusal (the inspector states the delay); zero-window probes and duplicate ACKs are not judged. The TCP RST cell still counts every reset; which ones are faults is the sheet's to say.
- Two cosmetic faults seen on Unit B after the M11.1 install were fixed afterwards (host-tested): in the tall shape at text size Large, `NO DNS REPLY` read `NO DNS ...` (the six words now wrap together when one does not fit), and the diagnosis sheet's confidence note said `1 queries were let go` (counts of one are singular there too). A later fix makes LIVE's fits again whenever its shape or the text size changes - at the first poll LIVE is seen - not only when the capture has something new to paint, so a quiet capture is not left showing `NO DNS ...`; and "1 packets" in the same note is singular as well.
- M11.1 changes the synthetic source: a DNS transaction and a TCP handshake in every 32 frames (some failed, unanswered, asked twice or refused) replace the unpaired DNS frames.
- An unsaved capture is lost by a helper crash or by leaving the app (D10, accepted; said on screen). A saved capture can be reopened since R5, read-only (ADR-016 amendment 6, accepted 2026-12-02; [packetshark/REOPEN.md](packetshark/REOPEN.md)); it cannot be saved again or exported from the app.
- SAVE writes the buffer as it is: packets whose bytes have left the ring, and pinned packets that left the buffer, are not in the file. Saved files are readable by anyone who can log in as root over the network (ADR-016, accepted risk; said on the save sheet).
- Signals are heuristics (§4a): out-of-order segments read as retransmissions, findings are not judged in HOLD or while shedding.
- The synthetic source now carries about one finding in a hundred frames, so the simulator has every kind to show.
- Promiscuous mode not offered (§5).
- Wi-Fi (§2a, §9.7): the unit's own Wi-Fi is captured in managed mode only; its driver offers no monitor mode. Monitor capture is AIR's, on a USB RTL8822BU adapter only (§2a, [packetshark/WIFI_MONITOR.md](packetshark/WIFI_MONITOR.md)), whose own limits are there. A Wi-Fi capture ends at the first loss of association, roaming included when the driver drops the carrier for it. The `NOT MY SSH` preset excludes SSH to and from the chosen interface's address when the capture starts; a lease that changes the address during a capture is not followed. The interface rows come from sysd and netd every 2 s while setup shows, so a join appears within that time. Unit B's eth0 and wlan0 are on one subnet, so the unit's own traffic can leave on one interface and its answers arrive on the other (§9.7); that is the unit's routing, not something PacketShark changes. Wi-Fi at line rate is unmeasured, like Ethernet.
- The network intelligence (§4c) is evidence from one interface, passive. Its findings are IPv4's; what neighbour discovery, router advertisements and DHCPv6 say is PORT's (§4g), and here they give a device its IPv6 addresses (its link-local one and the other it used last), on the screen only. A device's address comes from ARP and DHCP alone, so a device that only sends IP is listed by its MAC. On a switch port without a mirror, other devices' unicast (DHCP answers without the broadcast flag, ARP replies, renewals) is not seen, so counts of those are low and such requests are not judged. A second DHCP server, an address at two MACs and the router's address at a new MAC are reported as what was seen with what it may mean; telling a failover pair from a rogue device needs the owner's knowledge of the network. DHCP option overload (options in the `sname` and `file` fields) is not read; a relayed answer is attributed to the server identifier, with the relay's MAC. The tables are bounded (256 devices, 256 pairs, 64 exchanges, 8 servers, 32 events): on a large or busy network the oldest are replaced and counted, and an exchange replaced while it waits is counted unjudged, not unanswered. The overview lists at most eight devices and eight findings (R4; the findings list says how many more there are). A device's row lists packets by its IPv4 address: a device known only by its MAC offers no list, and the router's row lists what was addressed to or from the router itself, not what it forwarded (a record keeps an IP packet's addresses, not its MACs). ARP and DHCP packets carry no mark in PACKETS or INSPECT yet: a finding's evidence is reached from its sheet.
- Marks and their evidence (§4d) ran on Unit A on 2026-11-25 and 2026-11-26 (§9.16), at up to about 206 packets a second; their cost at line rate is not measured. The enlarged wide back target (§9.15) has not been re-checked on the device. The helper and the shell must be installed together (protocol 7).
- WHEN (§4e) has not run on a device: the engine's cost on a unit (G1), the live direction by MAC on the unit's interfaces and the panel on the AMOLED are not validated. Verdicts are off; they wait for the return-path check of N1.2 finding E2, a new engine freeze and field evidence (G3/G6).
- A mark's evidence is what one interface saw of DHCP, ARP and DNS over IPv4 (DNS also over IPv6, without its addresses), nothing else: no TCP, no ICMP, no IPv6 neighbour discovery or DHCPv6. On a switch port the replies to other devices' requests are not seen (§4d's table), and the page never calls them missing. There is no mirror-port mode.
- A window is 60 s and a capture keeps eight marks and the last 2,048 observations; none of the three can be changed on the screen. On a segment with more than about 34 relevant messages a second the window before a mark is shorter than a minute and says `OLDEST NOT KEPT`. Each side shows at most twelve rows, the nearest the mark; the rest are counted.
- Only a live capture applies a capture filter, so only a live capture's evidence can say a protocol was not captured; of the presets only `DNS AND DHCP` keeps one of DHCP, ARP and DNS out (ARP). Whether an analysis could not start is known only from its allocation at START; there is no other way for it to fail.
- What was lost is known only where the counters were read (every 250 ms, at a MARK, for each answer of evidence, at STOP), so losses after failed readings are placed no more exactly than the readings around them allow, and a spell that has not ended by STOP stays unknown. The history keeps 16 spells. The window after's count waits for a reading past its end, so what was lost in its last reading interval (up to 250 ms) is told apart as near its end. Whether the counters can fail to be read on the K230's interfaces is not known; the failures are produced on the host by the test-hooks helper only. The far ends of the windows still take whole seconds.
- A mark cannot be named, moved or removed, and a classic `.pcap` has the packets, not the marks (the record beside it has them since R1.0; a pcapng, SAVE's default since EVIDENCE OUT, carries each mark as a comment on the first packet at or after it). A mark set on a stopped capture stands where the capture stopped.
- A replayed classic pcap has no direction of its own (a pcapng has one where its `epb_flags` give it), so nothing in it is called this device's unless `POCKETOS_CAPTURE_SELF_MAC` names one (tests only); a replay's HOLD, lost frames and mid-capture marks do not exist in a pcap file and are tested through the history directly and through the helper's own lines.
- At text size Large a long observation line can break inside an address - a MAC at a colon, an IPv4 address at a dot (LVGL's break characters). Nothing is cut: the address runs over two lines.
- M12.1 changes the synthetic source: DHCP exchanges between six clients and the server at 192.0.2.1 and ARP between stations (now and then a second server, a NAK, an unanswered DISCOVER, a duplicate claim, a defended probe, an unanswered request of this device) replace the unpaired DHCP DISCOVER frames, and the random ARP request now comes from the router's address.
- The wide shape (§7a) is sized for the panel at text size Small; at Medium and Large LIVE's right column and the setup scroll. The error panel and the sheets use the portrait column in the wide body.
- The wide back slab's target (H6, §9.15): its first version (`5920f5a4`) passed the finger test on Unit A but cut LIVE's panel titles there; the version that leaves the pages alone is host-tested only, and Unit A has to see it again. Within 8 px under the slab, a tap or a drag is Back even where a scrolled page shows something there.
- During HOLD the per-class rates read `0/s`: held packets are counted, not classified (DS §59.11).
- The relative-time origin is corrected for clock steps; frames still in the kernel ring across a step can read time 0 (an edge, not measured).
- GRO-merged records (r8152) are labelled `[GRO]`; whether they occur on the unit is measured in the line-rate gate.
- A full repaint of a following list is the costliest frame the app draws (about 28 ms on Unit B); a following list repaints twice a second.
- The display filter has one protocol class at a time in the sheet (the protocol carries a mask); a host or port comes from FILTER BY or an end's slab, never typed.
- A MAC filters only ARP and frames with no network layer: an IP packet's record keeps its IP addresses, not its MACs, so its Ethernet addresses offer no FILTER BY. An ARP record keeps the sender and target MAC of the ARP message, so an ARP frame's Ethernet address offers FILTER BY only when it is one of them: the broadcast destination of a request (`ff:ff:ff:ff:ff:ff`) offers none (before this fix it offered one that listed nothing).
- The length order is a snapshot rebuilt at most once a second; while packets arrive its last rows can have left the buffer by the time they are shown.
- The hex view shows at most the first 512 stored bytes (said under it).
