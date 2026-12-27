# PacketShark PORT: infrastructure intelligence

Status: **released in Doors 0.7.0, not called supported** (protocol 11,
session record schema 3; pull request #229). The rules it depends on are
ADR-016 amendment 7 (**accepted** 2026-12-15,
[../../decisions/ADR-016-amendment-7-port.md](../../decisions/ADR-016-amendment-7-port.md))
and DS §59.14 (**accepted** 2026-12-15). **On units, in part:** the memberships
and their end, the pulled cable included, on Units A and C, and the LLDP and
STP of one real switch (an HP 2530) on Unit B. The rest of the gate
[../../hardware/PACKETSHARK_PORT_GATE.md](../../hardware/PACKETSHARK_PORT_GATE.md),
an authorized test network with a managed switch, has not run.

PORT answers a technician's first questions at a wired jack, passively:

- **where it is connected**: switch, port, description, management address;
- **what the port is**: VLAN, voice VLAN, advertised power, link speed;
- **what guards it**: 802.1X, spanning tree;
- **what serves it**: IPv4 and IPv6 routers, prefixes, DHCP and DHCPv6 servers;
- **what disagrees**: conflicting routers, duplicate addresses, changing
  roots, neighbours that change.

It **sends nothing**: no LLDP, no CDP, no BPDU, no EAPOL-Start, no Router
Solicitation, no DHCPv6 message, no Neighbor Solicitation (ADR-016 rule 2,
unchanged). Everything comes from frames the switch and the other stations
send anyway.

## 1. Three kinds of statement

Every line PORT shows is one of three, and says which:

| Kind | Meaning | Examples |
| --- | --- | --- |
| **ADVERTISED** | What a device says about itself, in a protocol message. It may be wrong or stale. | LLDP system name, port id, PVID, power; CDP native VLAN; an RA's prefixes and flags |
| **SEEN** | What this capture observed directly: frames that arrived, their tags, counts and timing; the interface's own state | VLAN tags on frames, EAPOL frames present, BPDUs received, link speed from sysfs |
| **INFERRED** | PacketShark's correlation of the above, worded with "may" and its reason | "an unmanaged switch may sit between this jack and the switch" (two bridges advertise); "the port may be closed until 802.1X succeeds" |

Absence is never a fault. "No LLDP seen in 95 s" is said with what it may
mean (the switch may not send it, it may be disabled on access ports, the
capture filter may keep it out), never as "LLDP missing" or "port
misconfigured".

## 2. What reaches the capture: receive-side multicast membership

On a switch port the interface receives broadcast, the multicast groups its
host has joined, and its own traffic (PACKETSHARK.md §2). The switch's own
protocols go to **link-local group addresses no host joins**:

| Group | Protocols |
| --- | --- |
| `01:80:c2:00:00:00` | STP, RSTP, MSTP BPDUs (IEEE bridge group) |
| `01:80:c2:00:00:03` | 802.1X PAE (EAPOL), LLDP to the nearest non-TPMR bridge |
| `01:80:c2:00:00:0e` | LLDP (nearest bridge) |
| `01:00:0c:cc:cc:cc` | CDP, VTP, DTP |
| `01:00:0c:cc:cc:cd` | PVST+ BPDUs on non-native VLANs |
| `33:33:00:01:00:02` | DHCPv6 All_DHCP_Relay_Agents_and_Servers (other clients' SOLICITs) |

The RTL8152 (r8152, kernel 6.6.36) filters multicast with a 64-bit hash of
the addresses the kernel's list holds (`_rtl8152_set_rx_mode`), unless the
interface is promiscuous or all-multicast (DOCUMENTED, pinned kernel source).
So these frames reach the capture only by chance today.

PORT therefore asks the kernel, **for the capture socket only**, to add these
six groups (`PACKET_ADD_MEMBERSHIP`, `PACKET_MR_MULTICAST`):

- **Receive-only.** `dev_mc_add()` programs the NIC's filter; it sends no
  IGMP or MLD report (those come from IP-layer joins, not packet-socket
  memberships) (DOCUMENTED, `net/packet/af_packet.c` `packet_dev_mc`).
- **Reverted by the kernel** when the socket closes, for any reason,
  `kill -9` included (`packet_release` → `packet_flush_mclist`, DOCUMENTED).
  Not verified on the unit until H-PORT.
- **Before the privilege drop.** The memberships are set right after
  `pcap_activate()`, as root, before the network namespace, the identity
  change and the seccomp filter. After the drop `setsockopt` stays refused
  (amendment 3): nothing changes in the filter.
- **Wired Ethernet only.** Managed Wi-Fi and AIR join nothing: switches do not
  forward these groups over Wi-Fi, and the vendor Wi-Fi driver's multicast
  handling is not examined.
- **Narrow.** Six groups, far below the driver's limit of 32 before it accepts
  all multicast (`multicast_filter_limit`). No `IFF_ALLMULTI`, no promiscuous
  mode. Other stations' unicast stays invisible.
- **Told.** The helper reports which groups it joined (`note` line, the
  record's `port.joined`); PORT's limits say when they were not joined.
- **Capture filter.** The presets `IP AND ARP` and `DNS AND DHCP` keep every
  layer 2 control protocol out (they pass IP, IPv6 and ARP only). PORT says so
  by name ("SWITCH PROTOCOLS NOT CAPTURED · FILTER IP AND ARP"); the presets do
  not change.

VLAN tags: r8152 strips a received 802.1Q tag in hardware (`NETIF_F_HW_VLAN_CTAG_RX`)
and has no VLAN filter feature; libpcap puts the tag back from the packet's
auxiliary data, so a tagged frame reaches the decoder with its tag
(DOCUMENTED, r8152.c and libpcap `pcap-linux.c`; not verified on the unit).

## 3. Protocols

All parsing is in the helper (ADR-016 rule 18): bounded, allocation-free,
fuzzed. Text from a frame is made printable ASCII and cut to a fixed size.

| Protocol | Recognised by | What is read |
| --- | --- | --- |
| LLDP (IEEE 802.1AB) | ethertype `0x88cc` | chassis id and subtype, port id and subtype, TTL (0 = shutdown), port description, system name and description, capabilities (available, enabled), management address; IEEE 802.1: port VLAN id, VLAN names (first four); IEEE 802.3: MAC/PHY (autonegotiation, MAU type), power via MDI (class, pair, type, source, priority, requested and allocated power), maximum frame size; LLDP-MED: capabilities and device class, network policy (voice VLAN, priority, DSCP, tagged), extended power |
| CDP (v1, v2) | 802.3 LLC/SNAP, OUI `00000c`, PID `0x2000` | device id, port id, platform, capabilities, addresses (first IPv4 or IPv6), native VLAN, VoIP VLAN, duplex, power, VTP domain |
| STP / RSTP / MSTP | 802.3 LLC `42 42 03`; PVST+ in SNAP PID `0x010b` | protocol version, BPDU type, flags (topology change, proposal, port role, learning, forwarding, agreement, TC ack), root bridge id, root path cost, bridge id, port id, timers; MSTP configuration name and revision; PVST+ originating VLAN |
| 802.1X (EAPOL) | ethertype `0x888e` | version, packet type (EAP, Start, Logoff, Key, ASF alert, MKA, announcements); EAP code, identifier and type. **Never the EAP identity's text or any method data** |
| IEEE 802.1Q | the decoder's tag walk | VLAN ids on frames, priority, tagged and untagged counts |
| IPv6 ND (RFC 4861) | ICMPv6 133-137 | RS, RA (hop limit, M, O, preference, router lifetime, reachable and retransmit times, source link-layer address, MTU, prefixes with L and A flags and lifetimes, RDNSS, DNSSL presence, route information count), NS and NA (target, flags R S O, link-layer option), redirect |
| DHCPv6 (RFC 8415) | UDP 546/547 | message type, transaction id, client and server DUID, IA_NA addresses, DNS servers, status code, relay messages (the outer layer) |

## 4. What PORT keeps and decides (`core/pocketpcap/ppc_port.[ch]`)

One allocation at START, never grown; no text of its own beyond the fixed
fields; work per frame is one classification and, for the few control frames,
one parse and one table probe.

| Table | Size | Key |
| --- | --- | --- |
| Neighbours (LLDP, CDP) | 8 | protocol, source MAC, chassis id, port id |
| Bridges (BPDU senders) | 4 | bridge id and port id |
| VLANs seen on frames | 16 | VLAN id |
| 802.1X | 1 summary, 4 authenticators | authenticator MAC |
| IPv6 routers (RA senders) | 8 | link-local address and MAC |
| IPv6 prefixes | 16 | prefix and length |
| DHCPv6 servers | 4 | server DUID |
| DHCPv6 exchanges | 32 | client DUID, transaction id |
| IPv6 address claims (ND) | 64 | address |
| Events | 24, a ring | kind, addresses |

**Events** (each with a severity, the packets that showed it, first and last
seen, count; worded "what was seen / what it may mean"):

| Event | Decided | Severity |
| --- | --- | --- |
| Second IPv6 router | a second router (another link-local address or MAC) sends RAs with a non-zero router lifetime | note: redundant routers are common |
| Routers disagree | two routers advertise different flags (M, O) or one advertises a prefix another withdraws (lifetime 0) | warning: a misconfiguration or an unexpected router; RA guard may be missing |
| Router lifetime zero | a router says it is not a default router | note |
| Second DHCPv6 server | a second server DUID answers | warning, as DHCPv4's |
| IPv6 address claimed twice | two MACs claim one IPv6 address in NA/NS link-layer options within a minute | warning, "potential duplicate" (DAD is mostly invisible here: its probes go to solicited-node groups this capture does not join) |
| DAD probe for a claimed address | an NS from `::` for an address another MAC claimed | warning |
| Probed IPv6 address is in use (phase 6) | a claim from another MAC within 3 s after a DAD probe for the address | note: the probe did what it is for |
| Nothing heard from an IPv6 address (phase 6) | this device's own neighbour solicitations: three or more, and 2 s after the last or 5 s after the first; never another device's, whose answers do not pass here | note |
| No IPv6 router heard (phase 6) | this device's own router solicitation, and no RA for 10 s; once, until a router is heard | note: ordinary without IPv6 |
| A router names a better first hop (phase 6) | an ICMPv6 Redirect that passes RFC 4861 8.1 (hop limit 255, a link-local source, a hop that can be) | note: routine with two routers on a segment |
| Spanning tree root changed | the root bridge id in BPDUs changes | warning |
| Topology change | a BPDU with the TC flag (counted; one event, its count rising) | note |
| BPDUs from more than one bridge | two bridge ids send BPDUs here | note: a loop guard, a second switch or a hub may be in between (inferred) |
| Neighbour changed | the LLDP or CDP neighbour's chassis or port changes during the capture | note: re-patched, failover, or a desk switch |
| More than one switch advertises | two neighbours with the bridge capability | note: an unmanaged switch or hub may sit between this jack and the switch (inferred) |
| Neighbour left | LLDP with TTL 0, or a neighbour silent longer than its TTL | note |
| VLAN advertisements disagree | one device's LLDP PVID and CDP native VLAN differ (one MAC, name or management address) | warning |
| Tagged frames seen | frames with a VLAN tag arrive | note: a trunk or a voice VLAN (inferred) |
| 802.1X asked | the switch sends EAP-Request/Identity to this port | note: the port may admit traffic only after authentication; this device does not answer it |
| 802.1X failure seen | an EAP-Failure | note |
| Traffic arrives without 802.1X (phase 6) | an identity was asked for, this device sent no EAPOL, and a second or more later an ARP or IP frame came to this device's own MAC; once a capture. Broadcast and multicast do not count, since a closed port may still send them | note: a guest VLAN, let in by its MAC address, a port that only monitors, or another device on the link |
| 802.1X success seen (phase 6) | an EAP-Success; it says whether this device sent EAPOL itself | note: another device's login, or a port set to open |
| Two authenticators (phase 6) | EAP requests from a second MAC | note: the cable moved, or a desk switch asks too |
| MACsec key agreement (phase 6) | an EAPOL-MKA frame from another device; its type only is read | note: the port may want MACsec, or only offer it |

Nothing is judged while frames pass unseen (HOLD, shedding): waits are let go
and counted, as in §4c of PACKETSHARK.md.

## 5. Protocol 11 (`core/pocketpcap/ppc_proto.h`)

- `port <figures>`: the totals (`struct ppc_port_totals`), once a second with
  `diag` and `net`, on STOP and before an answer.
- `port.id <...>`: the port's identity as PORT would headline it, queued
  whole whenever it changes (and once after START): LIVE's PORT line and the
  summary need no request.
- Command `port <req>`; its answer, queued whole: `port.begin`, then at most
  8 `port.nbr`, 4 `port.stp`, 1 `port.dot1x`, 16 `port.vlan`, 8 `port.rtr`,
  16 `port.pfx`, 4 `port.d6`, 12 `port.evt`, and `port.end`. The app asks once
  a second only while the PORT tab or one of its sheets shows.

Field lists: `ppc_proto.h`, section "PORT".

## 6. The record (schema version 3)

SAVE writes a `port` object (`ppc_report.c`): the groups joined, the totals,
neighbours, bridges, 802.1X summary, VLANs, routers, prefixes, DHCPv6 servers
and the events with their packet references. Under HEADERS a neighbour's
names and descriptions are written only when it advertises an infrastructure
capability (bridge, router, WLAN access point, repeater, DOCSIS, TPMR, S-VLAN,
C-VLAN); a station's (a phone or a computer running lldpd) are left out and
said so. DUIDs are written as their type and length only. A reopened capture
reads schema 1, 2 and 3.

## 7. The PORT tab

PORT is a tab of its own, between LIVE and NETWORK (`LIVE · PORT · NETWORK ·
PACKETS`, keys 1 to 4), for Ethernet and managed Wi-Fi captures; AIR has no
PORT tab. Design: DS §59.14.

- **CONNECTED TO**: the switch's name large, the port larger, its
  description, chips for VLAN, voice VLAN, power and 802.1X, and where it came
  from (`ADVERTISED BY LLDP · 12 S AGO`, a tap to the packet).
- **Tiles**: LINK, VLAN, POWER, ACCESS, SPANNING TREE, ROUTERS; each with its
  kind (ADVERTISED, SEEN, INFERRED) and a tap to its evidence sheet.
- **TO CHECK**: PORT's events, in the findings' three lines.
- **NEIGHBOURS**, **IPv6**, and **WHAT THIS CAN AND CANNOT TELL**.
- Before anything is heard: `LISTENING FOR THE SWITCH` with the time listened
  and what to expect ("switches usually announce every 30 s").

LIVE has a PORT line (`PORT · SW-ACCESS-12 · GI1/0/14 · VLAN 20`) above DNS,
TCP and NETWORK; the summary after STOP has one too.

## 8. Validation

Host: `make packetshark-test` (new suites `ppc_l2ctl_test`, `ppc_nd6_test`,
`ppc_port_test`, `psk_port_test`, the fuzz target over the new parsers),
`packetshark_app_test` part `port` in both shapes and three text sizes, lint
rules for receive-only membership and no EAP identity. Hardware:
[PACKETSHARK_PORT_GATE.md](../../hardware/PACKETSHARK_PORT_GATE.md).

**LLDP and CDP in the shapes of several vendors: synthetic, no hardware test.**
`tests/ppc_portframes.h` builds thirteen announcements in the manner of IOS,
ProCurve, Junos, EOS, RouterOS, small web-managed, controller-managed and
Comware switches: local port ids that are numbers, descriptions before or after
names, IPv6 and MAC management addresses, vendors' own TLVs, CDP version 1,
bytes after the End TLV. They are built from the standards' layouts with
documentation addresses and made-up names; none was captured or copied, and
that a product sends that shape is ASSUMED. Each is parsed and correlated, cut at
every byte, and read with each byte turned over; together they are the fixture
`port-vendors` and a seed of the fuzz target. They found one fault: a CDP
neighbour with an empty device id was reported as changed at every
announcement.
