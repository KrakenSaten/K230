# PacketShark EVIDENCE OUT: portable, trustworthy evidence

Status: **in development** on branch `feature/packetshark-evidence` (protocol
13, session record schema 5). The rules it needs are ADR-016 amendment 9
(**proposed**, [../../decisions/ADR-016-amendment-9-export.md](../../decisions/ADR-016-amendment-9-export.md)).

EVIDENCE OUT turns what a capture holds into evidence that can leave the
unit and be trusted: a standard file Wireshark and tcpdump open, the parts a
technician chose, and reports that keep ADVERTISED, SEEN and INFERRED apart.
Nothing is reconstructed, nothing is sent: a file is written in the captures
folder when a person asks, and leaves the unit the way saved captures always
have (SSH, the card).

## 1. PCAPNG (`core/pocketpcap/ppc_pcapng.[ch]`)

SAVE writes **pcapng** by default (`capture-<stamp>.pcapng`); classic pcap
stays a choice (`capture-<stamp>.pcap`). Reopen (R5) reads both. Every
existing classic capture stays readable and listed.

| Block | What PacketShark writes |
| --- | --- |
| Section Header (SHB) | `shb_os` "Doors <version>", `shb_userappl` "PacketShark <version> (protocol 13)"; comments: the capture's mode (HEADERS: headers and network plumbing only, no payload; or FULL), the interface and medium, where losses are counted and where not (R3), frames counted but not stored, HOLD, packets that left the buffer before the file was written and are not in it, the capture filter |
| Interface (IDB) | link type (1 Ethernet, 127 radiotap), snaplen 65535, `if_name`, `if_description` ("HEADERS" or "FULL"), `if_tsresol` 9 (nanoseconds), `if_filter` (the capture filter's expression, type 0) |
| Enhanced Packet (EPB) | timestamp in ns; captured length (what was stored: under HEADERS less than the original) and original length; `epb_flags` direction (inbound or outbound when the record knows it, else not given); comments (below) |
| Interface Statistics (ISB) | at the end: `isb_starttime`, `isb_endtime`, `isb_ifrecv` (frames seen), `isb_ifdrop` (drops the kernel and interface reported), `isb_osdrop` (socket-ring drops), `isb_usrdeliv` (packets in this file) |

**Packet comments** (`opt_comment`), PacketShark's own words only:
- the findings and the diagnosis code (`PacketShark: RETRANSMISSION`, `DNS FAILURE`, `NO DNS REPLY`);
- a mark (`PacketShark: MARK 2 · 04:13 into the capture`) on the first packet at or after it;
- evidence a page names (`PacketShark: evidence · PORT IPv6 routers disagree`, `PacketShark: evidence · FLOW 9 first packet`);
- a gap (`PacketShark: 312 packets before this one are not in this file: they left the buffer`).

Never a DNS name, an EAP identity, a station's name or any text taken from a packet.
No Name Resolution Block is written: names stay what the packets themselves carry.

## 2. Filters

| Filter | Where | What |
| --- | --- | --- |
| **Capture filter** | at START, in the kernel | the four presets (unchanged); decides what is captured at all |
| **Display filter** | PACKETS, after capture | an expression over what is held; decides what is shown |
| **Export filter** | an export | the same expression; decides what is written |

The expression (`core/pocketpcap/ppc_expr.[ch]`), compiled in the helper into a bounded program (at most 32 terms, nesting 8):

```
expr  := or ;  or := and { "or" and } ;  and := not { ["and"] not } ;  not := ["not"] atom
atom  := "(" expr ")" | term
term  := [src|dst] host <ipv4|ipv6> | net <ipv4|ipv6>/<len> | [src|dst] mac <mac>
       | [src|dst] port <n> | portrange <n>-<m> | vlan <n> | in | out
       | <proto>  (tcp udp icmp icmp6 arp ip ip6 dns dhcp dhcp6 mdns ntp lldp cdp stp eapol other)
       | flow <id> | len <op> <n> (op: < <= > >= =) | len <n>-<m>
       | time <from>-<to>  (seconds since the capture began, decimals allowed)
       | finding [<name>] | pinned
```

Each term reads the packet's record only (no stored bytes), so a filter means the same for packets whose bytes left the buffer.
The record gains the frame's MAC addresses, its outer VLAN id and an inbound flag (80 to 96 bytes) for `mac`, `vlan` and `in`.
A filter over the whole store costs one pass of at most 65,536 records × 32 terms.

## 3. Exports (`core/pocketpcap/ppc_export.[ch]`)

An export is made from a **stopped or reopened** capture, only by a person's tap, by the helper, into the captures folder, with SAVE's durability (part file, sync, rename without replacing, folder sync).

| Scope | Packets |
| --- | --- |
| ALL | every packet held (as SAVE) |
| SHOWN | the display filter's |
| FLOW | one flow's, both ways |
| DEVICE | an address's (or a MAC's) |
| FINDING | the packets a finding rests on |
| TIME | an interval |
| PINNED | the pinned packets |

| Format | Content |
| --- | --- |
| PCAPNG | the scope's packets, with the comments above and a section comment naming the scope and the filter |
| PCAP | the same, classic (no comments, no statistics) |
| CSV | one table: flows, talkers, devices or findings; one header row; the kind of each statement in its own column |
| REPORT | one readable HTML file, no script, no external resource: the capture and its limits, PORT, NETWORK, FLOWS, the findings with the packets they rest on (packet numbers and, when a pcapng of the same scope exists, frame numbers), what the export leaves out and why |

**Names:**
- `export-<stamp>-<scope>.<pcapng|pcap|csv|html>`, made by the helper only.
- The evidence workspace lists captures and exports, and deletes an export alone or a capture with its record.

**Privacy:** exports keep the record's rules (amendments 5 and 7).
- No DNS name, no EAP identity, no station identity text in CSV or REPORT.
- Only infrastructure neighbours are named, unless the capture kept FULL.
- AIR stations appear by pseudonym.
- A pcapng or pcap holds what the store held: under HEADERS, headers and plumbing only.
- Every export says its scope, how many packets of it left the buffer and are not in it, and its limits.

## 4. The evidence workspace

The saved-captures sheet grows into an **EVIDENCE** page on LIVE's setup face and after STOP (no new tab).

- It lists captures (format, size, age, record) and exports (format, scope, size).
- Each has OPEN (reopen), EXPORT… and DELETE.
- Every page that names evidence offers EXPORT… with its scope set: PACKETS (SHOWN), a flow's sheet (FLOW), a NETWORK device (DEVICE), a finding (FINDING), PORT (REPORT), and the summary after STOP.

## 5. Validation

- **Host:**
  - `ppc_pcapng_test` (write, read back, every block and option, damaged files);
  - interoperability: the host's tcpdump 4.99.1 / libpcap 1.10.1 reads every file and counts the same packets;
  - `ppc_expr_test`;
  - `ppc_export_test`;
  - the app test's part `evidence`.
- Wireshark and tshark are not installed on the build host. Their reading is **not** verified here.
- No unit is used.
