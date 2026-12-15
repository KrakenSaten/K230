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

**Implemented** for SAVE on branch `evidence/pcapng` (host-tested only; no
unit has run it). Exports (§3) are not part of it.

SAVE writes **pcapng** by default (`capture-<stamp>.pcapng`); classic pcap
stays a choice (`capture-<stamp>.pcap`):
- `save` and `save pcapng` write pcapng; `save pcap` writes classic pcap;
  another word is refused (`error badarg`). The app sends the bare `save`
  it always has, so the app saves pcapng.
- One stem holds one capture: a name is taken only when the stem's
  `.pcapng`, `.pcap` and `.json` are all free, with the same `-N` / `-NNNN`
  suffixes as before. The record stays `capture-<stamp>.json`.
- Durability is SAVE's: a part file, synced, renamed without replacing,
  the folder synced; 1,024 packets a turn of the helper's loop. The
  free-space floor counts pcapng's overhead (48 bytes a packet, 48 for each
  finding comment, 192 after a gap, 8 KiB for the file's own blocks) plus
  the record at its largest and 4 MiB.
- Reopen (R5), `pos-capture decode` and the replay source read both
  formats: the first four bytes decide, else classic pcap. Every existing
  classic capture stays readable, reopenable and listed. The largest file
  a reopen reads grew to 50 MiB (pcapng's overhead on every summary the
  store keeps).

| Block | What PacketShark writes |
| --- | --- |
| Section Header (SHB) | `shb_os` "Doors <version>", `shb_userappl` "PacketShark <version> (protocol 13)", and comments, one short line each (below) |
| Interface (IDB) | link type (1 Ethernet, 127 radiotap for AIR), snaplen 65535, `if_name` (a live interface only; a replay has none), `if_description` ("HEADERS" or "FULL"), `if_tsresol` 9 (nanoseconds), `if_filter` (type 0, the expression) for IP AND ARP and DNS AND DHCP |
| Enhanced Packet (EPB) | timestamp in ns; captured length (what was stored: under HEADERS less than the original) and original length; `epb_flags` direction, only when the record knows it (`PPC_F_DIRKNOWN`: outbound for `PPC_F_OUT`, else inbound); comments (below) |
| Interface Statistics (ISB) | at the end: `isb_starttime` and `isb_endtime` (when the clock was set), `isb_ifrecv` (frames seen), `isb_ifdrop` (the interface's drops) and `isb_osdrop` (the kernel's socket-ring drops) for a live capture whose last counter reading succeeded, `isb_usrdeliv` (packets in this file); what is not known is left out |

**Section comments**, in this order:
- the mode: `PacketShark: HEADERS: headers and network plumbing only, no payload` or `PacketShark: FULL: every byte captured of each frame, payload included`; AIR HEADERS adds `PacketShark: AIR: each network name is replaced by the session's pseudonym of it`;
- the source: `PacketShark: interface eth0, Ethernet` (`Wi-Fi in managed mode`, `AIR: 802.11 monitor with radiotap`), or `PacketShark: a replayed or generated source, not an interface; Ethernet`;
- losses (R3, as the record says them): `PacketShark: losses are counted at the capture socket only` and `PacketShark: losses before the socket are not counted: radio, mirror source, NIC, driver, bus` (radio for Wi-Fi and AIR, mirror source when promiscuous), plus `... the last reading of the loss counters failed: losses are not known` when it did; a replay: `PacketShark: a replay: no loss is counted`;
- `PacketShark: <n> frames were counted but not stored: the capture fell behind` (always, 0 included);
- `PacketShark: HOLD: <n> frames were counted, not stored` (when HOLD held any);
- `PacketShark: <n> packets of this capture left the buffer before this file was written: not in it` (always), and `<n> packets had no bytes stored: not in this file` when there were such;
- `PacketShark: capture filter: EVERYTHING` (`IP AND ARP`, `DNS AND DHCP`, `NOT MY SSH (SSH to and from this device left out)`);
- a mark no packet of the file comes at or after: `PacketShark: MARK 3 · 05:10 into the capture: after the last packet in this file`.

**Packet comments** (`opt_comment`), PacketShark's own words only:
- a gap, on the first written packet after packets that are not in the file (the first packet counts the ones that expired before SAVE too): `PacketShark: 312 packets before this one are not in this file: they left the buffer` (and `... no bytes of them were stored` for packets that never had stored bytes);
- a mark, on the first written packet at or after it: `PacketShark: MARK 2 · 04:13 into the capture` (the time since START, `h:mm:ss` from an hour);
- the findings, by the inspector's names: `PacketShark: RETRANSMISSION`, `CONNECTION RESET`, `DNS FAILURE`, `DESTINATION UNREACHABLE`, `SYN NOT ANSWERED`, `DNS QUERY NOT ANSWERED`. AIR names none (amendment 4, rule 29).

**Not done:** the diagnosis code as a comment (no core word list for it
yet); evidence a page names (`PacketShark: evidence · ...`), which belongs
to exports (§3); a direction, until the decoder sets `PPC_F_DIRKNOWN`
(the writer honours it, tested with the flag set by hand). `if_filter` is
not written for NOT MY SSH: its expression named the interface's address
at START, which the helper does not keep, so only the section comment
names the preset.

Never a DNS name, an EAP identity, a station's name or any text taken from a packet.
No Name Resolution Block is written: names stay what the packets themselves carry.

**The reader** (`ppc_pcapng_open`, `ppc_pcapng_next`; and `ppc_capfile`
in `ppc_pcapfile.h` for either format) reads one little-endian section
with one interface of link type 1 or 127: Enhanced Packet Blocks, Simple
Packet Blocks (no time of their own: the time of the packet before) and
the obsolete Packet Block, of interface 0. Every other block is skipped.
`if_tsresol` may be absent (microseconds), any power of 10 up to 10^-19
or of 2 up to 2^-63, with `if_tsoffset`; times are converted to ns without
overflow, and a time before 1970 or past 2554 is refused. `epb_flags`
gives the direction: inbound is `PPC_PKT_HOST`, outbound
`PPC_PKT_OUTGOING`, else unknown. It refuses, with a reason: a big-endian
section, a second section, a second interface, another link type, a packet
before its interface or of another interface, another version than 1.x, a
block longer than `PPC_PCAPNG_BLOCK_MAX` (68 KiB) or whose two lengths
differ, a length that is not a multiple of 4 or runs past the file, an
option that runs past its block, data that runs past its block.

**Size and time (host figures: the build host, x86-64 WSL, the synthetic
source; not a K230).** pcapng costs about 18 bytes a packet more than
classic pcap (an EPB's 32 bytes of fields against a record header's 16,
its padding, and the comments on the 1 to 2 per cent of packets that
carry one):

| One stopped capture, saved both ways | pcapng | classic pcap |
| --- | --- | --- |
| HEADERS, 65,536 packets | 6,004,580 B, SAVE 51 to 54 ms | 4,810,595 B, 65 to 69 ms |
| FULL, 36,209 packets | 17,548,864 B, 49 to 81 ms | 16,914,939 B, 55 to 91 ms |

(four saves each, alternating; timed from the `save` line to `saved
done`, the record included). pcapng is not slower here: it writes a
block in one call where classic pcap writes a record header and its
bytes in two. The K230's figures are not measured.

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
name  := retrans rst dnsfail unreach synunanswered dnsnoreply   (the six PPC_SIG_* findings)
```

Each term reads the packet's record only (no stored bytes), so a filter means the same for packets whose bytes left the buffer.

| Term | What it reads in the record |
| --- | --- |
| `host` | An IPv4 address: an IPv4 packet's source or destination, or an ARP packet's sender or target address (the first 4 bytes of `src` and `dst`). An IPv6 address: an IPv6 packet's. `src` is the source (ARP: the sender), `dst` the destination. |
| `net` | The same addresses inside a prefix. Bits past the prefix are cleared: `net 10.1.2.3/8` is `net 10.0.0.0/8`. |
| `mac` | The frame's Ethernet source (`smac`) or destination (`dmac`). A runt has none. AIR: the transmitter and receiver as stored, so a station appears by its pseudonym (amendment 4, rule 24); `mac` without a side also matches the access point the frame names (its BSSID), as the view's MAC chip does. |
| `port`, `portrange` | A TCP or UDP port (`sport`, `dport`); never a later fragment's. |
| `vlan` | The outer 802.1Q or 802.1ad tag's VLAN id. An untagged frame has none, not even 0. |
| `in`, `out` | `out`: sent by this device (`PPC_F_OUT`). `in`: the source knew the direction (`PPC_F_DIRKNOWN`, set by the decoder when the frame's direction is not `PPC_PKT_UNKNOWN`) and the frame was not sent by this device: to it, to a group, or to another host. A source that does not know gives packets that are neither: the synthetic source (it marks only this device's frames), a replay without `POCKETOS_CAPTURE_SELF_MAC`, and every AIR frame. |
| `tcp`, `udp` | The IP protocol (6, 17), first fragments and later ones. |
| `icmp`, `icmp6` | IPv4 and protocol 1; IPv6 and protocol 58. |
| `arp`, `ip`, `ip6` | The network layer, behind any VLAN tags. |
| `dns`, `dhcp`, `dhcp6`, `mdns`, `ntp` | The application the record took from the ports (`enum ppc_app`): `dns` is port 53 over UDP or TCP. |
| `lldp`, `cdp`, `stp`, `eapol` | The switch's own protocols (`PPC_INFO_L2CTL`). |
| `other` | A frame no other protocol word names: neither IPv4, IPv6 nor ARP, nor LLDP, CDP, STP or EAPOL (another ethertype, a runt). Every AIR frame is `other`. |
| `flow` | The packet's flow as `flowof` finds it (`ppc_flow_of()`, one probe of the flow table, made once a record however many `flow` terms ask). It matches while that flow is in the table, and nothing in an AIR capture or one without FLOW. |
| `len` | The length on the wire. |
| `time` | Seconds since the capture began (`rel_ns`), `from <= t < to`, to the nanosecond. |
| `finding` | A packet with a finding, any or the one named. A diagnosis alone is not a finding. |
| `pinned` | A pinned packet: the store's pins. |

**Errors** come back with the byte where the expression went wrong and an upper-case reason: `UNKNOWN WORD`, `EXPECTED A TERM`, `MISSING )`, `UNEXPECTED )`, `BAD CHARACTER` (a tab, a control byte, anything not ASCII, punctuation), `BAD ADDRESS`, `BAD MAC`, `PORT OUT OF RANGE`, `BAD RANGE`, `TOO DEEP`, `TOO MANY TERMS`, `TOO COMPLEX` (more than 64 operations), `TOO LONG` and the like. **Bounds:** 32 terms, 8 parentheses deep, 64 operations, and 255 bytes of text and of canonical text. **Canonical text** (`ppc_expr_text()`): lower-case keywords, single spaces, `and` written out, parentheses only where precedence needs them; it compiles to itself.

**The record** grows from 80 to 96 bytes (`ppc_record.h`): the frame's `smac` and `dmac`, the outer tag's `vlan` (valid with `PPC_F_VLAN`), and two spare bytes. An AIR record's `smac` and `dmac` are its TA and RA, the same bytes as `src` and `dst` [0..5].

**The view.** The view's filter keeps an optional compiled expression, ANDed with the class, host, port, pinned, findings and diagnosis chips and the flow criterion. `view` keeps it; `vexpr` sets it and keeps the chips; `vexpr <id> <sort> -` clears it. A refresh is one pass over the store: the chips, then the expression's operations, a look at the eight pins only when it says `pinned`, and one flow-table probe only when it says `flow`. A pin, or a finding added after a packet was stored, rebuilds a view whose expression reads them.

**Cost** (`make packetshark-expr-bench`; the host, never a K230 figure; the C908 ran the decoder and the store at about 5 to 8 times the host's cost):

| Expression | Terms | ns per record | 65,536 records | A view refresh |
| --- | --- | --- | --- | --- |
| 32 protocol and direction words | 32 | 118 | 7.7 ms | 8.2 ms |
| 12 `flow` terms and 20 words | 32 | 158 | 10.4 ms | 10.4 ms |
| A display filter of addresses, ports, length and time | 12 | 65 | 4.3 ms | 4.3 ms |
| No expression (the chips only) | 0 | - | - | 0.3 ms |

A 32-term expression fits the 255 bytes only with short terms, so the first two rows are the dearest an expression can be. On the unit the refresh is not measured.

**Memory** (ADR-016 rule 8: 32 MiB for an ordinary capture). The helper's large allocations at START: 65,536 records × 96 bytes = 6.0 MiB (5.0 MiB before, +1 MiB), the byte ring 16.0 MiB, the view's three index arrays 0.75 MiB, FLOW's tables 0.89 MiB (`ppc_flow_bytes()` = 934,624 bytes): 23.6 MiB. With both rings full (the synthetic source at 60,000 pps, FULL) the helper's peak RSS on the build host is 27,684 kB (27.0 MiB), against 26,628 kB before the record grew. It is not measured on the unit, where an earlier build with 80-byte records measured a peak RSS of 23.2 MB (PACKETSHARK.md §9, P3).

**On the wire** (protocol 13, `ppc_proto.h` and `ppc_proto.c`, section EVIDENCE OUT): `vexpr <view-id> <time|newest|len> <expr...|->`, answered `vexpr.ok <view-id> <canonical|->` or `vexpr.bad <view-id> <pos> <why>`. The expression is the rest of the line: spaces kept, never a tab or a control byte, at most 255 bytes. `xcount` and `export <req> <scope> <format> <table> <id> <from_ms> <to_ms> <arg|-> <expr...|->` are parsed, and until exports are made the helper answers both with `export.fail <req> state`.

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
  - `ppc_pcapng_test` (write, read back, every block and option, damaged files; done for §1);
  - interoperability (`tests/pos_capture_pcapng_test.sh`, done for SAVE): the host's tcpdump 4.99.1 / libpcap 1.10.1 reads every pcapng SAVE writes without a complaint, counts the same packets, prints the pcapng and the classic save of one capture identically to the nanosecond, and agrees with `pos-capture decode`'s times; it reads a pcapng built by hand in microseconds as the .pcap it was made from. tcpdump 4.99 writes no pcapng, so a file libpcap itself wrote is not read;
  - the pcapng reader in the fuzz target (`tests/ppc_fuzz.c`), on whole files;
  - `ppc_expr_test`;
  - `ppc_export_test`;
  - the app test's part `evidence`.
- Wireshark and tshark are not installed on the build host. Their reading is **not** verified here.
- No unit is used.
