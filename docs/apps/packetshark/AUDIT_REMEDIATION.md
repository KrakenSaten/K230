# PacketShark: remediation of the independent audit of 2026-12-17

**Branch** `claude/packetshark-audit-remediation-8d537e`, pull request
[#239](https://github.com/KrakenSaten/K230/pull/239), against `master`
`f855baef`. **Status: host-tested; not run on a unit (see §6); not merged;
no owner acceptance yet.**

The audit itself (`PACKETSHARK_AUDIT_2026-12-17.md`, read-only, made on
`f855baef`) is not published here, by the owner's rule. Its finding IDs
(H1 to H4, M1 to M20, the LOW table and the suspected risks) are used below
so the two can be read side by side. No new feature was added.

Evidence words as in the rest of these pages: **host-tested** (run here or
by GitHub CI on x86), **hardware-tested** (on a unit), **owner-accepted**.

## 1. Owner decisions that bound this work (2026-12-17)

- **H1 (names in exports of a reopened HEADERS capture) is deferred**, as
  accepted technical debt. It is **not resolved**. The naming rule in exports
  still follows the way the replay reads the file (whole, `keep` FULL), so a
  reopened HEADERS capture's PORT neighbours can be named in its CSV and
  report. What changed is only that the export now *says* so (§2, H2).
  Workaround until it is fixed: do not hand out a CSV or report made from a
  *reopened* capture; export before closing the live capture.
  **Fixed on 2026-12-25, after 0.7.0** (host-tested): an export follows the
  capture's own mode, and HEADERS where no readable record says one
  ([EVIDENCE.md](EVIDENCE.md) §3). The rest of this page is as it was written.
- Unit A only, passive Ethernet, no promiscuous mode, no MIRROR or SPAN, no
  scanning, no firmware, no permanent install, no power cuts.
- Priorities: protocol correctness, diagnostic accuracy, data integrity,
  recorder reliability, performance, CI.

## 2. Remediation matrix

Classification: **C** confirmed defect, **P** probable defect, **R**
already resolved, **X** incorrect or unsupported, **I** improvement
opportunity, **D** deferred by owner decision. Every fix has a test that
fails on `f855baef`'s code and passes now, unless the row says otherwise.

| ID | Class | Outcome | Where | Test |
| --- | --- | --- | --- | --- |
| **H1** | C, **D** | **Deferred by the owner.** Naming unchanged; the privacy lines of the CSV and report now say a reopened capture is read whole and may name neighbours | `ppc_export.c` | none (deferred) |
| **H2** | C | **Fixed.** An export of a reopened capture or of a stretch opened from a recording takes mode, source and interface, capture filter, start, stop, duration, losses, counted-only and held from the record or journal (`struct ppc_export_orig`); what is not known is written *not known*. Every export says when it was exported; a reopened one when it was reopened. pcapng section text, IDB description, name and filter, ISB times and drop counts, CSV limits, report | `ppc_export.[ch]`, `ppc_reread.[ch]`, `pos_capture.c` | `ppc_export_test` H2 (9 checks, all fail before), `pos_capture_export_test.sh` H2 (HEADERS + times, IP AND ARP) |
| **H3** | C | **Fixed.** `ppc_timebase_pkt`: a live or generated packet stamped by the clock before a step, read after it, is placed by the clock before it (within 10 s of the step, only when that clock alone puts it between the latest packet and now); no packet is placed later than now. Replays keep their own stamps. Its wall time is the corrected clock's, like every other packet's, and a recording's files stay one clock each (a step still closes the file) | `ppc_stats.[ch]`, `pos_capture.c`, `ppc_source_synth.c` (`step=n,s,q`) | `ppc_stats_test` (8 of 33 fail before), `pos_capture_rec_test.sh` both directions with 5 queued frames |
| **H4** | C | **Fixed.** `.github/workflows/packetshark.yml`: engine (`make packetshark-test`, tcpdump present), privileged (libpcap, as root), sanitizers, app (the shell's app test). Each job prints its skips and fails on any `FAIL` line. Branch protection not changed (owner's) | workflow | CI itself (§5) |
| **M1** | C | **Fixed.** KEEP THE NEWEST gives back files until their bytes cover the reserve's shortfall plus the writer's queued bytes plus the last second's rate for the wait, then waits for the card; it used to give back one file per 2 s whatever its size | `ppc_rec.[ch]`, `pos_capture.c` | `ppc_rec_test` M1 (2 fail before) |
| **M2** | C | **Fixed.** A CSV text cell that begins with `= + - @` and is not a number is written with a leading `'` (OWASP); the header says so | `ppc_export.c` | `ppc_export_test` M2 |
| **M3** | P→C (code) | **Fixed.** SAVE passes over a name whose part files are still there | `pos_capture.c` | `pos_capture_record_test.sh` M3 |
| **M4** | C | **Partly fixed.** A file dated before 2025 (saved while the clock was unset) sorts first instead of falling off a full list. **Paging deferred**: a new control | `psk_saves.c` | `psk_xout_test` M4 |
| **M5** | Suspected | **Deferred.** Not reproduced; whether the kernel serves a failed write's pages from cache depends on the kernel and file system and has to be seen on the unit before a fix (`POSIX_FADV_DONTNEED` would also need the helper's call filter widened) | — | — |
| **M6** | C | **Fixed.** PVST+ originating-VLAN TLV at offset 36 for STP and RSTP, decoder and inspector. Verified against Wireshark `packet-bpdu.c` (`BPDU_PVST_TLV 36`, TLV type 0, length 2). The fixture had the same error and was corrected | `ppc_l2ctl.[ch]`, `ppc_dissect.c`, `tests/ppc_portframes.h` | `ppc_l2ctl_test` (3 fail before) |
| **M7** | C | **Fixed.** CDP 0x001a Power Available read (request id, management id, mW values) and shown as allocated; 0x0010 is the sender's Power Consumption, never an allocation (Wireshark `packet-cdp.c`). INSPECT names both | `ppc_l2ctl.c`, `ppc_dissect.c` | `ppc_l2ctl_test`, `ppc_port_test`, `psk_port_test` |
| **M8** | C | **Fixed.** Each spanning-tree sender's last root in a fixed 64-entry table; 4, 5 and 12 PVST VLANs each report every root change | `ppc_port.c` | `ppc_port_test` (2 fail before) |
| **M9** | C | **Fixed.** NO REPLY also 5 s after the first of at least 3 unanswered ARP requests, once, while the asking goes on | `ppc_net.[ch]` | `ppc_net_test` M9 |
| **M10** | C | **Fixed.** New untoned level NOT SEEN for nothing observed; NO FINDINGS instead of OK; on LIVE, NETWORK, the sheets and PORT. Two tests that expected OK for absence were corrected | `psk_model`, `psk_net`, `psk_live`, `psk_netview`, `psk_port` | `psk_model_test`, `psk_net_test`, `psk_port_test` |
| **M11** | C | **Fixed.** PORT's warnings and notes reach LIVE and the summary while no switch is heard | `psk_port.c` | `psk_port_test` (3 fail before) |
| **M12** | C | **Fixed.** Reorder window from the latest SYN, capped at 200 ms (Linux `TCP_RTO_MIN`); connect time still from the first SYN | `ppc_signals.[ch]` | `ppc_signals_test` |
| **M13** | C (code) | **Fixed.** A rise of the kernel or interface drop counters blinds the signals and the network intelligence as HOLD does; the counters are read just before anything waiting is judged. **Helper path code-reviewed only** (no generator can drop) | `pos_capture.c` | existing `ppc_signals`/`ppc_net` blind tests |
| **M14** | C | **Fixed.** A claim answering an RFC 5227 probe is not TWO MACS in a mark's evidence; the probe row is worded as NETWORK words it | `ppc_evid.c`, `psk_ev.c` | `ppc_evid_test`, `psk_ev_test` |
| **M15** | C | **Fixed.** A frame cut by the snap length (TRUNCATED) is not called malformed by the transport and application parsers; TCP analysis kept when the fixed header is there. The `truncated` fixture's expectation held the defect and was corrected | `ppc_decode.c` | `ppc_decode_test` (3 fail before), `truncated.expected` |
| **M16** | C | **Fixed.** Status 76, 126, 127 (IEEE 802.11-2020 Table 9-50) are steps of a WPA3 join | `psk_ev.c` | `psk_ev_test` |
| **M17** | C | **Fixed** within the contract: an AIR capture sends zero for the Ethernet classes (a beacon is never TCP). Adding a `medium` key would change the gateway contract: left to the owner | `psk_remote.c` | `psk_remote_test` |
| **M18** | C / P | **Partly fixed.** PACKETS: the 4 ms limit is held to the poll's own thread processor time (the wall time printed beside it). On GitHub's runners the worst poll took 1.8 to 3.8 ms of *processor* time over four runs, equal to its wall time: the poll's own work varies with the runner, so the margin is thin and the check can still fail there. The limit was not raised. Recorder: every wait for the recording's clock is a named check. The simulated clock is not yet stopped at set times (a larger change) | `psk_app.[ch]`, `packetshark_app_test.c` | CI app job |
| **M19** | C | **Deferred.** A battery notice before an eight-hour START is new wording on a new condition, and what Doors says of the battery waits for H-REC-5 (acceptance plan §8). Owner decision | — | — |
| **M20** | C | **Fixed.** `packetshark-san-test` builds and runs psk_air, psk_in, psk_xout, capture_priv, capture_tune; `packetshark-test` runs the join test | `Makefile` | CI sanitizers job |
| LOW: TCP header length that lies keeps its payload | C | **Fixed** (HEADERS keeps the fixed header only) | `ppc_decode.c` | `ppc_decode_test` |
| LOW: unknown DNS rcode reads "no error"; IGMPv3 false group | C | **Fixed** | `ppc_dissect.c` | `ppc_dissect_test` |
| LOW: helper accepts the promiscuous flag | C | **Deferred**: part E's test kit needs it; refusing it is amendment 8's decision | — | — |
| LOW: NOT MY SSH covers one IPv4 address | C | **Deferred**: a filter behaviour change; the file's wording to be corrected with it | — | — |
| LOW: a removed file can return after a power cut | P | **Deferred**: needs H-REC-6 (power cuts), not authorized here | — | — |
| LOW: AIR stale bytes, cut WPA2 beacon as WEP, "(success)", joins counted 4 times | P | **Deferred**: AIR is outside this Ethernet session; not reproduced | — | — |
| LOW: >2 GiB skipped in HOLD; FLOW initiator from SYN-ACK, ENDED after any reset, 250 peers shown as 117 | P/I | **Deferred**: FLOW semantics; each needs its own words | — | — |
| LOW: ARP failback wording; WHEN retry timing, ARP rate wrap; jumbo frames marked GRO; DEVICE scope IPv4 only | I | **Deferred** | — | — |
| LOW: status pages contradict each other | C | **Fixed** in STATUS.md and the acceptance plan | docs | — |
| §3.6 suspected (one-way mirror, `and`/`or` precedence, one damaged block, DHCP overload, WHEN verdicts) | Suspected | **Deferred**: unconfirmed; MIRROR not built; WHEN verdicts stay off | — | — |

## 3. What changed for a person using it

- An export of a reopened capture states HEADERS or FULL as it was
  captured, the times it was captured at, its filter and its losses; then
  when it was reopened and exported. Missing record: *not known*.
- Absence is NOT SEEN (untoned); a clean summary is NO FINDINGS, never a
  green OK.
- PORT: PVST+ VLANs read right; a CDP switch's power is no longer "none
  advertised"; root changes on trunks with many VLANs are reported; PORT's
  warnings show on LIVE while no switch is heard.
- NETWORK: a dead gateway is reported while the unit is still asking; a
  switch's ARP probe is not a duplicate address; a reply lost to a counted
  drop is not a "not answered" warning; a resent SYN no longer hides loss.
- A recording that starts just before NTP sets the clock keeps its packets
  in place; KEEP THE NEWEST protects the reserve during a burst.

## 4. Recorder budgets: recommendation

| Budget | Now | Evidence | Recommendation |
| --- | --- | --- | --- |
| Ordinary capture | 32 MiB | Unit A FULL at 8,000/s: 27,136 KiB (26.5 MiB), flat (H-REC-2) | **Keep**, provisional |
| Recording (helper + writer) | 36 MiB | Unit A one hour at 8,000/s: 31,508 KiB (30.8 MiB) at most, +128 KiB from minute 5; host worst case with every table full 34.9 MiB; after a card failure the helper may load a second history and the journal (up to ~18 MiB more, audit §4.3, code) | **Keep 36 MiB provisional; do not lower.** The proven margin on the worst case is ~1 MiB, not 5. This work adds ~2 KB (M8's root table) and some bytes; nothing that moves it. Measure the card-failure path (H-REC-7 with a full table) before making it final |
| Card reserve | 64 MiB | H-REC-4 passed on a 700 MB ext4 in a file; M1 showed the mechanism could fail whatever the number | **Keep 64 MiB provisional.** M1 is fixed now; repeat H-REC-4 (both parts) with this build before it is final |
| Writer queue | 2 MiB | 2.4 s at 8,000/s (111.3 B a packet); worst stall seen 1.4 s, a 2.6 s sync seen once | **Keep.** Losses past it are counted and named (correct behaviour); revisit only with H-REC-8 |

No budget was changed.

## 5. Validation

**Host (MinGW, with the audit's POSIX shim, on this Windows workstation;
WSL cannot start here: virtualization is disabled).** The engine and model
suites touched by this work, each before and after its fix: ppc_stats 33,
ppc_export 137, ppc_decode 43, ppc_dissect 33, ppc_l2ctl 120, ppc_port 97,
ppc_net, ppc_signals, ppc_evid, psk_model 92, psk_net 94, psk_port 96,
psk_ev 152, psk_summary, psk_flow 96, ppc_rec (the M1 part: the 11 failures
there are Windows file handling, identical on `f855baef`). The file-based
suites (pcapfile, pcapng, intel's replays, the helper's shell suites, the
app test) do not run on Windows: CI runs them.

**GitHub CI (Linux, ubuntu-24.04)**, final run on `04cfdcfa`
([50028966605](https://github.com/KrakenSaten/K230/actions/runs/50028966605)):
engine 4,007 checks, privileged (root, libpcap) 370, sanitizers 3,770, app
1,735; 0 failed. The engine job's root-only skips are what the privileged job
runs; the privileged job skips only the live-interface path (no interface on
a runner). Six runs before it found only test-timing defects (§9); no product
code changed after `8ae1e370`.

## 6. Unit A: not run

The owner authorized one consolidated session on Unit A over its Ethernet
cable (2026-12-17, twice). It has **not been possible yet**:

1. **No K230 build.** The established build host is this workstation's WSL
   (docs/BUILD_ENVIRONMENT.md: `Ubuntu-22.04`, user `dolby`, SDK checkout
   `/home/dolby/work/t-display-k230`, Xuantie toolchain in `/opt/toolchain`).
   The distribution is still registered (`wsl -l -v`: Ubuntu-22.04, version
   2, stopped) but does not start: `Wsl/Service/CreateInstance/CreateVm/HCS/
   HCS_E_SERVICE_NOT_AVAILABLE`, "cannot detect support for nested
   virtualization". The machine is a physical ASUS board; firmware
   virtualization is on and a hypervisor is present, but the Host Compute
   Service WSL 2 needs (`vmcompute`) is not installed. BUILD_ENVIRONMENT.md
   was recorded on Windows 10.0.26200; the machine now runs 10.0.26300 (last
   boot 2026-12-10), so the likely cause is the Windows upgrade dropping the
   Virtual Machine Platform feature (ASSUMED). Re-enabling it is an
   administrator change and a reboot: **the owner's approval is needed**
   (`wsl.exe --install --no-distribution`, as administrator, then reboot). The
   SDK, toolchain and Buildroot output inside the distribution's disk are not
   touched by that.
2. **Unit A's address is not known here.** Its last recorded addresses
   (172.16.5.208 on Wi-Fi, 192.168.10.157/.171 earlier) do not answer and it
   is not in this PC's neighbour table; no USB serial port is attached (only
   the board's COM1). The SSH key `~/.ssh/doors_unitA_ed25519` exists. No
   address was guessed. Later the same day the owner said the unit was on the
   network and had it searched: one ping to each address of the PC's own
   subnet (172.16.5.0/24, owner-approved for that one run), then the neighbour
   table read for Unit A's recorded MACs (wlan0 `88:3b:dc:b7:9e:c7`, eth0
   `00:e0:4c:3a:5e:d0`). Neither answered; the only K230 interfaces there were
   Unit B's (172.16.5.126 `88:3b:dc:b7:9e:d3`, 172.16.5.220
   `00:e0:4c:85:b5:68`), which were not contacted. Unit A is therefore on
   another network, or its interfaces changed (ASSUMED).

**Owner decision, 2026-12-17: continue without the unit.** This work closes
host- and CI-tested; the Unit A session (§8, H-REC-4 again) stays open for a
later session and is not claimed done anywhere.

Unit A's installed system and data were not touched.

### Handover: the build and the session, once 1 and 2 are settled

On the build host (WSL as `dolby`, clean PATH as BUILD_ENVIRONMENT.md says):

1. In the K230 checkout the SDK builds from, `git fetch` and check out this
   branch's head (the commit this page was last changed with, or newer);
   `git status` clean. Record `git rev-parse HEAD`.
2. Rebuild only the `pocketos` Buildroot package (platforms/k230/package/
   pocketos: it builds with `PACKETSHARK_PCAP=1`), not the image:
   `make -C <sdk output dir> pocketos-dirclean pocketos-rebuild` (the SDK's
   own make wrapper, as for the development images). Take from the target
   tree `usr/bin/doors-shell`, `usr/bin/pos-capture` and the `liblvgl.so*`
   it links.
3. Check: `file` says RISC-V 64 ELF for both; `riscv64-unknown-linux-gnu-
   readelf -d` lists only libraries the unit has (libc, libcjson, libpcap,
   libdrm, the kit's liblvgl); both report protocol 14; sha256 of each.
4. On Unit A, as on 2026-12-16 and as the NEON gate's kit scripts do
   (docs/hardware/NEON_THEME_GATE.md: `neon-start.sh`, `neon-restore.sh`): a
   kit folder under `/root`, the installed `S90doors-shell` stopped through
   its init script, the test shell started with `LD_LIBRARY_PATH=<kit>/lib`
   and `POCKETOS_CAPTURE_HELPER=<kit>/pos-capture`, and a restore script that
   brings the installed shell back with its hashes checked. Nothing in
   `/usr` is replaced.
5. Then §8's checklist, and **H-REC-4** as the acceptance plan describes it,
   on an ext4 image file of about 700 MB (never the root file system): 70 MiB
   free refused; with another file growing, the recording gives back its own
   files and ends with NO ROOM, the other file staying above 64 MiB free.

### 2026-12-21: §8 run on Unit B instead

WSL started again (item 1 above is gone). Unit A was still not here; the
owner had Unit B on USB (its CH342 UART0 is COM3, checked with a marker
written to `/dev/ttyS0`) and on the LAN with its cable (eth0 172.16.5.220,
100 Mb/s, port 7 of an HP-2530-48G), and said to build and test. §8 was run
on Unit B with merged master `0e01e139` (this work, PR #239).

**Build.** WSL, `git archive` of `0e01e139`, the shell cross-built with CMake
(the vendor toolchain file, the f398ecb sysroot, `POCKETOS_DISPLAY=drm`,
PacketShark ON) in a plain build and one with `POCKETOS_SHELL_TEST_HOOKS=1`
to drive it; `pos-capture` with `PACKETSHARK_PCAP=1` against libpcap 1.10.5.
Not the Buildroot package of the handover. Both RISC-V ELF; they need only
libraries the unit has. sha256: shell `d420659e…`, shell with hooks
`9ecf2324…`, `pos-capture` `d4ba4bc4…`. The helper says `hello 14 0.6.0
pcap`; the installed one says protocol 10.

**How it ran.** Kit in `/root/a8/kit-0e01e139` (`a.sh up|down`): the
installed shell stopped through `S90doors-shell`, the hooks shell and the
helper bind-mounted over `/usr/bin/doors-shell` and `/usr/bin/pos-capture`
(a reboot undoes that too), the installed hashes recorded first. Nothing in
`/usr` was written. Driven over SSH through the test hooks (`shell.tap`,
`shell.rotation`, screenshots); no finger touched the screen in this run.
The owner's finger test and the Wireshark check came later the same day
(below, "Afterwards").

| §8 | Result |
| --- | --- |
| 1 Build identity | PASS. Doors 0.5.0 d189c2c1 installed; test shell and helper as above, protocol 14 both; `/` 12.7 GB free; MemAvailable 917 MB; eth0 never PROMISC; dmesg clean |
| 2 Capture | PASS. START on eth0, LIVE counts rose, 0 dropped; a PACKETS row opened in INSPECT; HOLD (`125 HELD` in the summary, 1,603 + 125 = 1,728 counted) and RESUME; STOP. The six switch groups (STP, 802.1X, LLDP, two CDP, DHCPv6) were joined while capturing and **gone after STOP** |
| 3 NOT SEEN | PASS. DHCP and DNS said NOT SEEN, untoned, at 00:03 and still at 01:18 (no DHCPv4 server or unicast DNS query reached the port); ARP NO FINDINGS; TCP `! CHECK` for 5 retransmissions of this PC's SSH (the unit's asymmetric routing) |
| 4 PORT | PASS. LLDP: HP-2530-48G, port 7, VLAN 1, PoE class 0; no CDP on this switch, so the PoE allocation line was not exercised |
| 5 FLOW | PASS. Map, EXPAND, a flow selected, ALL ITS PACKETS opened 62 of 1,502 |
| 6 Evidence out (H2) | PASS on the unit. HEADERS capture under IP AND ARP, SAVE, close, reopened from CAPTURES, EXPORT pcapng and REPORT. The pcapng's section: `HEADERS`, `captured from 2026-12-21T05:18:44Z to …05:19:08Z`, `reopened …05:19:53Z`, `exported …05:20:23Z`, `capture filter: IP AND ARP`; no FULL anywhere; IDB filter `ip or ip6 or arp`; packet times are the capture's. The HTML report says the same, no script, no remote reference. Wireshark check done afterwards: PASS (below) |
| 7 Recorder | PASS. 250 MB, KEEP THE NEWEST, 2 min 2 s, a mark at 00:52, STOP; timeline, a KEPT stretch opened (203 packets), exported: `a recording opened again`, HEADERS, capture filter IP AND ARP. Helper + writer VmRSS at most 9.2 MiB (limit 36); no `pos-capture` left after leaving PacketShark |
| 8 Portrait and landscape, Large | PASS by the hooks: top row, capture controls, filter EXPRESSION, map and EXPAND, timeline and export sheet whole in both; every control hit when tapped at its own place. The owner's finger test afterwards: PASS (below) |

**Found on the unit:**

- **Reopened capture's flow PEAK was wrong; fixed the same day.** The same
  capture showed `PEAK 9.5 KBIT/S` live and `PEAK 70.0 KBIT/S` reopened:
  8.7 KB of flows × 8 in one second. The helper ticked FLOW on the wall
  clock's second, and a replay is read in well under one, so all of it
  landed in one tick (`ppc_flow_tick`). The fix: a replayed file's seconds
  are its frames' (`flow_follow_frame`, FLOW.md §2); the wall clock's tick
  is skipped for it. Test: `pos_capture_reopen_test.sh` "FLOW's peak is one
  second of the file" failed on `0e01e139` (23.5 Mbit/s reopened, 7.5
  live) and passes with the fix (7.5 and 7.5). On Unit B, the capture above
  reopened by the fixed helper: PEAK 9,520 bit/s (old helper 69,976). A
  recording's stretch opens through the same kind of source and is fixed
  with it. The recorder's timeline peak was never affected.
- **DHCP and DNS words disagree.** The protocol mix counts DHCPv6 as DHCP and
  mDNS/LLMNR as DNS (`app_class` in `ppc_decode.c`); the diagnosis counts
  DHCPv4 and unicast DNS only. On this LAN NETWORK said `DHCP 3%` and
  `No DHCP message has passed this interface` at the same time, the 3% being
  DHCPv6 Solicit and Information-request. Wording, LOW. *(Fixed 2026-12-25:
  NETWORK says `NO DHCPV4 SEEN YET · 82 DHCPV6`; the classes stay as DS §59.2
  has them.)*
- Cosmetic: after ALL ITS PACKETS the inspector kept the packet opened before,
  of another flow.

Not PacketShark: a rotation chosen in the shell's settings closes the open
app to Home (shell design); Unit B has the debug overlay on, which covers the
bottom of the portrait controls in screenshots.

**Afterwards, the same day.**

- **Finger test: PASS.** The owner tested PacketShark by finger on Unit B and
  reported it OK. By then Unit B ran the full master `0e01e139` (bench
  deploy from a Buildroot image of master; kit `/root/master-0e01e139`,
  RESTORE back to d189c2c1 with the R5 pair).
- **Wireshark check: PASS.** Checked with Wireshark 3.6.2's `tshark` and
  `capinfos` (Ubuntu 22.04's package, in WSL; the same file reader as
  Wireshark), on the saved capture, the export of it reopened, and the
  export of the recording's stretch:
  - all three open with no message (`tshark -r`, exit 0, nothing on stderr);
  - *Capture File Properties* (`capinfos`): first and last packet times are
    the capture's (05:18:44.091–05:19:08.740 UTC; 05:22:47.125–05:23:46.968
    UTC), not the reopening's;
  - the section comments are PacketShark's, as read above;
  - packet-level expert errors: only DHCPv6 Solicits from one device on the
    LAN, whose Client FQDN option (39) ends its one label with `0xA5 0x00`
    instead of a zero byte ("not a DNS record encoded"). The packets are
    whole (129 of 129 bytes) and identical in that field each time, and other
    hosts' DHCPv6 packets decode cleanly: the sender's encoding, not the
    capture (ASSUMED; not compared with a second capture).

**H-REC-4 again** (after M1): **PASS** on Unit B later the same day, on an
ext4 of 700 MB in a file ([PACKETSHARK_ACCEPTANCE.md](../../hardware/PACKETSHARK_ACCEPTANCE.md) §10.4).

**Left:** Unit A still not run.

**State left on Unit B.** Installed shell and helper back by hash
(`2b867d99…`, `68ba35a2…`, R5), no bind mount, landscape and Large as
before. The test files stay in `/root/Captures` (one capture with its
record, three exports, one recording); the kit stays in `/root/a8`.

## 7. Release readiness after this work

| Use | Before (audit) | Now |
| --- | --- | --- |
| Continued development | READY | READY |
| Internal professional troubleshooting | READY WITH CONDITIONS | READY WITH CONDITIONS: H1 still applies (do not hand out a CSV or report of a *reopened* capture); confirm PoE and root-bridge statements on the switch; USB power for long recordings |
| A new DOORS release | NOT READY | **NOT READY.** §8 passed on Unit B, with the owner's finger test and the Wireshark check (§6, "2026-12-21"). Left: H1 (deferred); the pulled cable (P2); power cuts (H-REC-6); the long run (H-REC-5); a managed switch (P4) before PORT is called supported; a booted image |
| Broader production use | NOT READY | NOT READY (as the audit says, plus the above) |

## 8. Manual acceptance checklist for the owner (short, in order)

Needs: WSL working (or the usual build machine), Unit A's address, the
cable on the owner's LAN. Run the shell and `pos-capture` of **one** build of
this branch beside the installed Doors, as on 2026-12-16; nothing flashed.

1. **Build identity.** `doors version`; sha256 of both binaries; `pos-capture
   --version` protocol equals the shell's (14). `df -k /`, `MemAvailable`,
   `ip link show eth0` (no PROMISC), `dmesg | tail`. Rollback: stop the test
   shell; the installed one was never replaced.
2. **Capture.** START on eth0, LIVE counts rise; PACKETS, a row opens in
   INSPECT; HOLD and RESUME; STOP. `cat /proc/net/dev_mcast` afterwards: no
   group left (P1, P2).
3. **NOT SEEN.** Before any DHCP or DNS is seen, the lines say NOT SEEN,
   untoned, never OK; after traffic, NO FINDINGS when nothing is wrong.
4. **PORT.** Whatever the LAN's switch says (or LISTENING). If it speaks
   CDP with PoE: the power tile shows the allocation, not NONE ADVERTISED.
5. **FLOW.** The map and EXPAND; select a flow; its packets open.
6. **EVIDENCE OUT, the H2 check.** A HEADERS capture under IP AND ARP; SAVE;
   close; reopen it from CAPTURES; EXPORT pcapng and REPORT. On a PC: the
   section says `HEADERS`, `captured from <the capture's times>`, `reopened
   …`, `exported …`, `capture filter: IP AND ARP`; never FULL. Wireshark
   opens it with no warning; *Statistics > Capture File Properties* shows the
   capture's start and end, not the reopening's.
7. **RECORDER, short.** Two to five minutes, KEEP THE NEWEST; a mark; STOP;
   open the timeline, open a KEPT stretch, export it: its section says
   `a recording opened again` and HEADERS. `VmRSS` of helper + writer under 36
   MiB; nothing left running after leaving PacketShark.
8. **Portrait and landscape**, text Large: the top row, capture controls,
   the filter EXPRESSION, the map and EXPAND, the timeline and the export
   sheet are whole and hit on the first tap.

Not part of this checklist: power cuts, the pulled cable, eight hours, a
managed switch, SPAN.

## 9. Journal

- 2026-12-17 07:20: baseline `f855baef`; audit found in a scratch workspace
  of the audit session (not in the repository); WSL down (virtualization
  off); Unit A not reachable from here.
- CI workflow first, to get a Linux test host (H4).
- H3, H2, M1, M2, M3, M4, M13, M15 here; M6–M8, M11 and M9, M10, M12, M14,
  M16 in two parallel sub-tasks on disjoint files, reviewed and committed
  here; then M17, M18, M20, the LOW inspector items, the CDP labels.
- CI found: a YAML line continuation that gave make a target with a leading
  space; the lint's pinned IDB line (H2 rewrote it); the `truncated`
  fixture's `[malformed]` DNS rows (M15).
- Closeout (same day): the run on `0146b710` (documentation only; the same
  code had passed on `8ae1e370`) failed two recorder checks. Both were the
  tests' timing, not the product: *killed mid-save* could kill after the
  save had ended (the attempt is now made again, at most three times, when
  the save said done first); *a mark's own moment* expected 900 packets of a
  stretch that the mark's early place (about 50 ms in, while the generator's
  clock runs fast) clipped to 5.05 s, all 505 of which were read (the floor
  now follows the stretch as clipped, and every packet the files hold in it
  must be read). Both pass on `336f6d51`. Two more of the same kind showed
  in the next runs and were corrected the same way, the assertions kept:
  the writer's report of a failed sync came after the story's last step
  under the sanitizers (it is now waited for, at most 5 s, and must still
  say IO); and the app test pressed BACK in the card-failed scenario when the
  timeline was not in front, so "Leave PacketShark?" covered what followed
  (BACK only from the timeline; LIVE with no sheet is checked). **CI on
  `04cfdcfa`: all four jobs green** (engine 4,007 checks, privileged 370,
  sanitizers 3,770, app 1,735; 0 failed).
- WSL found unable to start for want of the Host Compute Service, probably
  since the Windows upgrade; needs the owner (§6).
- Unit A searched on the PC's subnet at the owner's request (one ping per
  address, approved for one run): not there; Unit B's two interfaces were the
  only K230s seen. The owner decided to continue without the unit (§6).
- To resume: §6's two items, then its handover and §8.
- 2026-12-21: WSL works again. Unit B on USB and the cable; master
  `0e01e139` cross-built and run beside the installed shell; §8 1–8 passed
  by the test hooks; the reopened capture's flow PEAK found wrong and fixed
  (replay seconds follow the frames), checked on the unit; Unit B restored.
  Later: Unit B updated to the full master `0e01e139`; the owner's finger
  test PASS; the Wireshark check (tshark 3.6.2) PASS (§6, "2026-12-21").
