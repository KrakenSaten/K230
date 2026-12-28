# PacketShark R1: the session record and the session summary

**Status: R1.0 and R1.1 implemented, host-tested, and validated on Unit B on 2026-12-01 except Ethernet (no cable; §6.1).** Draft pull request. The persistence rules are ADR-016 amendment 5, accepted by the owner on 2026-12-01 ([../../decisions/ADR-016-amendment-5-session-record.md](../../decisions/ADR-016-amendment-5-session-record.md)). The pull request stays a draft until the hardware validation (§6).

A saved capture used to be a `.pcap` and nothing else. Everything PacketShark had worked out about it (how much of the traffic it saw, what the analyses found, the marks and what was seen around them, what it could not see) went with the helper when the app was left. R1 keeps that account:

- **R1.0, the session record.** SAVE writes, beside the capture, a JSON file of the same name: `capture-20261201-101500.pcap` and `capture-20261201-101500.json`. It is written by the capture helper, from the tables it already keeps, and only by SAVE.
- **R1.1, the session summary.** When a capture stops, LIVE opens with a SESSION SUMMARY panel: how long and why it stopped, how much was seen, who and what, the findings, the marks, the limits, and what SAVE writes or wrote. SAVE stays where it was, the capture bar's primary button.

Nothing else changed: the capture, its store, the analyses, the line protocol's existing lines, the screens' layout and SAVE's own behaviour are as they were. The protocol is 9: one new line, `record`.

## 1. Where it lives

| Part | What |
| --- | --- |
| `core/pocketpcap/ppc_report.[ch]` | The writer: a bounded JSON writer and the record's sections, from `ppc_stats`, `ppc_store`, `ppc_signals`, `ppc_net`, `ppc_evid`, `ppc_intel` and `ppc_air`. No allocation, no file, no clock, no socket (`tests/packetshark_lint.sh`). Linked into `pos-capture` only, never into the shell. |
| `tools/capture/pos_capture.c` | SAVE: picks a name free for both files, writes the capture as before, then builds the record, writes it under a part name, renames the capture, then the record; says `record` before `saved done`. |
| `core/pocketpcap/ppc_proto.[ch]` | Protocol 9: the `record` line; `ppc_record_name_of()` and `ppc_record_name_ok()`. |
| `apps/packetshark/psk_summary.[ch]` | The summary's lines, from the model (pure C, no LVGL). |
| `apps/packetshark/ui/psk_live.c` | The SESSION SUMMARY panel, first in LIVE's left column (the tall shape's top; the wide shape's left column). |
| `apps/packetshark/psk_saves.c` | Deleting a saved capture deletes its record too. |
| `apps/packetshark/ui/psk_sheets.c` | The save sheet says a summary goes beside the capture and what it never holds; the delete sheet says the record goes with it. |

## 2. Writing it

1. SAVE (a stopped capture, a confirmed sheet; ADR-016 rules 9 and 16, unchanged) picks a stem whose `.pcap` **and** `.json` are both free in the captures folder. It reserves room for the capture, the largest record (`PPC_REPORT_MAX`, 192 KiB) and the existing 4 MiB margin.
2. The capture is written as before, a batch a turn, as `.capture-X.pcap.part`, then synced and closed.
3. The record is built in two passes of the same writer over the same tables. The first pass lists every packet the record names. Those numbers are sorted, and one pass over the store finds each one's frame in the file, by the rule SAVE wrote the file by (a stored packet whose bytes are still in the buffer). The second pass writes the record with those frame numbers. If the two passes disagree, or the count of frames differs from what SAVE wrote, the record is refused (`refs`); it is never written with a wrong reference.
4. The record is written whole to `.capture-X.json.part` (`O_CREAT|O_EXCL|O_NOFOLLOW`, 0600, through the folder's descriptor, the same single function that creates the capture), synced and closed.
5. The capture's part is renamed to its name, then the record's, each with `renameat2(RENAME_NOREPLACE)` (R3): never over a file that appeared meanwhile (a taken capture name fails SAVE as `name`; a taken record name fails the record as `io`). Where the file system cannot, a rename after the name was seen free.
5a. The folder is synced (R3), so both names outlive a power cut. If that sync fails, SAVE fails (`io`) and what step 5 published is removed again: a failed save leaves nothing, as before.
6. The helper says `record done <bytes> <name>` (or `record fail 0 <code>`), then `saved done` as before.

**A record that cannot be written costs the capture nothing.** The capture is saved, the record's part is removed, and the app says why (`nospace`, `io`, `toolarge`, `refs`). A capture that cannot be written leaves neither file, as before.

**Interrupted.** `quit`, DISCARD or leaving the app mid-save removes both part files (`save_abort`). A helper killed outright (`kill -9`, a crash, a power cut) can leave part files; they are never listed or opened by the app, and a record never has a final name before its capture does (step 5's order).

**Crash consistency (R3).** What a crash can leave, by when it struck: parts only (before step 5); the capture under its name and the record's part (between the two renames: a capture without a record, as when the record fails); or both names, which step 5a makes durable. A visible file is always whole: each part is synced before it is renamed.

**Abandoned parts (R3).** Each START, before the privilege drop, removes part files a dead save left, through the folder's descriptor and only when all of these hold:

- the name is one SAVE makes for a part: `.` + a capture's or a record's name (`ppc_save_name_ok`, `ppc_record_name_ok`) + `.part`. A finished capture or record has no leading dot and no `.part`, so it is never a candidate;
- it is a regular file with one name, seen without following a link: never a symbolic link (nor what it points to), a folder, or a file with a second name elsewhere;
- it belongs to the capture identity, to root (saves before amendment 2) or to the helper's own user (the host tests); another user's file is left;
- nothing has written to it for 10 minutes. A save writes every turn of its helper's loop until it is whole, so a part another helper is still writing is never that old. A time in the future (a clock set back) keeps it;
- the name still names the file that was checked, just before it is removed.

The folder is synced after a removal. The log says how many were removed and how many were left, never a name. Under FULL such a part holds payload and network names; it now lives at most until the next START (and at least 10 minutes).

**The system call filter is unchanged.** The record is written with the calls SAVE already makes through the folder's descriptor (`openat`, `write`, `fsync`, `close`, `renameat`/`renameat2`, `unlinkat`, `fstatat`); the folder's `fsync` is the same call. The sweep of abandoned parts runs at START before the filter is installed. Sorting uses a small Shell sort of its own, not `qsort()`, which in glibc may call `sysinfo()`.

## 3. The schema (`doors.packetshark.session`, version 6)

Version 6 (AIR W2, ADR-016 amendment 17, accepted 2026-12-28): `air` gains `facts`; its access points gain `beacons_heard`, `beacons_due`, `says_busy_255` and `says_stations`; its channels gain `data_retries`, `says_busy_255` and `said_by`; the evidence counts gain `air_fact`. No key of version 5 changed its meaning.

Version 5 (EVIDENCE OUT, [EVIDENCE.md](EVIDENCE.md) §1; ADR-016 amendment 9, accepted 2026-12-16): SAVE writes pcapng by default and classic pcap when asked. `capture` gains `format` (`"pcapng"` or `"pcap"`, its last key); `session.capture_file` names the file with its extension; `session.capture_format` is `"pcapng-ethernet"` or `"pcapng-radiotap"` for a pcapng, as before for a classic file; `frame` is the packet's place in either file. No key of version 4 changed its meaning. A reopen takes a version 5 record only when its `format` is the file name's.

Version 4 (FLOW, [FLOW.md](FLOW.md) §4) adds `flows` (§3.10b) after `port`, and `privacy.flow_names`; no key of version 3 changed its meaning. Version 3 (PORT, ADR-016 amendment 7, accepted 2026-12-15) added `port` (§3.10a) and two `privacy` keys; no key of version 2 changed its meaning. A reopened capture reads versions 1 to 4 (1 to 5 on EVIDENCE OUT's branch).

One JSON object, compact (no whitespace), integers only, keys in a fixed order, ending in a newline. A key is never omitted: what is not known or does not apply is `null` (or an empty list). The same tables give the same bytes. A consumer reads `schema` and `schema_version` first; a later version may add keys, and changes a key's meaning only with a new version number.

### 3.1 Top level

| Key | Type | What |
| --- | --- | --- |
| `schema` | string | `"doors.packetshark.session"` |
| `schema_version` | integer | `2` (R3, accepted by the owner 2026-12-02; `1` before: the same keys without coverage's `loss_counted_at` and `losses_not_counted` and the limitation `losses_before_capture_not_counted`; no key changed its meaning) |
| `session` | object | §3.2 |
| `producer` | object | `program` (`"pos-capture"`), `version`, `build` (`null` when not a plain word), `protocol` (`9`) |
| `capture` | object | §3.3 |
| `packets` | object | §3.4 |
| `coverage` | object | §3.5 |
| `limitations` | array of strings | §3.6 |
| `findings` | array | §3.7 |
| `ethernet` | object or `null` | §3.8; `null` for AIR |
| `air` | object or `null` | §3.9; `null` for Ethernet |
| `marks` | object or `null` | §3.10; `null` when the evidence history could not start |
| `flows` | object or `null` | §3.10b (version 4), after `port`; `null` for AIR and without FLOW |
| `privacy` | object | §3.11 |

### 3.2 `session`

| Key | What |
| --- | --- |
| `id` | The session's identifier: the files' common stem, `capture-YYYYMMDD-HHMMSS[-N]` (UTC) or `capture-NNNN` without a clock |
| `capture_file`, `record_file` | The two names, without a folder |
| `capture_packets`, `capture_bytes` | Frames in the capture file and its size |
| `capture_format` | `"pcap-ethernet"` (link type 1) or `"pcap-radiotap"` (link type 127); version 5, for a pcapng: `"pcapng-ethernet"` or `"pcapng-radiotap"` |

### 3.3 `capture`

`medium` (`"ethernet"` or `"air"`), `source` (`"interface"`, or `"replay"` for a file or the synthetic source), `interface` (a plain name, else `null`), `gateway_ipv4` (this device's own default route on it at START, so that a reopened capture can be compared with a reference; absent without one, for AIR and in records before protocol 19), `link_mbit` (`null` when not known; always for Wi-Fi and AIR), `keep` (`"headers"` or `"full"`), `capture_filter` (`"all"`, `"ip"`, `"names"`, `"noself"`; a replay applies none: `"all"`), `promiscuous` (always `false` in this version), `limit_s` (`null`: no limit), `air_plan` (`{channels, width_mhz, dwell_ms}` or `null`), `clock_set`, `started_utc` and `stopped_utc` (ISO 8601 `Z`, `null` without a clock), `clock_steps`, `duration_ms`, `first_packet_ms` (the first packet, in ms since START: every `*_ms` in the record counts from START), `stopped_by` (`"user"`, `"limit"`, `"link"`, `"end"`, `"error"`), and since version 5 `format` (`"pcapng"` or `"pcap"`: the capture file's).

### 3.4 `packets`

`seen`, `stored`, `held` (passed during HOLD or SAVE, counted only), `counted_only` (shed: decoded and counted, not stored), `bytes`, `kernel_dropped`, `interface_dropped`; `by_class` (Ethernet: `tcp`, `udp`, `dns`, `dhcp`, `arp`, `icmp`, `ipv6`, `other`; AIR: `beacon`, `probe`, `management`, `control`, `data`, `protected`, `leave`, `other`), each `{packets, bytes}`; `buffer`: `first_packet`, `last_packet` (session packet numbers still in memory), `records_in_memory`, `records_expired` (packets whose summary left the buffer), `bytes_expired` (packets whose bytes left it, so the file does not hold them), `in_file`. Ethernet adds `finding_counts`: `retransmission`, `tcp_reset`, `dns_failure`, `unreachable`, `syn_unanswered`, `dns_no_reply`.

### 3.5 `coverage`

`frames_seen`, `frames_lost` (the drops the capture can count: its socket's ring, plus the interface's `rx_missed` and `rx_fifo` counters, which libpcap reads and which the unit's interfaces do not set), `loss_permille` (rounded up: a single lost frame is never 0), `losses_known` (`false` when the last reading of the drop counters failed; `true` says only that they were read), `loss_counted_at` (R3: `"capture_socket"`; `null` for a replay, which loses nothing it can count), `losses_not_counted` (R3: where a frame can be lost before the capture sees it, counted nowhere: `radio` (Wi-Fi and AIR), `mirror_source` (promiscuous, which this version does not offer), `nic`, `driver`, `bus`; empty for a replay). **No record says every frame was seen**: `frames_lost` 0 means no loss the capture could count. `counted_only`, `held`, `excluded_by_filter` (of `dns`, `dhcp`, `arp`, what the capture filter kept out), `not_analyzed` (`dns`, `dhcp`, `arp`, `tcp`, `air`, `marks`: analyses whose tables could not be allocated), `tables` (Ethernet: `devices_forgotten`, `network_events_lost`, `tcp_connections_replaced`, `dns_queries_unjudged`, `dhcp_requests_unjudged`; AIR: `access_points_unlisted`, `stations_unlisted`; both: `observation_history_incomplete`).

### 3.6 `limitations`

Words, in this order, each present only when it applies: `one_interface` (always), `replayed_source` or `switch_port_view` (Ethernet, not promiscuous: broadcast, multicast and this device's own traffic), `losses_before_capture_not_counted` (R3, every live interface: see `losses_not_counted`), `air_channel_hopping`, `air_stations_pseudonymous`, `air_network_names_pseudonymous` (HEADERS only), `air_no_conclusions`, `headers_only`, `capture_filter`, `frames_lost`, `losses_unknown`, `counted_only`, `held`, `packets_expired`, `bytes_expired`, `analysis_unavailable`, `tables_full`, `observation_history_incomplete`, `marks_replaced`, `clock_not_set`, `clock_stepped`. A consumer that does not know a word shows it as it is.

### 3.7 `findings`

What the capture's own analyses thought worth a look. Never an AIR verdict (ADR-016 amendment 4, rule 29): an AIR record's list is empty, and its facts stand under `air.facts` (§3.9).

| `source` | From | Keys |
| --- | --- | --- |
| `"network"` | The network intelligence's events (M12.1, §4c), warnings first | `kind` (`dhcp_second_server`, `dhcp_nak`, `dhcp_decline`, `dhcp_no_offer`, `dhcp_no_ack`, `dhcp_short_lease`, `arp_conflict`, `arp_duplicate`, `arp_moved`, `arp_router_moved`, `arp_no_reply`, `arp_sweep`, `arp_sender_mismatch`), `severity` (`"warning"`, `"note"`), `count`, `first_ms`, `last_ms`, `ipv4`, `ipv4_2`, `mac`, `mac_2`, `evidence` (the latest packet that showed it) |
| `"packets"` | The six findings marked on packets (M7, §4a) | `kind` (as `finding_counts`), `severity` `"observation"`, `count`, `evidence`: the first four packets in the buffer that carry it |

### 3.8 `ethernet`

- `diagnosis` (M11.1; `null` when its tables could not start): `dns` (queries, retries, answered, late, not answered, waiting at stop, answers without a query, unjudged, `messages_over_tcp` and `tcp_connections_not_followed` (protocol 18; absent in older records), the response codes, `answer_time_avg_us`, `answer_time_max_us`, `slowest_answer` reference), `tcp` (attempts, connected, handshakes timed, average and slowest handshake with its reference, refused, resets by kind, segments, retransmissions by kind, SYNs again, out of order, mid-stream, connections and one-way at stop), `times_blind`.
- `network` (M12.1; `null` when its tables could not start): `totals` (the 33 counts of `struct ppc_net_totals` by name), `devices` (`total`, `listed`, `items`: at most 64 by bytes sent then MAC: `mac`, `ipv4` (only from ARP or a DHCP ACK), `roles` (`this_device`, `router`, `dhcp_server`), `frames`, `bytes`, `first_ms`, `last_ms`; **no host name**), `dhcp_servers` (address, MAC, relayed, offers, ACKs, NAKs, lease, router, DNS, mask, first seen, `evidence`), `leases` (address, client MAC, server, lease, when, `evidence`; no host name).

### 3.9 `air`

- `totals`: the 22 figures of `struct ppc_air_totals` by name, the tuner's state as a word.
- `access_points` (`total`, `listed`, `items`: at most 64 by frames then BSSID): `bssid` (as sent), `ssid`: `{hidden, length, pseudonym}`, `security`, `channel`, `freq_mhz`, `ht`, `vht`, `beacon_interval_tu`, `rssi_last_dbm`/`rssi_min_dbm`/`rssi_max_dbm` (`null` not known), `beacons`, `probe_responses`, `frames`, `stations`, `leaves`, `first_ms`, `last_ms`; version 6: `beacons_heard` of `beacons_due` while the radio listened there (`0` due: not known), and what the access point says itself, `says_busy_255` (its channel's use, of 255) and `says_stations` (`null` when it says nothing).
- `stations` (at most 64 by frames then pseudonym): `pseudonym` (`0e:…`), `randomised`, `bssid` (the access point it was seen with, `null` none), `freq_mhz`, the three signal figures, `frames`, `bytes`, `probes`, `joins`, `leaves`, `first_ms`, `last_ms`.
- `channels` (every channel with frames or listening time, by frequency): `freq_mhz`, `channel`, `frames`, `bytes`, `beacons`, `management`, `data`, `airtime_us`, `dwell_ms`, `rssi_max_dbm`; version 6: `data_retries`, `says_busy_255` (the median of what its access points say, `null` none) and `said_by` (how many).
- `facts` (version 6; `listed`, `not_kept`, `items`: at most 64): what access points did, never a verdict (rule 114): `kind` (`same_name_other_security`, `changed_channel`, `changed_security`, `answers_for_several_names`), `bssid`, `other_bssid`, `ssid` for the first kind alone (as below, a pseudonym under HEADERS), `from` and `to` or `names_at_least`, `count`, `evidence`, `first_ms`, `last_ms`.

**A network's name is in the record as its capture file has it.** `ssid` is `{hidden, length, pseudonym, name}`. Under HEADERS, `pseudonym` is the session's pseudonym of the name, the same letters the HEADERS export writes into the `.pcap` (ADR-016 amendment 4, rule 26), so the record and the file agree on which frames share a network, and `name` is `null`. Under FULL, whose own confirmation keeps names in the `.pcap`, `name` is the name and `pseudonym` is `null` (ADR-016 amendment 5, rule 33, the owner's decision of 2026-12-01). A hidden network has `hidden: true`, `length: 0`, both `null`. A probe request's name is never in the record. (The pseudonym is made from the name as the table holds it, where a byte that is not printable ASCII is a `.`; for such a name the record's pseudonym can differ from the file's. Names of printable ASCII, the common case, match: `tests/pos_capture_record_test.sh` checks it.)

### 3.10 `marks`

`total` (marks set in the capture), `listed` (the eight newest, which the helper holds), `items`, each:

- `id`, `at_ms`, `at_utc`, `state` (what the capture was doing), `newest_packet` (reference);
- `loss_at_mark`: `kind` (`read_at_mark`, `counted_after`, `unknown`), `frames_lost`, `from_ms`, `to_ms` (§4d's edge);
- `windows`: two, `before` and `after`: `span_ms`, `watched_s`, `held_s`, `counted_only_s`, `losses_known`, `frames_lost`, `frames_lost_near_edge`, `losses_unknown_from_ms`, `flags` (`cut_start`, `cut_stop`, `open`, `history_gone`, `losses_record_incomplete`), `counts` (every kind of the medium, zeros included: Ethernet `dhcp_discover` … `dns_failure`; AIR `air_ap_new`, `air_station_new`, `air_join`, `air_leave`), `observations_not_listed`, `observations` (the rows the page shows, at most twelve: `kind`, `t_ms`, `evidence`, `flags` (`own`, `broadcast`, `reply_would_pass`, `routine`, `unpaired`, `ipv6`), `mac`, `ipv4`, `ipv4_2`, and by family `dhcp` `{xid, lease_s}`, `dns` `{id, rcode, answer_time_us}` or `air` `{freq_mhz, rssi_dbm, subtype, code}`);
- `when` (Ethernet; `null` for AIR): two pairs, `after_vs_before` and `before_vs_reference`, each `final` and `comparisons`: first `{metric: "seeing", windows: [reference, compared]}` (what each window watched, lost, and saw of this device), then one per metric (`dns_time`, `dns_answered`, `dns_failed`, `dhcp_discover`, `arp_request`): `quality`, `reason`, `notes`, `n`, `k`, `stat`, `undecided` (reference first), `evidence`. **No verdict**: WHEN is observation-only (§4e), and the record keeps it so.

### 3.10a `port` (version 3)

`null` for AIR and when PORT could not start. Otherwise ([PORT.md](PORT.md) §6):

- `memberships_tried`, `groups_joined` (`stp`, `pae`, `lldp`, `cdp`, `pvst`, `dhcpv6`): what the capture socket joined (rule 42);
- `totals`: LLDP, CDP, BPDUs and those with a topology change, EAPOL, EAP requests and failures, unparsed, tagged and untagged frames, RS, RA, NS, NA, DAD probes, DHCPv6 messages and exchanges, events lost, entries replaced, times unjudged;
- `neighbours` (at most 8): `protocol`, `primary`, `infrastructure`, `mac`, `capabilities`, `capabilities_enabled`, then **only for infrastructure, or when the capture kept FULL (rule 44)**: `system_name`, `chassis_id`, `port_id`, `port_description`, `system_description`, `platform`, `management_address`, `vlan_names`; otherwise `names: "withheld"`. Then `port_vlan`, `voice_vlan` `{vlan, priority, dscp}`, `power` `{advertised, pse, class, requested_dw, allocated_dw}` (what the switch advertises, never a measurement), `ttl_s`, `shutdown`, `expired`, `changed`, `frames`, `first_ms`, `last_ms`, `evidence`;
- `bridges` (at most 4): `bridge`, `root`, `root_cost`, `port_id`, `version`, `pvst`, `pvst_vlan`, `bpdus`, `topology_changes`, `first_ms`, `last_ms`, `evidence`;
- `dot1x` (`null` when no EAPOL was seen): counts by type and EAP code, `sent_by_this_device`, `methods_asked`, `authenticator`, `evidence`. Never an EAP identity;
- `vlans_seen` (at most 16): `vlan`, `frames`, `priorities_mask`, `advertised_mask`, `evidence`;
- `ipv6`: `routers` (address, MAC, `managed`, `other_config`, `router_lifetime_s`, `mtu`, `prefixes`, `dns`, `disagrees`, `advertisements`, `evidence`), `prefixes` (`prefix`, `length`, `on_link`, `autonomous`, `valid_s`, `preferred_s`, `routers`, `evidence`), `dhcpv6_servers` (`duid_type` and `duid_length` only, `address`, `mac`, `advertises`, `replies`, `dns`, `evidence`);
- `events` (at most 12): `kind`, `severity`, `count`, `first_ms`, `last_ms`, `a`, `b`, `mac`, `mac2`, `v1`, `v2`, `evidence`, `evidence_earlier`. The neighbour events (`neighbour_changed`, `neighbour_left`, `more_than_one_switch`, `vlan_advertisements_disagree`) carry a neighbour's port id, chassis or name in `a` and `b`: since EVIDENCE OUT these are written **only where rule 44 names that neighbour** (every neighbour heard from the event's MAC advertises an infrastructure capability, or the capture kept FULL), otherwise `"withheld"`, as the exports write them.

### 3.10b `flows` (version 4)

`null` for AIR and when FLOW could not start. Otherwise ([FLOW.md](FLOW.md) §4):

- `seen_here: "this_device_and_broadcast_multicast"`, `other_stations_unicast: "only_through_a_mirror_port"`, `counts: "as_seen_never_complete"`: what one interface sees, said every time;
- `totals`: `flows`, `active`, `ended`, `tcp`, `udp`, `icmp`, `other_ip`, `this_device`, `between_others`, `group`, `flows_replaced`, `hosts`, `hosts_replaced`, `services`, `bytes`, `packets`, `peak_bps`, `later_fragments`, `frames_in_no_flow`, `addresses_named` (a count; the names are not written), `times_unseen`;
- `top` `{by: "bytes", total, listed, items}` (at most 32, the most bytes first): `id`, `ip_version`, `l4`, `protocol`, `service` `{id, word, inferred: true}` (a port says what usually runs there, not what the flow carries), `a`, `a_port`, `b`, `b_port` (ports `null` without them), `initiator_kind` (`"seen"`: a sent the SYN; `"inferred"`: the first packet or the ephemeral port; `"unknown"`), `bytes_ab`, `bytes_ba`, `packets_ab`, `packets_ba`, `first_ms`, `last_ms`, `active_s`, `state` (`"active"`, `"ended"`), `ended_kind` (`"seen"`: FIN both ways or a reset; `"inferred"`: silent past 120 s; `null`), `tcp_state` (`syn_sent`, `syn_answered`, `open`, `closing`, `closed`, `reset`; `null` for other protocols), `flags` (`this_device`, `group`, `midstream`, `partial`, `retransmissions`, `reset`), `retransmissions`, `resets`, `handshake_us`, `peak_bps`, `evidence` `{first, last, syn, end}`;
- `talkers` `{total, listed, items}` (at most 16, by bytes): `address`, `this_device`, `group`, `bytes_out`, `bytes_in`, `packets_out`, `packets_in`, `flows`, `peers`, `first_ms`, `last_ms`. **No name**;
- `services` (every service seen, by bytes): `id`, `word`, `inferred: true`, `bytes`, `packets`, `flows`, `permille`.

No name a DNS answer gave is written anywhere (`privacy.flow_names: "withheld"`): the app shows them during the session, the record keeps addresses alone.

### 3.11 `privacy`

What the record leaves out, said in the record: `packet_text: "none"`, `host_names: "withheld"`, `network_names` (`"none"` for Ethernet, `"pseudonyms"` for AIR under HEADERS, `"names"` under FULL), `stations` (`"addresses"` or `"pseudonyms"`), `stations_withheld` (AIR entries that were not a pseudonym's form and were not written; 0 in every capture so far), since version 3 `neighbour_names` (`"infrastructure_only"`, or `"names"` under FULL) and `neighbour_names_withheld`, since version 4 `flow_names: "withheld"`, `verdicts: "none"`.

### 3.12 Evidence references

Every packet the record names is

```json
{"packet": 1204, "state": "in_file", "frame": 1102}
```

- `packet`: the session's packet number, as the app shows it (`PACKET 1 204`).
- `state`: `"in_file"` (the `.pcap` holds it, as frame `frame`, 1-based, the number Wireshark and tcpdump show), `"not_in_file"` (its summary was in memory at SAVE, its bytes had left the buffer, so the file does not hold it; `frame` is `null`), or `"expired"` (it had left the buffer before SAVE; its number is all that is left; `frame` is `null`).

A finding about a packet that has expired keeps its finding: what was seen was seen. Checked end to end: every reference agrees with the saved file, and when nothing expired each `in_file` frame is exactly the packet's place in the file (`tests/pos_capture_record_test.sh`).

### 3.13 Bounds

At most `PPC_REPORT_MAX` (192 KiB). The lists are bounded (64 devices, 32 events, 8 servers, 8 leases, 64 access points, 64 stations, 48 channels, 8 marks of 24 rows and 10 comparisons, 32 flows, 16 talkers). With every table full the record is 153 KB (Ethernet, FLOW's object 27 KB of it, leaving 40 KB for a full PORT) or 134 KB (AIR) (`tests/ppc_report_test.c`). Typical records: 12 to 40 KB. A record that would not fit is refused whole, never cut.

## 4. The summary after STOP (R1.1)

A panel, SESSION SUMMARY, first in LIVE's left column while the capture is stopped or being saved: the top of the tall shape, above TRAFFIC in the wide one. Its lines (`psk_summary.c`):

| Line | Example |
| --- | --- |
| DURATION | `04:13 · STOPPED BY YOU` |
| COVERAGE | `NO LOSS COUNTED · 48 417 PACKETS` (R3; `EVERY FRAME SEEN` before), or `! 312 LOST (0.7%) · 5 COUNTED ONLY · 300 HELD · …` (a loss in the warning colour) |
| SEEN | `14 DEVICES · 1 DHCP SERVER`; AIR `6 NETWORKS · 12 DEVICES BY PSEUDONYM` |
| FINDINGS | `! 2 TO CHECK · 1 NOTE · 41 IN PACKETS · TWO MACS CLAIM ONE ADDRESS · …` (the first two named, as the network overview names them; asked of the helper once when the capture stops); AIR `2 ABOUT ACCESS POINTS · 55 JOINS · 19 LEAVES` |
| MARKS | `2 MARKS · THE NEWEST AT 03:10`, or `NONE` |
| LIMITS | `SWITCH PORT VIEW · LOSS BEFORE CAPTURE NOT COUNTED · HEADERS ONLY · FILTER DNS AND DHCP · 1 204 LEFT THE BUFFER`; AIR `ONE CHANNEL AT A TIME · RADIO AND DRIVER LOSS NOT COUNTED · …`; a replay names no such place |
| RECORD | before SAVE `ON SAVE: THE CAPTURE (PCAPNG) AND THIS SUMMARY (JSON)` (`(PCAP)` before EVIDENCE OUT); after `capture-20261201-101500.json · 17.2 KB`; `! NOT WRITTEN: NOT ENOUGH FREE STORAGE · THE CAPTURE IS SAVED` |

The SAVE button, its sheet and its banner (`SAVED · n PACKETS · size · name`) are unchanged; the sheet adds one sentence about the record. No new screen, no new tab, no new button.

## 5. Tests (host)

| Suite | What |
| --- | --- |
| `tests/ppc_report_test.c` | A strict JSON parser (not the writer's); an empty capture; Ethernet through the real decoder, store, findings, network intelligence, evidence and WHEN, with a buffer small enough to expire; AIR under HEADERS and FULL through the real 802.11 decoder; determinism; references; no real station address, no network name, no host name, no verdict; a station that is not a pseudonym withheld; every table full fits; one byte short is refused and leaves nothing; names |
| `tests/pos_capture_record_test.sh` | `pos-capture` end to end: both files 0600, the `record` line before `saved done`, the record's counts against the file, every reference against the file, expiry, AIR HEADERS and FULL (the record's pseudonyms are the file's), an empty capture, `quit` and `kill -9` mid-save, a record that cannot be written (`nospace`, `io`, through the test build's switch), two saves. R3: a replay's loss scope; a failed sync of the capture, of the record and of the folder, and a disk filling while the capture is written (test build switches); the abandoned-part sweep (what it removes and the eight kinds of file it keeps); what a helper killed mid-save leaves, kept while recent and removed once abandoned; a crash between the two names |
| `tests/psk_summary_test.c` | Every line of the summary; the `record` line in the model; R3: no line says every frame, LIMITS names where a loss is not counted |
| `tests/pos_capture_priv_test.sh` | R3, as root: the sweep removes parts of the capture identity and of root, never another user's |
| `tests/ppc_proto_test.c` | The `record` line, the names |
| `tests/packetshark_app_test.c` | The panel after STOP and not before; the save sheet; two files after SAVE; the record named; DELETE removes both; AIR's summary |
| `tests/packetshark_lint.sh` | One function creates SAVE's files; renames through the folder's descriptor; the writer has no allocation, file, clock or socket, reads no host name or packet byte, reads a network name only for its pseudonym, writes no verdict, is in the helper alone; the test switch is in the test build alone |

## 6. Hardware validation plan (Unit B)

Nothing of R1 has run on a device. The plan, for the owner to schedule; it installs `pos-capture` and the shell together (protocol 9) with a rollback kit, as for every PacketShark change:

1. **Ethernet, eth0.** START, a minute of ordinary traffic, MARK, renew the DHCP lease on another device, STOP. The summary appears; its figures match LIVE's. SAVE. Both files in `/root/Captures`, owned by `pos-capture` (65532), 0600; the record opens in a JSON viewer; `capture_packets` equals `tcpdump -r … | wc -l`; three `in_file` references, opened in Wireshark by frame number, are the packets the app showed.
2. **Wi-Fi, wlan0 (managed).** The same, shorter.
3. **AIR, the RTL8822BU on its gate plan, HEADERS.** START (confirmation), STOP, SAVE. `grep` the record for the lab network's name and for the owner's phone's real MAC: neither is there; the record's pseudonym for the lab network is in the `.pcap` (`strings`).
4. **AIR, FULL.** As 3, except that the record names the lab network as the FULL `.pcap` does (`ssid.name`), and still holds no real station address and no probed name.
5. **Filter.** `Seccomp: 2` throughout; no `FILTERED (SIG 31)`; `dmesg` has no audit record for the helper.
6. **A full folder.** On the unit, `fallocate` a file in `/root` until less than the reserve is free: SAVE refuses with NOT ENOUGH FREE STORAGE, and nothing is left.
7. **Delete.** From the saved captures' sheet: both files go.
8. **Cost.** The record's build time on the unit (the log's timestamps around `session record of`), with a full buffer; the summary panel's paint in `worst_poll_us`.
9. **Both shapes and Large text.** The summary in portrait and landscape, at text size Large, photographed.

Unit A was not touched.

### 6.1 Results on Unit B (2026-12-01, 14:16 to 14:44 UTC)

Unit B ran the R1 shell and `pos-capture` for this run. They are installed over the AIR W1 kit `1c0e3a09` by `kit-d66dd991`, then `kit-24e0e5f5` after the fix below. Its rollback, `RESTORE.sh`, puts the AIR pair back and was exercised once (d66dd991 → 1c0e3a09 → 24e0e5f5). The unit runs Doors 0.5.0 on kernel 6.6.36 at text size Large, landscape. The UI was driven by a test-hooks shell bind-mounted for the run and unmounted afterwards. The records were checked off the unit against their `.pcap` (frame count, size, every reference, and the decoded frame each finding points at).

| Step | Result |
| --- | --- |
| 1. Ethernet, eth0 | **Not run, skipped by the owner** (2026-12-01): eth0 had no carrier. The same SAVE and record paths passed on managed Wi-Fi, which captures through the same Ethernet-framed decoder |
| 2. Wi-Fi, wlan0 (managed) | **PASS.** A 38 s capture with a mark, then STOP: the summary showed 306 packets, every frame seen, 24 devices, 13 findings in packets and 1 mark. SAVE wrote `capture-…141815.pcap` and `.json`, both `65532:65532` 0600. tcpdump reads 306 frames, which matches `capture_packets`; the size matches too. All 56 references are `in_file` at their exact frame. The `dns_failure` evidence decodes to the NXDOMAIN answers for the `r1-test-1.invalid` queries made from the unit, and the mark's rows to ARP requests. The record holds none of the queried names |
| 3. AIR, HEADERS | **PASS.** 32 s on the 2.4 + 5 GHz survey plan, with a mark: 10,500 frames, 109 networks and 56 devices by pseudonym, no finding drawn. The record holds neither "JPC" (the network the unit is joined to) nor the unit's own real wlan0 and wlan1 MACs. All 48 network pseudonyms it lists are found in the saved `.pcap`, and so are its 64 BSSIDs and 56 station pseudonyms. All 25 references are consistent |
| 4. AIR, FULL | **PASS.** The FULL confirmation was taken and the save sheet says the summary holds network names. 6,338 frames. The record names "JPC" and 46 other networks as the FULL `.pcap` does (`ssid.name`, `network_names: "names"`), still with no real station MAC. All 39 station pseudonyms and 64 BSSIDs are in the file |
| 5. Filter | **PASS.** In every capture the helper was uid 65532 with no capabilities, `NoNewPrivs: 1`, `Seccomp: 2`. The AIR tuner had `CAP_NET_ADMIN` alone and `Seccomp: 2`. `dmesg` holds no `type=1326` audit record, and no capture ended `FILTERED` |
| 6. A full folder | **PASS.** `fallocate` left 2 MiB available to non-root. SAVE was refused with "! NOT SAVED · NOT ENOUGH FREE STORAGE"; no file and no part file were written. The fill was removed afterwards |
| 7. Delete | **PASS.** The saved list shows the captures alone (no `.json`). The delete sheet names the record, and DELETE removed each `.pcap` with its `.json`. All four test captures were deleted this way; the folder is empty |
| 8. Cost | SAVE, capture and record together: 43 ms for 306 packets, 173 ms for 6,338, 226 ms for 10,500 (the log's timestamps around `saving` and `saved`). Records were 16.5 KB (Wi-Fi), 46.2 KB (AIR HEADERS) and 35.8 KB (AIR FULL). The record's own share is not logged apart. A full 65,536-packet buffer was not measured |
| 9. Shapes and text size | **PASS after a fix.** At Large, the unit's setting, COVERAGE and FINDINGS outgrew the fixed caption column, so their lines started further right, and the RECORD line broke `.JSON` at its dot. Fixed in `24e0e5f5`: the captions now take the widest caption's width at the size in force (checked by the app test), and the line reads `(PCAP)` and `(JSON)`. Re-shot on the unit in landscape and portrait at Large; Small was already aligned. Rotation and text size were put back as they were (landscape, Large) |

![The summary on Unit B, landscape, text size Large](r1-summary-landscape-large-unit-b.png)
![The summary on Unit B, portrait, text size Large](r1-summary-portrait-large-unit-b.png)
![An AIR capture's summary on Unit B (HEADERS), before the caption fix](r1-summary-air-unit-b.png)
![Landscape at text size Small (before the RECORD wording fix)](r1-summary-landscape-small-unit-b.png)

## 7. Open items

- **ADR-016 amendment 5** was accepted by the owner on 2026-12-01: FULL records name networks; no DHCP host names; no checksum of the `.pcap` for now (a later, separately reviewed step).
- A capture killed outright mid-save can leave part files; since R3 the next START removes them once abandoned (§2). Until then they stay: a unit where PacketShark is never started again keeps them.
- No consumer reads the record yet: the companion and a desktop viewer are later work.
