# ADR-016 amendment 7: PORT, the switch's own protocols

Status: **Accepted** by the product owner, 2026-12-15, as written (proposed
2026-12-14). ADR-016 is accepted subject to its security constraints, and
changing what the helper asks of the kernel or what HEADERS keeps is a change
to it. This amendment is that change, kept in its own file. Its rules are
conditions of the acceptance. Rule 42 still holds PORT back from being called
hardware-supported until gate H-PORT P1 to P3 pass on the unit.

Context: [docs/apps/packetshark/PORT.md](../apps/packetshark/PORT.md).

## Why

A technician at a wired jack first wants to know where it goes: the switch,
the port, the VLAN, whether it is powered and whether it asks for 802.1X.
Switches say so themselves, in LLDP, CDP, spanning tree BPDUs and EAPOL, but
they send those to **link-local group addresses no host joins**
(`01:80:c2:00:00:00`, `:03`, `:0e`, `01:00:0c:cc:cc:cc`, `:cd`). The unit's
Ethernet adapter (RTL8152, `r8152`) passes multicast through a hash filter of
the groups the kernel's list holds (DOCUMENTED, pinned kernel 6.6.36,
`_rtl8152_set_rx_mode`), so without a membership these frames reach the
capture only by chance. Other clients' DHCPv6 requests go to
`33:33:00:01:00:02`, which only servers and relays join.

The packet socket can add a link-layer membership for itself
(`PACKET_ADD_MEMBERSHIP`, `PACKET_MR_MULTICAST`). That is narrower than
promiscuous mode or all-multicast: it admits six named groups, and nothing of
other stations' unicast.

## What does not change

- Rule 2: nothing is transmitted. A membership programs the adapter's receive
  filter (`dev_mc_add`); it sends no IGMP or MLD report, which only IP-layer
  joins do (DOCUMENTED, `net/packet/af_packet.c`). PORT sends no LLDP, CDP,
  BPDU, EAPOL, Router Solicitation, Neighbor Solicitation or DHCPv6 message.
- Rule 3: promiscuous mode stays off and is not offered.
- Rule 17 and amendments 2 and 3: the drop, the identity, the namespace and
  the seccomp filter are unchanged; `setsockopt` stays refused after the drop.
- Rules 1, 4 to 16 and 18, and amendments 1, 4, 5 and 6, stand. A companion
  gets nothing new: `capture.status` is unchanged.

## The added rules

**42. Link-layer memberships for the switch's protocols.** On a live capture
of a wired Ethernet interface (no `wireless` in its sysfs entry), the helper
adds to its capture socket exactly these memberships, after the socket is
active and before the privilege drop:

| Group | For |
| --- | --- |
| `01:80:c2:00:00:00` | STP, RSTP, MSTP |
| `01:80:c2:00:00:03` | 802.1X PAE (EAPOL), LLDP to the nearest non-TPMR bridge |
| `01:80:c2:00:00:0e` | LLDP |
| `01:00:0c:cc:cc:cc` | CDP |
| `01:00:0c:cc:cc:cd` | PVST+ |
| `33:33:00:01:00:02` | DHCPv6 requests of other clients |

- No other group, no all-multicast and no promiscuous flag is set for PORT.
- They belong to the socket and leave with it, on STOP, on any end of the
  helper and on `kill -9`. **Until that is verified on the unit (gate H-PORT)
  PORT may not be called hardware-supported**, as rule 3 does for
  promiscuous mode.
- A membership that fails is reported (`note`) and costs the capture
  nothing.
- Managed Wi-Fi, AIR, a replay and the synthetic source join nothing.
- The record and the PORT tab say which groups were joined.

**43. HEADERS keeps the switch's protocols as network plumbing.** To rule 7's
list are added:
- LLDP, CDP, STP, RSTP and MSTP: the whole PDU, up to 1,024 bytes, as for
  ARP and DHCP.
- EAPOL: its header and the EAP header (code, identifier, length, type) only,
  **never the EAP identity or any method data**, whatever its type.

FULL keeps what it kept.

**44. Identity text in the record.** Under HEADERS, the session record names
a neighbour only when it advertises an infrastructure capability:
- bridge, router, WLAN access point, repeater, DOCSIS, TPMR, S-VLAN or C-VLAN;
- for those, system name, port id and description, management address and
  VLAN names are written.

For any other neighbour (a phone or a computer running an LLDP agent), only:
- its protocol, capabilities, counts and the packets it rests on;
- the words that its names were left out.

DHCPv6 DUIDs are written as their type and length, never their bytes. On the
screen, as for DHCP host names (rule 7), names are shown while the capture
lives.

**45. Absence is not a fault.** No line calls the absence of LLDP, CDP, BPDUs,
EAPOL, router advertisements or DHCPv6 a failure, a misconfiguration or a
missing feature. A switch that announces nothing, an access port without
spanning tree and a network without IPv6 are ordinary.

## Consequences

- PORT's own code paths are receive-only, held by `tests/packetshark_lint.sh`
  (memberships only in the source's open, before the drop; no EAP data in a
  stored byte or a record).
- A neighbour's system description can carry a software version: it stays in
  the session and, for infrastructure, in the record.
- The capture-filter presets `IP AND ARP` and `DNS AND DHCP` keep every layer 2
  control protocol out. PORT says so by name; the presets do not change.
- The r8152 filter is a 64-bit hash, so a joined group can let in other
  multicast groups that share its hash bit (ASSUMED from the driver's code).
  Those are multicast frames only, decoded and kept like any other frame the
  capture receives. Other stations' unicast stays out, and the six groups are
  far below the 32 at which the driver accepts all multicast.

## Evidence

- `PACKET_MR_MULTICAST` → `dev_mc_add()`/`dev_mc_del()`; memberships flushed in
  `packet_release()` (`packet_flush_mclist`): DOCUMENTED, pinned kernel source.
- r8152: a perfect 64-bit multicast hash; all multicast only when promiscuous,
  all-multicast or more than 32 groups (`multicast_filter_limit`); received
  802.1Q tags stripped in hardware (`NETIF_F_HW_VLAN_CTAG_RX`), no VLAN filter
  feature: DOCUMENTED, pinned kernel source.
- libpcap 1.10.5 puts a stripped tag back from the packet's auxiliary data:
  DOCUMENTED, `pcap-linux.c`.
- Implementation: `core/pocketpcap/ppc_source_pcap.c` `port_join()`.
  - The six groups are a fixed table. They are added on `pcap_fileno()` after
    every way the open can fail, only when the source is live, not AIR,
    `DLT_EN10MB` and not wireless.
  - `ppc_source_joined()` reports them. `pos-capture` says them once as
    `note port.joined <hex>`, before `drop_privileges()`, which installs the
    seccomp filter that refuses `setsockopt`.
  - `tests/packetshark_lint.sh` holds the rule: memberships only in the live
    source, only `PACKET_MR_MULTICAST` and the six groups, never
    `PACKET_MR_PROMISC` or `PACKET_MR_ALLMULTI`.
- **VERIFIED on the build host** (WSL Ubuntu 22.04, kernel of the host, not the
  unit's; `tests/ppc_source_join_test.sh` as root, a dummy interface in a
  private network namespace, 2026-12-14):
  - the six groups appear in `/proc/net/dev_mcast` while the source is open,
    and under `pos-capture` confined as uid 65532 with `Seccomp: 2`;
  - they are gone after close, STOP and `kill -9`;
  - the interface flags never show promiscuous or all-multicast;
  - the interface's transmit counter stays 0;
  - a synthetic or file source joins nothing.
- On the unit (r8152, kernel 6.6.36): **not verified.** The gate is
  [docs/hardware/PACKETSHARK_PORT_GATE.md](../hardware/PACKETSHARK_PORT_GATE.md),
  P1 to P3 first.

## Decision record

| Date | Decision | By |
| --- | --- | --- |
| 2026-12-14 | Proposed with PORT's implementation (branch `feature/packetshark-port`) | AI engineering partner |
| 2026-12-15 | Checked against the implementation (rules 42 to 45: memberships, HEADERS, the record, the words); host verification added | AI engineering partner |
| 2026-12-15 | **Accepted as written.** H-PORT is to be planned; PORT is not called hardware-supported before P1 to P3 pass (rule 42) | Product owner |
