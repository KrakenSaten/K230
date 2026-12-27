# PacketShark PORT: the hardware gate (H-PORT)

**Status: PARTLY RUN on Unit A, 2026-12-16.** P1 and P3 passed, P2 in every
ending but the pulled cable, P9 and P11; the rest waits for a managed switch,
or fingers. Results:
[PACKETSHARK_ACCEPTANCE.md](PACKETSHARK_ACCEPTANCE.md) §10. The development image for it is kept: `doors-0.6.0-tdisplay-k230-3af45385`
(`.img.gz` sha256 `7f0858001661ffd06f2ae6d9fb9b95f0723cb4e86f6b37c6b48e856c8a1d82af`),
rebuildable from tag `hw/packetshark-port-3af45385`. Spec:
[../apps/packetshark/PORT.md](../apps/packetshark/PORT.md). Rules:
[ADR-016 amendment 7](../decisions/ADR-016-amendment-7-port.md) (accepted 2026-12-15).

**The order is now in [PACKETSHARK_ACCEPTANCE.md](PACKETSHARK_ACCEPTANCE.md)**
(2026-12-16): one plan for everything of PacketShark that waits for hardware.
This page stays the definition of its own checks.

## Who, where, what

- **Approval.** The owner approves the run, the unit, the image or kit, and
  the switch. Nothing is flashed or installed without that approval.
- **Unit.** Unit A (Doors 0.6.0 base) or the development image built from the
  PORT branch. Record the build identity (`doors version`, the shell and
  `pos-capture` hashes).
- **Switch: an authorized managed switch** that the owner administers:
  - LLDP on (and LLDP-MED if it offers it), CDP if it is a Cisco or speaks CDP;
  - spanning tree on (RSTP or MSTP);
  - one access port with a data VLAN and a voice VLAN;
  - optionally 802.1X on a second port, and PoE (the unit is not a powered
    device: only the switch's advertisement is read).
- **IPv6.** A router on that VLAN sending RAs. Optionally a second router or a
  test router, to make the routers-disagree case.
- **Nothing on the owner's production LAN** beyond ordinary listening:
  - The unit transmits nothing for PORT. The test makes no traffic with the
    unit except what its own OS does (DHCP, NTP).
  - Any second router or a test RA sender is the owner's own equipment on an
    isolated VLAN.
- **Recorded:** counts, words on the screen, and screenshots with addresses
  and names redacted. No capture leaves the unit unless the owner asks.

## Checks

| ID | What | How | Pass |
| --- | --- | --- | --- |
| P1 | Membership while capturing | START on eth0 (cable to the access port). In the console: `cat /proc/net/dev_mcast` and the helper's log line `port groups joined` | The six groups (`0180c2000000`, `0180c2000003`, `0180c200000e`, `01000ccccccc`, `01000ccccccd`, `333300010002`) listed for eth0 while capturing; the note says `3f` with TRIED (`bf`) |
| P2 | Memberships leave with the socket | Read `/proc/net/dev_mcast` after STOP, after DISCARD, after LEAVE, after `kill -9` of `pos-capture`, after pulling the cable mid-capture; five times each | None of the six groups is left for eth0 in any case. Interface flags never show `PROMISC` (`ip link show eth0`, flags `0x1003`) |
| P3 | Confinement unchanged | While capturing: `/proc/<pid>/status` of `pos-capture` | uid/gid 65532, all capability sets 0, `NoNewPrivs: 1`, `Seccomp: 2`, its own network namespace, as in PACKETSHARK.md §5 |
| P4 | Switch identity | Within 60 s of START, PORT's CONNECTED TO, against the switch's own configuration and `show lldp neighbors` (or equivalent) | System name, port id, port description, management address and PVID match; ADVERTISED BY LLDP (and CDP if on) |
| P5 | Voice VLAN and power | The switch's LLDP-MED policy and PoE settings | VOICE shows the voice VLAN. POWER shows what the switch advertises, or `NONE ADVERTISED` |
| P6 | Spanning tree | The switch's STP root and protocol; toggle a port elsewhere on the switch to make a topology change | SPANNING TREE shows the root and RSTP/MSTP. A topology change appears as a note with its count |
| P7 | 802.1X (optional) | Move the cable to the 802.1X port | ACCESS says the switch asks for 802.1X (SEEN) and that this device does not answer it. The record holds no EAP identity. Phase 6: with a guest VLAN, *TRAFFIC ARRIVES WITHOUT 802.1X* once DHCP has answered; on a closed port, not |
| P8 | IPv6 | The VLAN's router | ROUTERS lists the router, its prefix, M/O and RDNSS. With a second router advertising different flags (optional, isolated VLAN): one warning, both routers named |
| P9 | Absence is not a fault | A port or switch with LLDP off | PORT says it is listening and what absence may mean. No word says missing, failed or misconfigured |
| P10 | Capture filter | START with `IP AND ARP` | PORT says switch protocols are not captured by that filter, by name |
| P11 | Wi-Fi | START on wlan0 | No memberships (`/proc/net/dev_mcast` unchanged). PORT says switch protocols do not cross Wi-Fi, and shows routers only |
| P12 | Evidence | Tap the provenance line, a tile's packet, LIST | The LLDP/BPDU/RA packet opens in INSPECT with its fields; LIST shows the switch's frames; Back returns to PORT as it was |
| P13 | SAVE and record | SAVE; read the `.json` on the unit | `schema_version 3`, `port` present, the switch named (infrastructure), references `in_file` and matching frames (tcpdump reads the `.pcap`) |
| P14 | Cost | 10 minutes capturing on the access port with PORT showing; `top` | Helper and shell CPU within noise of a capture without PORT showing; no kernel drops |
| P15 | Rotation (hygiene branch, if in the image) | Turn the unit or attach the keyboard while capturing | The capture survives; the deferred-rotation sheet appears; turning now discards only on the person's choice |
| P16 | Finger test | The owner taps through PORT in both shapes, at text size Large | Every target hit on the first try; nothing clipped |

## Order and stop rules

- Run in this order: P1–P3 first. **If P2 fails** (a group stays after the
  socket closes), stop. PORT may not be offered (rule 42), and the result is
  written here.
- Run P4–P13 only after P1–P3 pass. P14–P16 come last.
- Restore afterwards: the previous shell and `pos-capture` from the rollback
  kit, or the previous card. Saved test captures are deleted.

## Results

Partly run, 2026-12-16: [PACKETSHARK_ACCEPTANCE.md](PACKETSHARK_ACCEPTANCE.md) §10.
P2's cable and P4 to P8, P10's words and P12 to P16 are **pending**.
