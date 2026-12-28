# PacketShark FLOW: traffic intelligence

Status: **released in Doors 0.7.0** (protocol 12, session record schema 4;
pull request #231). Known HTTP transfers were counted right on Unit A
(2026-12-16). FLOW needs no change to ADR-016: it reads the frames a
capture already has and keeps no more than the store does. Its visual design
is DS §59.15 (**accepted** 2026-12-15). SPAN, the mirror-port mode FLOW is built to grow
into, is designed in [SPAN.md](SPAN.md) and is **not** offered.

FLOW answers the questions a technician asks once the port is known:
- **who talks to whom, how much, how fast**;
- **over what**: protocol and the service a port is taken for;
- **since when**, and **is it still going**;
- **which packets prove it**.

## 1. What is observed, and what is inferred

| Statement | Kind | Why |
| --- | --- | --- |
| Addresses, ports, IP protocol, bytes and packets each way, first and last packet, TCP flags in order | **SEEN** | read from the frames |
| A flow's end that began it (the SYN's sender) | **SEEN** | TCP with its SYN in the capture |
| A flow's end that began it without a SYN (the first packet's sender, or the side on an ephemeral port) | **INFERRED** | the conversation may have begun before the capture |
| The service (HTTPS, DNS, …) | **INFERRED** | a port says what usually runs there, not what this flow carries |
| A name for an address | **INFERRED** | from a DNS answer this capture saw; another name may map to it too |
| The server name a TLS client asked for | **SEEN** | the client's own words, only when `Server names (TLS)` was chosen for the capture (ADR-016 amendment 16); Encrypted ClientHello may show a stand-in |
| Ended | **SEEN** for TCP FIN both ways or RST; **INFERRED** for idle flows (silent for 120 s) | |
| Counts are complete | **never claimed** | frames passed unseen (HOLD, shedding, kernel drops) mark a flow PARTIAL |

On a switch port without a mirror, a flow list holds this device's
conversations and other stations' broadcast and multicast. Other stations'
unicast is not seen here; every FLOW screen and the record say so.

## 2. The engine (`core/pocketpcap/ppc_flow.[ch]`)

All tables are fixed, in one allocation at START:

| Table | Size | Key |
| --- | --- | --- |
| Flows | 4,096 | IP version, protocol, the two addresses and ports (ordered, so both directions meet) |
| Series | 16 flows × 60 s × 2 directions | the busiest flows of the last seconds, chosen again each second |
| Talkers | 512 | an address |
| Services | `PPC_SVC_COUNT` | `enum ppc_flow_service` |
| Names | 256 | an address, from DNS A/AAAA answers |

- **Per frame:** one hash probe of at most 8 flows and one in the talkers.
  - A frame of no flow (ARP, LLDP, …) is counted as `non_ip`.
  - A later IP fragment counts to its address pair with no ports.
- **Eviction:** when room is needed, the ended or idle-longest flow goes, counted as `replaced`. The same holds for talkers.
- **Per second (`ppc_flow_tick`):**
  - each flow's last-second bytes become its rate;
  - the 16 flows with the most bytes in the last 10 s carry a series;
  - idle flows end.
  - The second is the wall clock's while a capture runs. A replayed file (a reopened capture, a recording's stretch) is read far faster than it was captured and has no clock but its frames', so its seconds are its frames': each boundary a frame passes is told before the frame goes in (`flow_follow_frame` in `pos_capture.c`). A quiet stretch is told second by second for 300 s, past every window, series and idle time, and the rest is one jump. Before 2026-12-21 the wall clock's second took a whole replay, so a reopened capture's rate and PEAK were every byte of the file as one second.
- **Evidence:** each flow keeps the packet numbers of its first and last packet, its SYN, SYN-ACK and FIN or RST, and the DNS answer that named it.
  - The view filter has a flow criterion (both ways), so PACKETS lists exactly a flow's packets.
  - `flowof` finds a stored packet's flow, so INSPECT leads to it.
- **Findings:** retransmissions and resets are counted to their flow from the record's findings. The diagnosis stays the diagnosis's (§4b of PACKETSHARK.md).

## 3. Protocol 12 (`core/pocketpcap/ppc_proto.h`, section FLOW)

- **`flow`:** the totals (`struct ppc_flow_totals`), once a second with `diag`, `net` and `port`, and on stop.
- **`flows <req> <sort> <l4> <scope> <state> <service> <host|-> <offset> <count>`:** a page of at most 24 flows.
  - The answer is `flows.begin` (matching total and offset), `flows.row` lines and `flows.end`.
  - It is asked once a second only while FLOWS or a flow's sheet shows.
- **`flow <req> <id>`:** one flow.
  - The answer is `flow.detail` and, when the flow is tracked, two `flow.series` lines (a→b, b→a), then `flow.end`.
  - If the flow is not in the table: `error noflow`.
- **`flowof <req> <seq>`:** answered by `flow.of <req> <seq> <id|0>`.
- **`talkers <req> <sort>`:** `talk.begin`, at most 16 `talk.row` lines, `talk.end`.
- **`services <req>`:** `svc.begin`, at most 16 `svc.row` lines, `svc.end`.
- **`view`** takes an optional ninth word, a flow id. The helper turns it into the filter's flow criterion and refuses an unknown id.

## 4. The record (schema version 4)

SAVE writes a `flows` object:
- the totals;
- the 32 flows with the most bytes: addresses, ports, protocol, service (as `inferred`), bytes and packets each way, first and last ms, state and flags, evidence references;
- the 16 top talkers;
- the services.

Addresses are written as the record already writes them. Names from DNS answers, and server names, are **not** written: no text from a packet (amendment 5). A reopened capture reads schemas 1 to 4.

## 5. The FLOWS tab (DS §59.15, proposed)

FLOWS is a tab of its own, between NETWORK and PACKETS:
- `LIVE · PORT · NETWORK · FLOWS · PACKETS`, keys 1 to 5;
- AIR has neither PORT nor FLOWS.

**The tab, top to bottom:**
- **TRAFFIC MAP:** the conversation map. Up to 8 addresses, the busiest, around this device (or around the busiest address when this device is not in the busiest flows). The lines are weighted by bytes and coloured by protocol; a tap on an address filters the list to it.
- **Three segments:** CONVERSATIONS, TALKERS and SERVICES, each a 56 px target.
- **CONVERSATIONS:**
  - one row per flow: `a ⇄ b · SERVICE`, then bytes, packets, rate, duration and state;
  - a hue bar by protocol;
  - sort and filter chips: BYTES, RATE, RECENT, LONGEST; ALL, TCP, UDP, MINE, ENDED.
- **TALKERS:** addresses ranked with in and out bars.
- **SERVICES:** a share bar per service, each labelled INFERRED.

**A flow's sheet:**
- the two ends with their roles (SEEN or INFERRED);
- the service (INFERRED, why) and the name (INFERRED, which answer);
- bytes and packets each way as two bars;
- the TCP timeline: SYN, SYN-ACK, handshake time, FIN or RST;
- the last minute's rate, when tracked;
- retransmissions and resets;
- the evidence (FIRST PACKET ›, LAST PACKET ›, ALL ITS PACKETS ›);
- what this port could see.

**Links between tabs:**
- LIVE has a FLOWS line, and the summary after STOP one too.
- A device on NETWORK leads to its flows.
- INSPECT leads to the packet's flow (`flowof`), and a flow leads back to its packets.
- PORT's ROUTERS tile leads to the flows of the router's address.

**Wide shape:** the map and the segments on the left, the list and the sheet on the right.

## 6. Performance

- **Host:**
  - the engine's cost per frame, measured by `tests/ppc_flow_bench.c`;
  - the helper at synthetic rates;
  - the app's poll with FLOWS showing at 8,000 pps.
- **None of it is a K230 figure.** The C908's decode and store were measured at about 5 to 8 times the host's cost (PACKETSHARK.md §9.2). Any device figure waits for H-ETH.
- **Memory:** the tables' bytes are reported by `ppc_flow_bytes()`. They stay inside ADR-016 rule 8's 32 MiB with the existing rings.
