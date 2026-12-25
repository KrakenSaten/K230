# PacketShark EVIDENCE OUT: portable, trustworthy evidence

Status: **released in Doors 0.7.0** (protocol 13, session record schema 5).
Run on Unit A (2026-12-16) and Unit B (2026-12-21), and its files read by
Wireshark 4.6.10 and 3.6.2 with no warning (H-WSK-1, H-WSK-2:
[PACKETSHARK_ACCEPTANCE.md](../../hardware/PACKETSHARK_ACCEPTANCE.md) §10). Its rules are ADR-016 amendment 9 (**accepted 2026-12-16**, [../../decisions/ADR-016-amendment-9-export.md](../../decisions/ADR-016-amendment-9-export.md)).

EVIDENCE OUT turns what a capture holds into evidence that can leave the
unit and be trusted: a standard file Wireshark and tcpdump open, the parts a
technician chose, and reports that keep ADVERTISED, SEEN and INFERRED apart.
Nothing is reconstructed, nothing is sent: a file is written in the captures
folder when a person asks, and leaves the unit the way saved captures always
have (SSH, the card).

## 1. PCAPNG (`core/pocketpcap/ppc_pcapng.[ch]`)

**Implemented** for SAVE (host-tested only; no unit has run it). Exports
(§3) write pcapng with the same blocks.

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

**Direction** is written where the source knew it: the decoder sets
`PPC_F_DIRKNOWN` from the packet socket's type (§2), so a live capture's
packets carry inbound or outbound, the synthetic source's own frames
outbound, and a packet whose direction was not known carries none.
Evidence a page names (`PacketShark: evidence · ...`) is written by
exports (§3), not by SAVE.

**Not done:** the diagnosis code as a comment (no core word list for it
yet; it stays in the record). `if_filter` is not written for NOT MY SSH:
its expression named the interface's address at START, which the helper
does not keep, so only the section comment names the preset.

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
| **Export filter** | an export | the scope; for SHOWN the display filter itself, the chips and the expression together, as the list is made with them; decides what is written |

The expression (`core/pocketpcap/ppc_expr.[ch]`), compiled in the helper into a bounded program (at most 32 terms, nesting 8):

```
expr  := or ;  or := and { "or" and } ;  and := not { ["and"] not } ;  not := ["not"] atom
atom  := "(" expr ")" | term
term  := [src|dst] host <ipv4|ipv6> | net <ipv4|ipv6>/<len> | [src|dst] mac <mac>
       | [src|dst] port <n> | portrange <n>-<m> | vlan <n> | in | out
       | <proto>  (tcp udp icmp icmp6 arp ip ip6 dns dhcp dhcp6 mdns ntp lldp cdp stp eapol other)
       | flow <id> | len <op> <n> (op: < <= > >= =) | len <n>-<m>
       | time <from>-<to>  (seconds since the first packet, decimals allowed)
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
| `time` | Seconds since the first packet (`rel_ns`; a live capture's first packet comes a moment after START, the marks' origin), `from <= t < to`, to the nanosecond. |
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

**On the wire** (protocol 13, `ppc_proto.h` and `ppc_proto.c`, section EVIDENCE OUT): `vexpr <view-id> <time|newest|len> <expr...|->`, answered `vexpr.ok <view-id> <canonical|->` or `vexpr.bad <view-id> <pos> <why>`. The expression is the rest of the line: spaces kept, never a tab or a control byte, at most 255 bytes. `xcount` and `export <req> <scope> <format> <table> <id> <from_ms> <to_ms> <arg|-> <expr...|->` are §3's.

## 3. Exports (`core/pocketpcap/ppc_export.[ch]`)

**Implemented** (host-tested only; no unit has run it). The engine is `core/pocketpcap/ppc_export.[ch]`; the helper's side is `cmd_xcount`, `cmd_export` and `export_step` in `tools/capture/pos_capture.c`.

An export is made from a **stopped or reopened** capture (a reopened one once its replay has ended), only when the app asks, by the helper, into the captures folder, with SAVE's durability. Never while capturing, holding or saving; one at a time; no SAVE while one is written. Anything else is answered `export.fail <req> state`.

**The engine** reads a const view of the helper's tables (`struct ppc_export_view`: the store and its pins, the counters, the timebase, findings, NETWORK, PORT, FLOW, the marks, AIR's tables, the mode, the medium, the interface, the capture filter, the saved or reopened file's name) and writes to one descriptor it is given. It allocates nothing (its buffers and tables are in `struct ppc_export`, which the helper keeps static: 285,728 bytes of BSS on the host, touched only when an export or a count runs), opens, renames and syncs no file, and reads no clock: the same tables give the same bytes, whatever the step's budget (tested). `ppc_export_count` answers `xcount`; `ppc_export_begin` resolves, counts and refuses what cannot be written before a byte is (badscope, empty, toolarge); `ppc_export_step(budget)` writes at most `budget` packets or rows; `ppc_export_finish` writes the end; `ppc_export_abort` forgets.

| Scope | Resolved to | Notes |
| --- | --- | --- |
| ALL | every packet held | as SAVE |
| SHOWN | the packet list's own filter, named by its view (`xs.id`) | every chip, a flow and the expression, matched by the list's own matcher (`ppc_filter_match_ex`), so the file's scope **is** what PACKETS shows; with the PINNED chip also the pinned packets that left the buffer, from their pins, as the list shows them. A view the helper no longer shows, or none: `view`, never another list and never a broader one. Nothing filtered: every packet (`SHOWN: no display filter`). An expression beside any scope: badscope |
| FLOW | `flow <id>` | a flow the table holds; none for AIR or without FLOW: badscope |
| DEVICE | `host <arg>`, else `mac <arg>` | neither: badscope |
| TIME | `time <from>-<to>`: from_ms .. to_ms are on START's clock, the marks' (a mark's two minutes), and the helper takes the first packet's lead off them, since `time` counts from the first packet (the lead is 0 for a replay, the generator or a reopened file) | to <= from: badscope; a window that ends before the first packet holds none (empty) |
| PINNED | the pins | as they were when the export began, those whose packet left the buffer too (the pin keeps the record and up to 4,096 bytes; one that kept fewer bytes than were stored is summary only) |
| FINDING `sig:<i>` | `finding <name>` | i the PPC_SIG_* bit index 0 to 5 (or the expression's name, `rst`); AIR: badscope |
| FINDING `net:<kind>:<seq>` | the packet the event's evidence names | kind a number (enum ppc_net_kind); the NETWORK page's `EVIDENCE · PACKET #<seq>`; an event the ring does not hold: badscope |
| FINDING `port:<kind>:<seq>` | the event's packet and the earlier one it is weighed against (`seq2`) | kind a number (enum ppc_port_kind); the PORT page's evidence |

**What `xcount` says:** the scope's packets held (`packets`), of them `whole` (bytes still in the buffer: what a packet file holds) and `summary_only` (whose bytes left, or were never stored), `expired` (a FINDING's named packets gone from the store; for `sig:` the finding's count less those held; **0 for every other scope**, whose files say instead that the packets that left the buffer were not checked against the scope), and `bytes`, the file's size at most (packet files: SAVE's overheads and the evidence comment; CSV and REPORT: their rows times a bound per row, the rows counted exactly). It writes nothing.

| Format | What it holds |
| --- | --- |
| PCAPNG | the scope's whole packets, `ppc_pcapng`; SHB comments: `EXPORT of <file>` (`(reopened)`, or `a capture that was not saved`), `scope: <words>`, `filter: <canonical expression>` (`none`, or `none: the packets the finding's evidence names`; SHOWN: its chips in words, `filter: diagnosis CONNECTION ATTEMPTS; protocol TCP; host 192.0.2.10`, then `filter, and the expression: <canonical expression>`), SAVE's sentences (mode, AIR's names, source, where losses are counted and where not, counted and not stored, HOLD, what left the buffer, capture filter), then `the scope was not checked against the packets that left the buffer` (scopes other than ALL and FINDING, when some left), `<n> packets this finding names left the buffer: not in this file`, `<n> packets of the scope had their bytes leave the buffer (summary only)`, `<n> packets had no bytes stored`, the privacy line, marks after the last packet. EPB comments: SAVE's (the gap before a packet, `of the scope` for scopes other than ALL; a mark; the findings, none in AIR) and `PacketShark: evidence · …` on the packets a FINDING or FLOW scope names: every packet of a FINDING (`evidence · FINDING CONNECTION RESET`, `evidence · NETWORK ADDRESS MOVED TO ANOTHER MAC`, `evidence · PORT … · THE EARLIER PACKET IT IS WEIGHED AGAINST`), a FLOW's evidence packets with their roles (`evidence · FLOW 9 · FIRST PACKET · SYN`, `· SYN-ACK`, `· END`, `· LAST PACKET`). The ISB as SAVE's, `isb_usrdeliv` the packets in this file. Under AIR HEADERS each network name in the packets is pseudonymised as SAVE does (`ppc_air_export`) |
| PCAP | the same packets, classic (`ppc_pcap_write_*`), no comments |
| CSV | one table (`xs.table`): FLOWS, TALKERS, DEVICES (AIR: access points and stations), FINDINGS, PORT, SERVICES (`5`, added after PORT), and a recording's HISTORY (`6`) and EVENTS (`7`) ([RECORDER.md](RECORDER.md) §6: the whole recording's, times from START); RFC 4180 (CRLF records, a field with `,` or `"` quoted, quotes doubled); a header row; every statement row a `kind` column (ADVERTISED, SEEN, INFERRED) and, where a row holds more than one statement, `service_kind`, `initiator_kind`, `state_kind`, `ipv4_kind`, `network_kind`; times as `*_t_s` (seconds since the first packet, to the µs) and `*_utc` (ISO 8601, empty while the clock was not set) |
| REPORT | one HTML file: inline CSS, no script, no external resource, no web font, every text escaped. Sections: the capture and its limits (source, medium, mode, start and stop in UTC, duration, frames seen and stored, losses counted and where they are not, HOLD, counted and not stored, what left the buffer, the capture filter); the scope and its counts; PORT (neighbours, bridges, 802.1X, VLANs, IPv6 routers and prefixes, DHCPv6 servers, events); NETWORK (devices, the first 64, DHCP servers, leases); FLOWS (the top 32 by bytes); talkers (the top 16); services; findings with the packet numbers they rest on and where each is (in the buffer, summary only, left the buffer); what the report leaves out and why. ADVERTISED, SEEN or INFERRED on every statement; the screens' titles for events; no verdict but the screens' `worth a look, not proof of a fault` |

**Rows in a scope.** ALL (and SHOWN without an expression) lists every table whole. Another scope lists the rows its packets still held touch: the flows they belong to (`flowof`), those flows' ends (talkers) and services, the devices that sent or received them, the findings and PORT rows whose evidence is one of them; a FLOW scope always keeps its flow, a FINDING scope its finding. The app asks CSV and REPORT for ALL only (§4).

**The CSV's leading lines.** Before the header, lines that start with `# ` say the table and the file it came from, the scope and filter, the limits (SAVE's sentences), what one interface sees, AIR's pseudonyms, the kinds' legend, the privacy rules, the time columns and the format. RFC 4180 has no comments: a strict reader must skip them (Python: drop the `# ` lines, then `csv.reader`, as `tests/pos_capture_export_test.sh` does); pandas reads the file with `comment='#'`; a spreadsheet shows them as rows above the table. No field PacketShark writes holds `#`; an infrastructure neighbour's own advertised text could, and pandas' `comment` would cut that field.

**Kinds.** A flow, a talker, a device, a VLAN and an event are SEEN; a service is INFERRED from its port (SEEN for ICMP and other IP); who began a flow SEEN (a SYN) or INFERRED; a flow's end SEEN (FIN both ways, a reset) or INFERRED (idle); a device's IPv4 and a DHCP server's, lease's and router's figures, a neighbour, a bridge, a router and a prefix ADVERTISED; a network event SEEN, but `DHCP DISCOVER NOT ANSWERED`, `DHCP REQUEST NOT ANSWERED`, `NO ARP REPLY` INFERRED and `VERY SHORT DHCP LEASE` ADVERTISED; PORT's events SEEN (as the PORT page); per-packet findings SEEN (reset, DNS failure, unreachable) or INFERRED (retransmission, the two unanswered).

**Names and durability.** `export-YYYYMMDD-HHMMSS-<scope>.<pcapng|pcap|csv|html>` in UTC (`-2`, `-3` … when taken; `export-NNNN-<scope>…` while the clock is not set; the scope's word lower case, `ppc_export_name_ok`). The free-space floor is the estimate plus 4 MiB (`nospace`, nothing written). The file is `.<name>.part`, made through the folder's descriptor by SAVE's `save_create` (`O_EXCL`, `O_NOFOLLOW`, 0600), written 1,024 packets or rows a turn with `export.run`, synced (`save_sync`), renamed without replacing (`save_publish`), the folder synced; a failure, `quit`, `discard`, a signal or the shell going removes the part. A part left by a helper killed outright is hidden and swept by a later START as SAVE's are (`part_name_ok` takes export names). Nothing of an export is logged but its counts.

**Privacy**, the session record's rules (amendments 5 and 7), in every format:

| Rule | How |
| --- | --- |
| No DNS name | a flow's and a talker's `name` is never read (lint) |
| No EAP identity | PORT keeps none (rule 43); 802.1X is written as counts and methods |
| No station identity text | a DHCP host name (`hosts[].name`, a lease's) is never read (lint) |
| Neighbours named only for infrastructure unless FULL | a neighbour's names, port id, description, management address only when it advertises an infrastructure capability or the capture kept FULL (rule 44), else `WITHHELD`; **also** a neighbour event's `a`/`b` (`THE NEIGHBOUR CHANGED`, `A NEIGHBOUR WITHDREW`, `MORE THAN ONE SWITCH`, `LLDP AND CDP NAME DIFFERENT VLANS`), which carry its port ids or names: `withheld` unless every neighbour heard from its MAC advertises an infrastructure capability (`ppc_port_event_names`, which the session record uses too) |
| AIR stations by pseudonym | the tables hold pseudonyms; an entry not in a pseudonym's form is withheld and counted; network names as the file has them (pseudonym under HEADERS, the name under FULL) |
| No text from a packet in a comment | pcapng comments are PacketShark's own words (tested: every comment starts `PacketShark: `, none names a DNS name, a host name, an identity) |
| A packet file holds what the store held | the store's bytes, HEADERS' minimisation included; under AIR HEADERS names pseudonymised |

**Size and time (host figures: the build host, x86-64 WSL, the synthetic source at 60,000 pps for 1.6 s, the store full; not a K230).** Timed from the `export` or `xcount` line written to its `export.done` or `xcount` read, through pipes by a small Python driver (2026-12-15, not committed); several runs each, alternating formats:

| Export of a stopped capture | Packets or rows | File | Time |
| --- | --- | --- | --- |
| ALL, PCAPNG, HEADERS | 65,536 packets | 6,363,072 B | 29, 29, 30, 36 ms |
| ALL, PCAP, HEADERS | 65,536 packets | 4,812,154 B | 59 to 64 ms |
| ALL, PCAPNG, HEADERS, the MIRROR fixture | 65,536 packets | 6,009,564 B | 26, 26 ms |
| ALL, PCAP, the same | 65,536 packets | 4,812,154 B | 67, 72 ms |
| ALL, PCAPNG, FULL (both rings full: 29,807 summary only, omitted) | 35,729 packets | 17,733,448 B | 57 to 97 ms |
| ALL, PCAP, FULL | 35,729 packets | 16,912,803 B | 91 to 95 ms |
| CSV FLOWS, a busy session (the MIRROR fixture) | 4,075 rows | 768,470 B | 57 to 61 ms |
| CSV TALKERS / DEVICES / FINDINGS / PORT / SERVICES, the same | 44 / 42 / 17 / 17 / 13 rows | 6,649 / 6,342 / 4,560 / 4,637 / 1,794 B | 5 to 13 ms each |
| REPORT, the same | 147 rows | 48,413 B | 30 to 33 ms |

| `xcount` over a full store (65,536 packets) | Time |
| --- | --- |
| ALL, PCAPNG (one pass) | 0.8 to 1.0 ms |
| an expression `tcp and port 443` (SHOWN as it was then) / DEVICE `192.0.2.10`, PCAPNG | 1.5 / 1.7 ms |
| ALL, CSV FLOWS (the flows' rows counted) | 19 to 20 ms |
| SHOWN `tcp`, CSV FLOWS (each packet's flow looked up, the talkers marked) | 46 to 48 ms |
| ALL / SHOWN `udp`, REPORT (every section's rows counted) | 24 to 26 / 50 ms |
| FULL, ALL, PCAPNG | 2.1 ms |

pcapng is quicker than classic pcap here for the reason SAVE's is (one write a block, against a record header and its bytes in two). A step of 1,024 rows of the FLOWS table costs about 15 ms on this host (its pages are sorted again for each 64 rows); `xcount` of a table or a report is the dearest answer the helper gives at once. With the decoder's 5 to 8 times the host's cost on the C908, a FLOWS table or a report's count could take a few hundred milliseconds on the unit, during which the helper does not answer: **not measured on the K230**.

**A reopened capture, or a stretch of a recording (audit 2026-12-17, H2).**
The replay reads such a file whole and from `saved`, but its exports describe
the capture as it was made, from its session record (a recording's: its
journal): HEADERS or FULL, the source and interface, the capture filter, when
it started and stopped, its duration, its losses, counted-only and HOLD. The
section adds `a saved capture reopened` (or `a recording opened again`),
`captured from … to …`, `reopened …` and, for every export, `exported …`; the
interface description, filter and statistics block follow the record. A figure
the record does not give is written *not known*, never a default.

**Its privacy level is the capture's own (audit H1, fixed after 0.7.0).** The
replay's way of reading decides nothing an export writes. For every format and
every scope:

| What the record or journal says | PORT neighbours (CSV, report) | AIR network names | Packets (pcapng, pcap) |
| --- | --- | --- | --- |
| FULL | named as the file names them | as heard | every byte the file holds |
| HEADERS | named only for infrastructure (rule 44) | the pseudonyms the file holds | every byte the file holds: HEADERS kept no payload |
| nothing: no record, a damaged, newer or another capture's record, or a mode that is none | as HEADERS | replaced by pseudonyms | cut to what HEADERS keeps |

In the last case the file says `mode not known: no readable record says it;
written as under HEADERS: no payload`, and the sheet `PAYLOAD LEFT OUT · NO
RECORD SAYS THAT THIS CAPTURE KEPT IT`. The saved capture itself is not
touched: whoever needs its payload copies that file. As under HEADERS always, a
packet file holds LLDP and CDP whole (rule 43), so the names a neighbour sent
are in its packets; the tables and the report are where rule 44 applies. Doors
0.7.0 and earlier do not have this fix.

**Interoperability (host).** The host's tcpdump 4.99.1 (libpcap 1.10.1) reads every pcapng and pcap export of `tests/pos_capture_export_test.sh` (nine scopes, AIR, a reopened capture) without a complaint and counts `whole` packets; the ALL export prints the same packets at the same nanosecond as SAVE's pcapng of the same capture, and its classic pcap the same again. Python's `csv` reads every CSV once the `# ` lines are dropped: one header, every row its width, as many rows as `export.done` says, a kind in its column. Python's HTML parser reads every report; none holds `<script`, `http://`, `https://`, `@import`, `url(`, a `src` or `href`, a DNS name or a DHCP host name. Wireshark is not on this host; it read the files elsewhere (§5).

## 4. CAPTURES, the EXPORT sheet and the ways to it

As built (UI design: DS §59.16, **accepted** 2026-12-16). Every word is in `apps/packetshark/psk_xout.c` (tested by `tests/psk_xout_test.c`); the listing is `psk_saves.c`; the screens are `ui/psk_captures.c` and `ui/psk_xsheet.c`.

**CAPTURES** is the captures folder's name, and the page's. "Evidence" already means the packet a statement rests on, and a mark's page; the workspace is not called that.
- **Where.** M8's saved-captures sheet grew into a face of LIVE, as a mark's evidence is: no new tab, the tabs, the state and the capture bar stay. It opens from setup's CAPTURES panel (`On this device`, the count and size of its files), from the summary after STOP (`CAPTURES ›` beside `EXPORT… ›`, and the RECORD line once saved), and from an export's outcome (`OPEN CAPTURES ›`). It is not offered while a capture runs; a capture that starts from under it, or a helper that ends, returns LIVE to LIVE. BACK, Back and the LIVE tab return to LIVE.
- **What it lists.** Captures (`capture-*.pcapng` once SAVE writes pcapng, `capture-*.pcap`) and exports (`export-<stamp>-<scope>.pcapng|pcap|csv|html`, `ppc_export_name_ok`), newest first, at most 16 (`THE NEWEST 16 OF 40 ARE LISTED` past that). The same rules as the saved captures: names the helper makes, single-name regular files, never a link; names, sizes and dates are read, never a byte of a file.
- **A row.** When (`TODAY · 15:30`, `YESTERDAY · 09:12`, `14 DEC 2026 · 09:12`, in the device's time zone; `CLOCK NOT SET WHEN IT WAS WRITTEN`) over what (`CAPTURE · PCAPNG · 1.2 MB · WITH ITS RECORD`, `… · NO RECORD BESIDE IT`; `EXPORT · FLOW · CSV · 12 KB`), a chevron. The head: `2 CAPTURES · 3 EXPORTS · 41.2 MB` and `34.2 GB FREE ON THIS DEVICE`. A switch `ALL · CAPTURES · EXPORTS` shows only where both kinds are in the folder. Under it, who can read the folder (SSH until a device password is set) and that nothing is sent.
- **A file's sheet.** A capture: its name, when, what, where it opens (`OPEN SHOWS IT HERE AGAIN, READ-ONLY · WIRESHARK OR TCPDUMP OPEN IT ON A COMPUTER`), how it leaves (`ONLY BY SSH OR THE CARD · NOTHING IS SENT`); OPEN (R5's reopen, the one primary), EXPORT… (reopen, then the EXPORT sheet with the whole capture), DELETE (DELETE's question, its record with it), CLOSE. A reopened capture on the screen may be replaced by another (its file stays); with a live capture in memory OPEN and EXPORT… wait (`A CAPTURE IS IN MEMORY · OPEN AND EXPORT AFTER NEW CAPTURE OR DISCARD`); the capture on the screen says `OPEN NOW` and is not deleted. An export: where it opens (PCAPNG and PCAP in Wireshark or tcpdump, REPORT in a web browser, CSV in a spreadsheet, on a computer), how it leaves, DELETE alone (`Delete this export?`: the export alone, the capture it was made from stays), CLOSE the primary.

**The EXPORT sheet**, over the app as the other sheets, for a **stopped or reopened capture only** (a reopened one once it has been read). While capturing no way to it is offered, as SAVE is not (rule 53): the ways appear when the capture stops. Top to bottom:
- **WHAT:** the scope in words, its detail, and in the warning tone why it cannot be asked for; a switch of chips: the entry's scope, PINNED beside SHOWN when pins exist, `WHOLE CAPTURE`.

| Way in | Scope | WHAT says |
| --- | --- | --- |
| The summary after STOP (`EXPORT… ›`) | ALL | `THE WHOLE CAPTURE` · `EVERY PACKET THE BUFFER HOLDS` |
| PACKETS of a stopped capture: the bar's first button `EXPORT…` (FILTER stays in the list's row) | SHOWN | `PACKETS SHOWN` · the list's filter in PACKETS' own words, the chips and then the expression: `REFUSED CONNECTIONS · TCP · HOST 192.0.2.10 · port 443`. The app names the list (its view), the helper exports by the filter the list is made with: the count is the list's. A list that is another by then: `! NOT COUNTED · THE PACKET LIST HAS CHANGED SINCE · CLOSE THIS AND EXPORT THE LIST AS IT IS NOW`, EXPORT dimmed. Nothing filtered: the whole capture |
| PACKETS with pins | PINNED | `PINNED PACKETS` · `4 PACKETS PINNED IN THIS CAPTURE` |
| A flow's sheet, EVIDENCE (`EXPORT…`) | FLOW | `FLOW 9` · `192.0.2.7:51514 ⇄ 198.51.100.4:443 · TCP` |
| A NETWORK device's sheet, last line | DEVICE | `DEVICE 192.0.2.7` · `ITS PACKETS, BOTH WAYS, ARP INCLUDED · MAC …` (by its MAC where it has no address) |
| A finding's sheet (NETWORK's events), last line | FINDING `net:<kind>:<seq>` | `FINDING` · the finding's title and address |
| A TO CHECK item's sheet (PORT's events), last line | FINDING `port:<kind>:<seq>` | likewise; its tables add PORT |
| PORT, the page's last slab | ALL, as REPORT | `THE WHOLE CAPTURE`; REPORT chosen; a CSV's table PORT |
| A mark's page (`EXPORT THESE 2 MINUTES…`) | TIME | `2 MINUTES AROUND MARK 2` · `02:12 TO 04:12 INTO THE CAPTURE` |
| CAPTURES, a capture's EXPORT… | ALL | `THE WHOLE CAPTURE` · `EVERY PACKET OF capture-….pcap` |

- **AS:** `PCAPNG` (the default; REPORT from PORT) · `PCAP` · `CSV` · `REPORT`, with what each is and where it opens. CSV adds TABLE with the tables the scope makes sense for: FLOW gives FLOWS and TALKERS; DEVICE gives DEVICES, FLOWS, TALKERS; FINDING gives FINDINGS (and PORT for PORT's); TIME gives FINDINGS and FLOWS; SHOWN and PINNED give FLOWS, TALKERS, DEVICES, FINDINGS; the whole capture all five; AIR DEVICES alone. **CSV and REPORT are session summaries:** the sheet asks for the whole capture (scope ALL) and says so (`THE WHOLE CAPTURE · A SESSION SUMMARY · ONE TABLE OF ITS FLOWS`; from a narrower entry `A CSV TABLE DESCRIBES THE WHOLE CAPTURE, NOT ONLY FLOW 9`).
- **WHAT IT HOLDS:** `xcount`, asked when the sheet opens and each time the scope, the format or the table changes the question: `312 PACKETS IN SCOPE`, `300 KEEP THEIR BYTES AND GO IN THE FILE`, `! 12 SUMMARY ONLY · THEIR BYTES LEFT THE BUFFER · NOT IN THE FILE`, `! 3 EXPIRED · GONE FROM THE BUFFER` (the warning tone only when not zero), `ABOUT 1.2 MB`; for CSV and REPORT `A SESSION SUMMARY OF THE WHOLE CAPTURE` and what it counts without reconstructing; `COUNTING WHAT IT WOULD HOLD…`; `! NOT COUNTED · ` and export.fail's code in words. Nothing in scope: `! NO PACKET OF THIS SCOPE IS HELD · NOTHING TO WRITE`, EXPORT dimmed.
- **PRIVACY:** HEADERS `HEADERS AND NETWORK PLUMBING ONLY, NO PAYLOAD`; FULL `! FULL · WHOLE PACKETS, INCLUDING PAYLOAD THAT MAY CONTAIN PASSWORDS OR PERSONAL DATA`; a reopened capture without its record `PAYLOAD LEFT OUT · …`; CSV and REPORT `NO DNS NAMES AND NO IDENTITIES` and `NEIGHBOURS ARE NAMED ONLY FOR INFRASTRUCTURE` (FULL: `AS THE FULL CAPTURE NAMES THEM`); AIR `NEARBY STATIONS ONLY BY PSEUDONYM`.
- **WHERE:** `CAPTURES ON THIS DEVICE · NOTHING IS SENT`, `IT LEAVES THIS DEVICE ONLY BY SSH OR THE CARD`.
- **EXPORT,** the one primary: `export`, then its progress (`WRITING · 1 024 OF 4 096`, the button `EXPORTING`), its file (`WRITTEN · export-….pcapng`, its size and count, `! 12 OF THE SCOPE LEFT OUT · SUMMARY ONLY OR EXPIRED · THE FILE SAYS SO` or `NOTHING OF THE SCOPE LEFT OUT`, and `OPEN CAPTURES ›`) or its refusal (`! NOT WRITTEN ·` and the code: nospace `NOT ENOUGH ROOM ON THE CARD FOR IT AND 4 MB TO SPARE`, io `THE CARD COULD NOT BE WRITTEN · NOTHING HALF WRITTEN IS KEPT`, empty `NO PACKET OF THIS SCOPE IS HELD`, toolarge `TOO LARGE FOR ONE FILE`, state `NOT NOW · AN EXPORT IS MADE FROM A STOPPED OR REOPENED CAPTURE, ONE AT A TIME`, badscope `THE HELPER DOES NOT TAKE THIS SCOPE`, view `THE PACKET LIST HAS CHANGED SINCE · CLOSE THIS AND EXPORT THE LIST AS IT IS NOW`). CLOSE leaves an export the helper is making to finish; its file is listed in CAPTURES when that is opened (a sheet opened again starts afresh).

**The display filter in words** (the filter sheet, `ui/psk_sheets.c`): an EXPRESSION field the system touch keyboard types into (tall shape; the keyboard base in the wide one), APPLY and CLEAR; `vexpr <view-id> <sort> <expr>` (`-` clears). vexpr.bad puts its reason under the field, `UNKNOWN WORD AT CHARACTER 9 · hots`, and the caret at that byte; the view stays as it was. vexpr.ok puts the canonical text in the field and in PACKETS' filter bar after the chips' words (`TCP · tcp and port 53`). SHOW applies the chips at once and closes when the expression's vexpr.ok comes. Quick terms from the context, each appended with `and`: INSPECT's packet (`host 192.0.2.10`, `mac …`, `port 53`, `vlan 20`, its protocol word, `finding`) and the flow the list is held to or the sheet shows (`flow 9`). A help line of the words. One block tells the three filters apart: CAPTURE FILTER (the preset in force, chosen at START; AIR has none; a reopened capture's was chosen when it was made), DISPLAY FILTER (what PACKETS shows), `EXPORT · PACKETS SHOWN` (uses the display filter). FILTER BY still replaces the chips, inside the expression. A way to packets (a finding, a flow's ALL ITS PACKETS, a protocol on LIVE) lets the expression go, and Back from it puts it back.

**SAVE** offers PCAPNG (the default, PacketShark's findings and marks as packet comments) or PCAP (classic, for old tools) on its sheet, and sends `save pcapng` or `save pcap`.

**What checks this section** (host only): `tests/psk_xout_test.c` (the words, the scopes and their specs, the sheet's choices, the listing and deleting on a folder the test fills; in `make packetshark-test`) and the app test's part `evidence` (`PACKETSHARK_ONLY=evidence`, both shapes, Small to Large: every way in and its scope, the sheet's words, the targets, nothing cut). Since the exports were merged (§3) the part runs on the helper's own answers: its counts reach the sheet (a reopened capture's three packets; the whole capture's, every packet held; a CSV table's; SHOWN's, FLOW's and DEVICE's), an EXPORT writes a real file whose name, packets and bytes the sheet says and CAPTURES lists, and two refusals the helper makes (badscope, empty) are said in their words. The progress line is checked only when the poll sees an export run: on the synthetic source a whole capture is written in a few turns of the helper's loop. The EXPRESSION runs on the helper's own `vexpr`. Not tried: the touch keyboard on a unit, any unit at all.

## 5. Validation

- **Host:**
  - `ppc_pcapng_test` (write, read back, every block and option, damaged files; done for §1);
  - interoperability (`tests/pos_capture_pcapng_test.sh`, done for SAVE): the host's tcpdump 4.99.1 / libpcap 1.10.1 reads every pcapng SAVE writes without a complaint, counts the same packets, prints the pcapng and the classic save of one capture identically to the nanosecond, and agrees with `pos-capture decode`'s times; it reads a pcapng built by hand in microseconds as the .pcap it was made from. tcpdump 4.99 writes no pcapng, so a file libpcap itself wrote is not read;
  - the pcapng reader in the fuzz target (`tests/ppc_fuzz.c`), on whole files;
  - `ppc_expr_test`;
  - `ppc_export_test` (done for §3): a capture in miniature, the synthetic source's frames and frames that carry a DNS answer's name, an EAP-Response/Identity, a phone's LLDP names and port ids and a switch whose name needs quoting: every scope's resolution and refusal, its counts against the store, pcapng and pcap read back by the library's readers, the comments, CSV quoting and HTML escaping, the privacy rules under HEADERS, FULL and AIR, the same bytes whatever the budget, EMPTY, a full disk (NOSPACE) and an unwritable descriptor (IO), the events' titles equal to the app's;
  - `tests/pos_capture_export_test.sh` (done for §3): every scope in every format and every CSV table through the helper, xcount against export.done, tcpdump and Python's csv and HTML parsers, the refusals (state while capturing, saving and exporting; badscope; empty; nospace at the floor and halfway; io when a sync fails), a capture that turned, AIR, a reopened capture, an export ended by a signal or killed outright;
  - the app test's part `evidence`, on the helper's own answers.
- Wireshark: **passed**. H-WSK-1 (files made on the host) and H-WSK-2 (a unit's files) with 4.6.10 on 2026-12-16, and a saved capture, the export of it reopened and a recording's stretch with `tshark` and `capinfos` 3.6.2 on 2026-12-21 ([PACKETSHARK_ACCEPTANCE.md](../../hardware/PACKETSHARK_ACCEPTANCE.md) §10.1, §10.4). It is not part of `make packetshark-test`: neither is installed on the build host.
- No unit is used.
