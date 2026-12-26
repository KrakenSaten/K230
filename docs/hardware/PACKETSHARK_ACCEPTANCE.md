# PacketShark: the hardware acceptance plan

**Status: PARTLY RUN, on Units A, B and C, 2026-12-16 to 2026-12-25, on the
owner's authorization.** Part A, most of B and all of C are done; results and
what is left are in §10. Not run: eight hours and battery, a managed switch (D)
and SPAN (E, not authorized).

It puts every check that waits for PORT, FLOW, EVIDENCE OUT, RECORDER and
MIRROR in one order, each done once. Where a gate page defines a check already,
its number is used here and its procedure stays there:

- [PACKETSHARK_PORT_GATE.md](PACKETSHARK_PORT_GATE.md): H-PORT, P1 to P16;
- [PACKETSHARK_R2_GATE.md](PACKETSHARK_R2_GATE.md): H-ETH-1, H-ETH-2,
  H-PROMISC, H-SPAN;
- [PACKETSHARK_SPAN_GATE.md](PACKETSHARK_SPAN_GATE.md): what stops the switch
  session, and what its results decide.

The checks this page adds are H-REC (RECORDER), H-WSK (Wireshark) and H-UI
(hands and eyes).

## 1. The five parts

| Part | What it needs beside the unit | Checks |
| --- | --- | --- |
| **A. No unit** | a PC with Wireshark | H-WSK-1 |
| **B. Ordinary operation** | a spare card, the keyboard base (its battery gauge), a cable to the owner's own network | P1 to P3, P9 to P11, H-REC-1 to H-REC-5, H-WSK-2, H-UI-1 to H-UI-3, P15 |
| **C. Recordings interrupted on purpose** | as B, on synthetic traffic, no network | H-REC-6, H-REC-7 |
| **D. An authorized test network** | a managed switch the owner administers; a PC as traffic source on an isolated link | P4 to P8, P12 to P14, H-ETH-1, H-ETH-2, H-REC-8 |
| **E. SPAN** | D's switch with a mirror port, two PCs, and a test kit of `pos-capture` that asks for promiscuous mode | H-PROMISC, H-SPAN |

A needs nothing but the PC and can be done first, at any time. B and C are one
session on one card. D and E are one session with one switch. **RECORDER, FLOW
and EVIDENCE OUT can be accepted on A, B and C alone**; PORT needs D; MIRROR
needs D and E, and its own approval.

```
A ─────────────────────────────► EVIDENCE OUT and RECORDER: the files
0 ─► B1 (P1–P3) ─► B2 ─► B3 ─► C ─► RECORDER, FLOW: the unit
          │
          └──► D (P4–P14, H-ETH) ─► PORT
                     │
                     └──► E (H-PROMISC ─► H-SPAN) ─► MIRROR may be decided
```

P1 to P3 stand first in both sessions' way: if a multicast group or a mode
stays on the interface after PacketShark has let go of it, everything after
stops (ADR-016 rule 42).

## 2. Step 0: before anything (once)

| | |
| --- | --- |
| Approval | The owner names the unit, the image, the day and the parts to run. An approval of one part is not one of the next |
| Image | **A new development image of master.** None of the four that are kept (PORT `3af45385`, FLOW `6e539b5a`, EVIDENCE OUT `4f5e2858`, RECORDER `fa96a7eb`) has RECORDER as it was accepted: the power key's refusal and the confined `ftruncate` came after `fa96a7eb`. They stay as records and for going back |
| Card | A spare one. The unit's own card is taken out and kept as it is: that is the rollback, and no kit is needed |
| **Expand storage** | System > OVERVIEW > Expand storage, before B2. The image's root is about 600 MB with 80 to 160 MB free on the units so far; a recording of the first choice (1 GB) does not fit on that |
| Base state, written down | `doors version`; sha256 of `doors-shell` and `pos-capture`; `df -k /`; `MemAvailable`; `ip link show eth0`; `dmesg \| tail` |
| Power | Know how power is cut on this setup: USB out and the base's switch off. A press of the power key is not a power cut |

**Rules for all of it.** Counts, rates, times and words on the screen are
written down. Nothing captured from a real network leaves the unit unless the
owner asks; synthetic recordings may. The unit sends nothing for PacketShark.
The card is never pulled while the unit runs: it holds the system. A helper
killed by its filter (SIGSYS), a kernel oops or an interface left in another
state than it was stops the session. A result is VERIFIED for the unit and
image it was seen on, and for no other.

**Synthetic traffic** is the shipped helper's own (`--source synth:RATE:SEED`),
run on the unit as H-PERSIST ran it (PACKETSHARK.md §9.21), from the console or
with the shell started on the test card with `POCKETOS_CAPTURE_SOURCE` set. It
has no interface and no kernel ring: it says what the card, the memory and the
processor can take, and nothing of drops on a live interface.

## 3. Part A: without a unit

| ID | Priority | Procedure | Passes when | Evidence |
| --- | --- | --- | --- | --- |
| **H-WSK-1** Wireshark reads the files | **1** | On a PC with Wireshark (the owner installs it, or says so: none is on the build host). Files made on the build host from synthetic traffic: a SAVE as pcapng and as pcap; an export of each scope as pcapng; a recording's segments, one by one and merged with `mergecap`; a stretch exported from a recording; a segment salvaged after an interruption | Every file opens with no warning of a damaged or cut file; the packet count is PacketShark's; times agree to the microsecond; the section's text, the packet comments and the interface's name are shown; a gap in a recording shows in the packet IDs; no expert error that a capture by tcpdump of the same frames does not give | Wireshark's version; a table of file, count, first and last time, warnings; two pictures (a comment, a gap) |

## 4. Part B: ordinary operation

### B1. The interface and the processes (first, and it can stop everything)

The unit on any port of the owner's network. No switch setting is needed.

| ID | Priority | Procedure | Passes when | Evidence |
| --- | --- | --- | --- | --- |
| **P1** memberships | **1** | PORT gate | PORT gate | `/proc/net/dev_mcast` before, during |
| **P2** gone after every ending | **1** | PORT gate (STOP, DISCARD, LEAVE, `kill -9`, cable out; five each). **Two of the five with a recording running** | PORT gate. Also: after `kill -9` of the helper the recording is closed by its writer, says the helper stopped, and no process is left | `dev_mcast` and flags after each |
| **P3** confinement | **1** | PORT gate, **of both processes of a recording**: helper and writer | Both: uid and gid 65532, every capability set 0, `NoNewPrivs 1`, `Seccomp 2`; the writer has no socket and a network namespace of its own | `/proc/<pid>/status` and `fd` of both |
| **P9, P10, P11** | 3 | PORT gate | PORT gate | words on the screen |

### B2. The card, the memory and the history (synthetic traffic)

One recording does three jobs. 8,000 packets a second write about 3.6 GB an
hour on the build host (worked out), so 1 GB turns over several times.

| ID | Priority | Procedure | Passes when | Evidence |
| --- | --- | --- | --- | --- |
| **H-REC-1** storage throughput and latency | **1** | Ten minutes at 1,000 packets a second, then one hour at 8,000, 1 GB, KEEP THE NEWEST. Before and after: `/proc/diskstats`; afterwards the log's `queue at most` and `refused` | 1,000: no packet not written, the queue never over 1 MiB of its 2. 8,000: the capture is untouched (nothing only counted, the app never ends the helper), and **every** packet not written is counted and named as a gap. How many that is, is a result and not a failure. The longest stall of the card is the queue's most divided by the bytes a second | the `rec` lines, `diskstats`, the log lines; bytes a packet on the card against the sheet's 130 |
| **H-REC-2** memory | **1** | In the same hour, every minute: VmRSS of helper and writer, `smaps_rollup` of both (as root), MemAvailable. Then an ordinary FULL capture at 8,000 for five minutes | A recording: the two VmRSS together at most **36 MiB** (provisional; RECORDER.md §7 says how it is added up), flat from the tenth minute. The ordinary capture: at most 32 MiB | the table, independent and shared apart |
| **H-REC-3** retention, and reading it back | **1** | The recording of H-REC-1, from CAPTURES: the timeline; a stretch that is KEPT, one that is SUMMARY ONLY, the edge between them; a mark set early and its minute either side. Copy the folder to the PC and run `tests/pos_capture_rec_read.py` on it | What says KEPT opens, with the count it promised; SUMMARY ONLY offers no packets; the mark's packets are there; the reader finds no difference between journal and files. A saved capture and an export that were there before are byte for byte the same | the reader's output; sha256 of the two bystanders; how long opening took |
| **H-REC-4** the reserve | 2 | Fill the card with one file (`fallocate`) until 64 MiB and a little are free. Try to record. Then with 250 MB free: 100 MB, KEEP THE NEWEST, while another file grows until the card is near full | Setup offers nothing it cannot keep and says why; the running recording gives back its own oldest files, or ends with NO ROOM; free space does not go under the reserve through the recording; the shell, its settings and its log still write | `df` every ten seconds; the words |
| **H-WSK-2** the unit's files | 2 | Three segments of H-REC-1 and one SAVE, synthetic, through H-WSK-1 | as H-WSK-1 | as H-WSK-1 |

### B3. Eight hours, as it will be used

One run on the owner's own network, the first choices untouched: 8 H, 1 GB,
KEEP THE NEWEST, HEADERS. It is passive and not promiscuous, like every capture
PacketShark has made on a unit.

| ID | Priority | Procedure | Passes when | Evidence |
| --- | --- | --- | --- | --- |
| **H-REC-5** the long run | **1** | First two hours on the keyboard base's battery: one hour with LIVE lit, one with the screen put out. Then power in, and the rest. A mark every hour; three wakes at odd times; one alarm during it. Every minute: voltage and current (`power.battery`), both VmRSS, both processor times, MemAvailable | It ends by its own clock at 8 hours, with every second either KEPT, PARTLY, SUMMARY ONLY or said to be NOT RECORDED; memory flat; no warning in `dmesg`; the mean current of each of the two hours written down. **No battery figure is a pass or a fail**: there is no earlier one to hold it to | the minute table; the timeline's pictures (synthetic or with addresses covered) |
| **H-UI-1** the dark panel | **1** | Within the same run, and once with an ordinary capture | Ordinary capture, running and on hold: the power key leaves the screen on and says why, once. Recording: the panel goes dark, no timer does it, and each wake says first that it runs and for how long. Leaving PacketShark ends it. The ringing alarm wakes the screen and the recording goes on | the owner's word; `shell.info` power; the notice |
| **FLOW** against a known transfer | 2 | During the lit hour: one file of known size fetched over HTTP from the owner's PC, and one SSH session | The flow is there once, the right way round; its bytes are the file's plus headers and what was retransmitted; its first packet opens | the flow's sheet, the PC's count |

The gauge's **percentage is not used**: it is not validated for this pack
(BATTERY_PROBE.md). Voltage and current are. From the 2.2 to 2.6 W measured
once (§6.2 there), eight hours would take more than the 3.5 Ah the gauge has
learned (worked out, not measured). That is why six of the hours are on USB
power.

### B4. Hands and eyes

Once, after B2 and B3, so the screens have something to show. Portrait and
landscape, text Small and Large.

| ID | Priority | Procedure | Passes when | Evidence |
| --- | --- | --- | --- | --- |
| **H-UI-2** every new screen under a finger | **1** | One walk: PORT, FLOWS and a flow's sheet, the filter's expression field with the keyboard, EXPORT and CAPTURES, Record to the card, the RECORDING panel, the timeline (zooms, a drag, the steps, an event), OPEN THESE PACKETS. It replaces P16 and the separate finger tests | Each target hit the first time; a drag on the chart chooses the column under the finger; nothing cut, covered or behind the corners; the wide back slab (H6) hit, and the titles beside it whole | a list: screen, shape, size, hit or missed |
| **H-UI-3** from across a room | 3 | The RECORDING panel at three metres, lit room and dark | the time and RECORDING are read | the owner's word |
| **P15** a turn while capturing | 2 | PORT gate, and once with a recording | The question comes first and says what turning ends; staying keeps it | the sheet |

### B5. Behind another screen (ADR-016 amendment 11; not run)

The shell and `pos-capture` from one build. eth0 on the owner's own network.
Count what is left with `pidof pos-capture; ip maddr show eth0`.

| Check | Do | Pass |
| --- | --- | --- |
| **H-BG-1** its ends | KEEP RUNNING on, START, Home; then `kill -9 $(pidof doors-shell)`. Ten times during a capture, ten during a recording | After 2 s no `pos-capture` and no group left on eth0. The shell is back, nothing is captured, no mark. The recording opens as INTERRUPTED with its packets |
| **H-BG-2** the mark | With a capture running: every app in turn, portrait and landscape, Controls, the lock, an external display. Tap the mark and STOP, also under the lock | The owner sees it over each. The first tap opens the sheet; STOP stops. Whatever it covers that matters is written down |
| **H-BG-3** beside others | 1,000 packets a second to the unit, ten minutes each beside Browser, a game, Video and Vision | Nothing to pass: losses, frame rate, processor time and VmRSS of `doors-shell` and `pos-capture` are written down |
| **H-BG-4** an hour | A recording behind other apps, with the keyboard put on and taken off, the lock, and the screen dark by the timer and by hand. Then a FULL capture with NO LIMIT for an hour | Every second KEPT, PARTLY, SUMMARY ONLY or NOT RECORDED. FULL stays inside 32 MiB. Each waking says first that it runs |

**H-BG-1 or H-BG-2 failing** keeps the choice out of a release.

**B6. A capture live in Wireshark** ([LIVE.md](../apps/packetshark/LIVE.md)). `doors`, `doors-shell` and
`pos-capture` from the same commit; SSH by key.

| Check | Do | Pass |
| --- | --- | --- |
| **H-LIVE-1** it works | The guide's command from Windows (`cmd.exe`) and from Linux, HEADERS, five minutes of ordinary use. START on the unit | Wireshark shows packets within seconds and no warning. The stream's own SSH connection is not in it, over IPv4 and, if there is one, IPv6; a second SSH session is. After STOP the packet count is LIVE's `SENT` |
| **H-LIVE-2** its ends | Close Wireshark; Ctrl-C; the computer's network cable out; STOP; the unit's cable out; `kill -9` of `doors-shell`; the unit locked while the sheet is up. Three times each | The capture stops within a few seconds (a lost network: when SSH notices). `pidof pos-capture` is empty after DISCARD, and `ls /run/pocketos/live-*` finds nothing |
| **H-LIVE-3** how much | `iperf3` to the unit at 1, 5, 20, 50 and 90 Mbit/s, a minute each, HEADERS and FULL, Ethernet and Wi-Fi | Nothing to pass: `NOT SENT`, `DROPPED`, processor time of `sshd` and `pos-capture`, and whether the screen still answers are written down |
| **H-LIVE-4** an hour | HEADERS behind other apps for 60 minutes | It ends by itself; memory is flat |

**H-LIVE-1 or H-LIVE-2 failing** keeps it out of a release.

## 5. Part C: recordings interrupted on purpose

Same card, synthetic traffic, after B2. **Nothing else on the card is worth
keeping.** Run last in this session.

| ID | Priority | Procedure | Passes when | Evidence |
| --- | --- | --- | --- | --- |
| **H-REC-6** a power cut | **1** | 1,000 packets a second, 1 GB. Beside it lie a saved capture, an export and an older recording. After five to ten minutes cut the power; boot. **Before opening it** take the sha256 of every file in Captures. Open the recording; take them again; open it once more and take them a third time. Five cuts | It is listed as interrupted, and the timeline says until when. Nothing is missing but the last seconds: at most ten before the cut (synced every five; the rest is the queue and the card). **Only the journal and the file that was open differ**: that file is shorter or the same and has got its final name (or is gone, if it held no whole packet), the journal is cut to its last whole record and then closed. No other file in the folder or beside it has changed. The third set equals the second. The reader on the PC finds no difference | the three lists for each cut; the journal's last record; the seconds lost |
| **H-REC-7** the processes killed | 2 | `kill -9` of the helper (P2 has two); of the writer; of both at once | Helper: closed whole and says so. Writer: the recording ends with CARD and the capture stops, as on the host. Both: as H-REC-6 | the words, the reader's output |

No cut can be aimed at a moment, so five cuts do not show every step. What
each step leaves was laid out on the host (RECORDER.md §8).

## 6. Part D: an authorized test network

Equipment, and what stops the session: PACKETSHARK_SPAN_GATE.md. The order is
the table's. P1 to P3 are not repeated when part B passed on the same image.

| ID | Priority | Beside what its gate page says |
| --- | --- | --- |
| **P4** switch identity | **1** for PORT | |
| **P5** voice VLAN and power, **P6** spanning tree, **P8** IPv6 | 2 | |
| **P7** 802.1X | 3, optional | |
| **P12** its packet, **P13** SAVE and record, **P14** cost | 2 | P13 reads the record as schema 5 and the file as pcapng: both are newer than that page |
| **H-ETH-1** where loss starts | **1** | Run it once. At the 8,000 step repeat the minute with PORT, FLOWS and PACKETS showing: that is FLOW's cost on the unit |
| **H-ETH-2** merged records and times | 2 | |
| **H-REC-8** a recording of a live interface | **1** | Right after H-ETH-1, its generator at 8,000 and at 30,000 for ten minutes each. Passes when the drops of the socket with the recording are no more than without it at the same rate, and what the socket dropped is on the timeline and in the sums |

## 7. Part E: SPAN

**Not authorized.** Amendment 8 is accepted as direction; MIRROR is built
(amendment 12) and off in every image. Part E needs an approval of its own and the
test kit: `doors-shell` with `-DPOCKETOS_PPC_MIRROR=ON` and `pos-capture` with
`PPC_MIRROR=1`, from the same commit. Setup then says `MIRROR TEST BUILD`.

**H-PROMISC, step by step.** Cable in, `cat /sys/class/net/eth0/flags` first (bit
`0x100` is promiscuous; the flag word of `ip link` does not show it). Port mode
MIRROR, START, START MIRROR; read the flags again: the bit is set. Then end it, and
read them within 2 s. Ten times each: STOP, DISCARD, Home, the cable out, `kill -9`
of `pos-capture`, `kill -9` of `doors-shell`. **Passes** when the bit is gone every
time. If it stays once, MIRROR may not be offered; restart the unit.

**H-SPAN also records** the time between a packet and its `[COPY]`, whether
`ACKNOWLEDGED BUT NOT SEEN` rises with the switch's own drop counter, and whether
the unit keeps its network on the mirror's port.

| ID | Priority | Needs |
| --- | --- | --- |
| **H-PROMISC** | 1 for MIRROR | P1 to P3 passed; the test kit; R2 gate's five endings, ten each |
| **H-SPAN** | 1 for MIRROR | H-PROMISC passed; the mirror port; two PCs with known traffic |

## 8. What each result decides

| Result | Decides |
| --- | --- |
| H-WSK-1, H-WSK-2 | "Wireshark's reading pending" goes from EVIDENCE.md, RECORDER.md and ADR-016 amendment 9 |
| P1 to P3 | PORT may be called supported on this hardware (ADR-016 rule 42); part D may go on |
| H-REC-1 | the rate up to which nothing is left unwritten; the 130 bytes a packet (DS §59.17, 12); whether the queue's 2 MiB is enough |
| H-REC-2 | **the final memory budget of a recording**, now 36 MiB |
| H-REC-4 | **the final reserve**, now 64 MiB |
| H-REC-5, H-UI-1 | whether eight hours stays the first choice; what Doors says of the battery; whether the exception to rule 14 is enough as it is |
| H-REC-6 | whether recovery may be called durable on this card |
| H-ETH-1 | MIRROR's sizes, and where shedding starts |
| H-PROMISC | whether amendment 8's rule 3 can be accepted at all |
| H-SPAN | what MIRROR may claim |

A check that fails is written down with what was seen; nothing is loosened to
make it pass, and a new limit is the owner's decision.

## 9. Not here

Waiting elsewhere, and needed by none of the above: H-AIR-1 to H-AIR-4,
H-STAB-1, H-STAB-2 (the USB Wi-Fi adapter) and H-WHEN in the R2 gate; a
companion's START, HOLD and STOP over the gateway on a unit; the release
checklist of PACKETSHARK.md §5. H-PERSIST, SAVE's own durability, passed on
Unit B on 2026-12-02 and is not repeated. H-IMG belongs to a release.

## 10. Results

### 10.1 Unit A, 2026-12-16

**What ran.** The shell, `pos-capture` and `liblvgl` of the development image of
master `6c1d8287` (image gate PASS; `.img.gz` sha256 `e3f0c528a21e…190ce5`;
doors-shell `9bdc4105…`, pos-capture `a3625bc5…`, protocol 14). **The image was
not flashed**: its binaries ran from a folder of their own beside the installed
Doors (0.6.0, `d48b8758`, kernel 6.6.36), which had the panel back afterwards
with its hashes, its settings and its data unchanged. So §2's spare card was
not used, and the image has not booted. The unit's root was already expanded
(13.5 GB free). `eth0` at 100 Mbit/s on the owner's LAN, not promiscuous.

Every figure is VERIFIED for this unit, these binaries and this card only.
Processor figures are the processes' own run time; `/proc/stat` on this kernel
was lower than the helper alone in several runs and was not used.

| Check | Result |
| --- | --- |
| **H-WSK-1**, host files | **PASS**, but for a merge of several segments, which H-WSK-2 has. Wireshark 4.6.10: 18 files with no warning, counts and times PacketShark's, comments shown. SHOWN under seven expressions is packet for packet what Wireshark's own filter gives on the whole capture |
| **H-WSK-2**, the unit's files | **PASS.** The same. A recording of 27 segments at 40,000 packets a second: 1,715,626 packets, and the packet IDs miss 83,620, the number PacketShark said it did not write |
| **P1** | **PASS.** The six groups, flags `0x1003`; the note says `bf` |
| **P2** | **PASS but for the cable.** STOP 5, DISCARD 5, LEAVE 5, `kill -9` 5, and 2 with a recording; beside them end of input 3, SIGTERM 3, STOP of a recording 2, writer killed 1, both killed 1: no group, flag or process left. **The pulled cable is not run** |
| **P3** | **PASS**, helper and writer: 65532, five capability sets 0, `NoNewPrivs 1`, `Seccomp 2`, own network namespace; no socket among the writer's descriptors |
| **P9, P11** | **PASS.** No switch there speaks LLDP or CDP: PORT says it listens and what silence may mean. Nothing joined on `wlan0` |
| **P10** | The helper reports the filter and captures under it; the words on the screen were not looked at |
| **P8**, in passing | The LAN's one router, its prefix and flags shown. Not compared with the router's configuration |
| **FLOW**, known transfers | **PASS.** Three HTTP transfers (5,672 B and twice 4,251,356 B): bytes and packets each way equal an independent count of the saved file, the client named as the one who began. No SSH session was tried |
| **H-REC-1** | **PASS.** 1,000 a second for 10 minutes: 600,000 packets, none unwritten, queue at most 29,604 B. 8,000 for an hour: 28,799,920 packets, **none unwritten**, queue at most 1,252,308 B of 2 MiB (a stall of about 1.4 s), 3.2 GB written, 296 files given back. **111.3 bytes a packet** (the sheet's estimate: 130) |
| **H-REC-2** | **PASS.** Recording: 31,508 KiB (30.8 MiB) at most for both processes, +128 KiB from the fifth minute to the last; independent 28,012 KiB. Ordinary FULL at 8,000: 27,136 KiB (26.5 MiB), flat |
| **H-REC-3** | **PASS.** The reader finds no difference (`bad=none`); the files beside it unchanged. The hour opens in 0.05 s, a stretch in 0.6 to 0.8 s; a mark's minutes are kept; a removed minute opens nothing. A minute at 1,000 a second opened with the 60,000 promised |
| **H-REC-4** | **PASS, on an ext4 of 700 MB in a file**, not by filling the card. 70 MiB free: refused (`nospace`). With another file growing: ten files of its own given back, then NO ROOM, the journal sound. The other file went on under 64 MiB |
| **H-REC-7** | **PASS** (one or two of each): helper killed, closed and said (`helper`); writer killed, `failed io` and the capture stops; both killed, `interrupted` when opened, the second opening changes no file |
| **H-UI-1** | The shell's state and the notices, by an injected power key: an ordinary capture keeps the screen on and says why; a recording goes on and says so first on waking. **The panel was not seen dark by anyone**, no alarm, no on-hold case. Leaving PacketShark ends the recording |
| **H-UI-2** | Injected taps and screenshots only, both shapes at Large. Three small defects, below. **Small not run.** Fingers, the owner, the same evening: the buttons at the top of the screen are a little small and hard to hit. The row was 56 px; With 72 px, whole addresses in the FLOWS map and EXPAND (pull request #238) on the unit the owner found it good; no single target, shape or text size was reported. The rest of the walk is not reported |
| **P12** to **P16**, **H-REC-5, -6, -8, H-ETH, H-UI-3, H-PROMISC, H-SPAN** | **Not run** |

**How fast.** The synthetic source, 45 s each (recordings 60 s):

| Packets/s | Helper, HEADERS / FULL | Not stored | Recording: helper + writer | Not written | Queue at most |
| --- | --- | --- | --- | --- | --- |
| 1,000 | 1.2 % / 1.4 % | 0 | 1.6 + 0.1 % | 0 | 25 KiB |
| 8,000 | 3.6 % / 3.8 % | 0 | 4.8 + 0.7 % | 0 | 659 KiB |
| 20,000 | 7.0 % / 7.2 % | 0 | 9.8 + 1.5 % | 0 | 1,720 KiB |
| 40,000 | 12.9 % / 13.4 % | 0 | 18.5 + 2.8 % | 129,750 of 2,400,450 | full |
| 80,000 | 23.5 % / 25.5 % | 0 / 58,096 of 3,602,528 | | | |

**The kernel's path**, UDP over a veth pair on the unit, sender on the same
hart, 30 s each: at 1,000, 8,000, 30,000, 60,000 and 100,000 frames of 64
bytes, and 8,000 of 1,514, **sent = seen and no kernel drop**, with and without
a recording. Not written: 0 at 8,000, 6,705 at 30,000, 143,864 at 60,000. A
recording at 100,000 also shed 332,836, counted. This says nothing of the
Ethernet adapter, its driver or USB: H-ETH-1 and H-REC-8 stand.

**The screen** at 8,000 a second, portrait: the shell takes 4 to 5 % on LIVE,
PORT, NETWORK and FLOWS, 13 % on PACKETS. Its loop answers IPC in 11 ms
(median), 23 ms (95th), 56 ms at most.

**Defects**, corrected in pull request #236 and seen right on the unit: Esc
typed an invisible character into the filter's EXPRESSION instead of closing
the sheet; SHOW's refusal was said off screen; LIVE kept setup's scroll, so a
new recording's panel was out of view.

**A limit to know.** An opened stretch holds 65,536 packets: at 8,000 a second
that is the first 8.2 s of a minute. It says it was cut.

### 10.2 What it decides, for the owner

- **36 MiB** holds with 5 MiB to spare on synthetic traffic; **64 MiB** held.
  Both stay provisional until the owner says otherwise.
- A recording is whole up to 20,000 packets a second in a minute's run, with
  the queue nearly full there. **8,000 is what an hour has shown.**
- PORT's rule 42 needs the cable pulled, five times, beside the above.

### 10.3 After the audit remediation (2026-12-17, not run; see 10.4)

The remediation of the independent audit (pull request #239,
`docs/apps/packetshark/AUDIT_REMEDIATION.md`) changes code that §10.1 ran:
timekeeping, the reserve, exports of reopened captures, PORT and the
diagnosis. **None of it has run on a unit.** Before it is merged or released:
its §8 checklist on Unit A with one build of it; then **H-REC-4 again** (the
reserve's mechanism changed, audit M1), and the check of §10.1 that are not run
(P2's cable, H-REC-5, H-REC-6, H-REC-8, P4 to P14). The figures of §10.1 stand
for `6c1d8287` and are not repeated.


### 10.4 Unit B, 2026-12-21: master `0e01e139` (the remediation merged)

Unit B (eth0 at 100 Mbit/s on port 7 of the owner's HP 2530-48G, not
promiscuous). First the shell and `pos-capture` of master were cross-built and
run beside the installed Doors. Later the same day the whole of master was
installed by bench deploy from a Buildroot image of it (image gate PASS; not
flashed, not booted). Every figure is VERIFIED for this unit, these binaries
and this card only. The record is in
`docs/apps/packetshark/AUDIT_REMEDIATION.md` §6 "2026-12-21".

| Check | Result |
| --- | --- |
| **§8 of AUDIT_REMEDIATION.md** | **PASS**, 1 to 8, driven through the shell's test hooks. The owner's finger test: OK. Wireshark 3.6.2 (`tshark`, `capinfos`): three files with no message, times the capture's |
| **P9, P11** with a switch that speaks | **PASS.** LLDP from the HP 2530 (name, port 7, VLAN 1, PoE class 0); STP from the root bridge passed on by it. No CDP there |
| **H-REC-4**, again after M1 | **PASS**, on an ext4 of 700 MB in a file (loop), never the root file system; the synthetic source at 8,000 a second; 64 MiB reserve. **70.6 MiB free:** refused, `nospace`, no file made. **250 MB free**, 100 MiB, KEEP THE NEWEST: it turned over at its budget (8 files given back by 149 s), then, with another file growing 2 MB/s, gave back 23 more of its own until one was left, and ended **NO ROOM** at 259 s with 61.1 MiB free. 2,072,080 packets stored, all written, queue at most 683,705 B of 2 MiB, nothing refused. `tests/pos_capture_rec_read.py check`: `bad=none`, `gone_in_order=1`, `inside_budget=1`. The other file then filled the file system. The root file system and the shell's state still written afterwards |
| **A 10-minute capture** on the owner's LAN, HEADERS, EVERYTHING | 2,743 packets, 0 lost; REPORT and pcapng exported; SAVE |
| **H-REC-5**, in part | **3 h 13 min of the 8 H, then an unplanned power cut** (the owner's, at about 12:44 UTC). The owner counted it as the long run. Setup: the first choices untouched (8 H, 1 GB, KEEP THE NEWEST, HEADERS), eth0 on the owner's LAN, USB power. It was run by `pos-capture` alone, so the shell, the screen, the battery hours, the wakes and the alarm (H-UI-1) were not part of it. A mark every hour (three). Every minute until the cut: 59,225 packets seen and every one written, nothing refused. The writer's VmRSS 1.5 MiB, flat. The helper's grew from 7.3 MiB as its 16 MiB packet ring filled at about 5 packets a second (14.8 at 91 min, 20.0 at 192). Together they reached 21.5 MiB, under the 36 MiB; the ring was not yet full, so a flat top was **not** reached. MemAvailable 900 MB throughout; processor time about 0.18 % for the helper (21 s in 192 min), 0.03 % for the writer. Not reached: the end by its own clock at 8 hours |
| **H-REC-6**, one cut | **PASS for that cut** (unplanned, not the plan's several). **As the cut left it**: the journal whole (`torn=0`), no end, 19 closed files, the open one as `.seg-000020.pcapng.part`; `tests/pos_capture_rec_read.py check`: `bad=none`. **Opened by `hopen`**: closed as INTERRUPTED at 11,617,827 ms, the part file named byte for byte as it was (nothing cut), 20 files and 59,225 packets: seen = stored = written = kept, the three marks and their six kept files there; the reader again `bad=none`. What was still in the queue or not yet synced when the power went is not in it, as RECORDER.md §4 says. The planned cuts at chosen moments are still to run |
| **P2's cable, H-REC-5 to 8 hours, H-REC-6 as planned, H-REC-8, P4 to P8, P12 to P16, H-ETH, H-UI-3** | **Not run** |

What the free space did in part B: it stayed near the reserve (62 to 71 MB)
while the recording gave back files. It went under the reserve only between
two of the recording's checks, while the other file grew. That is the same as
Unit A's run (§10.1).

**No product defect came from CI on the way.** The kill test failed four
times on `.seg-000060.pcapng.part is there`. The test stops opening segments
at 60, and a fast host poured on into the last one past the recorder's own
bound. Recovery is unchanged. Pull request #242 keeps the test within that
bound, and makes the failure message give the file's size.

**Memory, to be added to the next long run (not run).** Resident memory rises
for hours at a low rate because the buffer fills (RECORDER.md §7). Read both
figures of the helper every minute, as root:

```sh
P=$(pidof pos-capture | tr ' ' '\n' | sort -n | head -1)
while sleep 60; do date +%T; grep -E 'VmData|VmRSS' /proc/$P/status; done
```

Expected: `VmData` the same in every line; `VmRSS` rising more slowly from
about 65,000 packets, and still from about 130,000 (packets of the size of
§10.4's); together with the writer at most 36 MiB. A `VmData` that rises is a
leak and a FAIL.

### 10.5 Unit A, 2026-12-25: the wide row and LIVE (DS §59.18)

The shell and `pos-capture` of `23b5d810` (pull request #240, with #245 and
#246), cross-built and installed over Doors 0.6.0's own; not an image, not
booted from a card. 1232 x 568 landscape, Neon, text size Large, a companion
reading. Taps were injected through the shell's touch device; the owner's own
finger test followed the same day. eth0 on the owner's LAN. VERIFIED for this unit and these
binaries only.

| Check | Result |
| --- | --- |
| **The targets** at their far edges: START and STOP in the display's right corner (y 1 and y 103), a tab at y 2 and at y 100, Back at x 3 to 5 and y 100 to 103, HOLD at y 1, MARK at y 100 | **PASS**, each did its control's action |
| **Processor time** at 2,000 small UDP packets a second, 7 to 8 s each, of one core (`/proc/<pid>/stat`) | LIVE: shell 4.7 %, `pos-capture` 0.1 %. PACKETS, following: shell 9.5 %, `pos-capture` 0.7 %. The shell's resident memory 17.7 MiB |
| **The owner's finger test** of the row's buttons | **PASS**: "much easier to press" (translated). LIVE was accepted as seen on the unit the same day |
| **Opening the app**, processor time | 8.8 s before (three starts), **0.95 s** with `e4fe8d54`, pull request #247 (four starts) |
| **Loss** | 0 dropped by the kernel; the count followed eth0's own `rx_packets` |
| **Found and fixed here** | in Neon the tabs' words could not be seen (`d5b56a62`), and `COMPANION` was cut to `COMP...`. The app test now reads the row's contrast in every theme and mode, and the fullest row |
| **Not run** | a frame's time on this processor; the other themes, text sizes and the tall shape on the unit; P2's cable; the power cuts; the battery hours and the alarm |

A trap in this bench: the unit had eth0 and wlan0 on one network, and the
sending host's ARP entry moved from one to the other in the middle of a run,
which looks like a capture that stopped. The figures above were taken with
`arp_ignore` at 1 for the run, set back to 0 after it.

### 10.6 Unit C, 2026-12-25: the 0.7.0 rc2 image, and P2's cable

The image `doors-0.7.0-rc2-tdisplay-k230-56f5af8a.img.gz`, written to a card,
read back identical, and booted. Portrait, first settings, eth0 on the owner's
LAN at 100 Mbit/s, HEADERS, EVERYTHING. Taps were injected through the touch
device; the owner pulled the cable. VERIFIED for this unit and this image only.

| Check | Result |
| --- | --- |
| **Opening the app**, from the command to the shell's next answer | 0.83 to 0.87 s, three times |
| **A capture** of 66 s, with 10,000 small UDP packets sent to the unit in 10 s | 10,357 packets seen, 0 dropped by the kernel. Processor time over 8 s of it, of one core: shell 5.2 %, `pos-capture` 0.2 % |
| **P2, STOP**, once | **PASS**: no group left on eth0, its flags as before |
| **P2, the pulled cable**, five captures, the first two with a recording | **PASS, 5 of 5**: each stopped with reason `link` (`carrier lost`), no group was left on eth0, and its flags were as before. In one of them the state was still `capturing` 0.5 s after the carrier was seen gone, and `stopped` 2.5 s later. One capture was only 2 s old. After the app was left, no `pos-capture` process was left |
| **The two recordings** of those, read by `tests/pos_capture_rec_read.py check` | 290 and 60 packets: seen = stored = written, `why=link`, `torn=0`, `bad=none`. Removed from the unit after the check |
| **Not run** | the battery hours and the alarm, Wi-Fi and AIR on this unit, the wide shape on it |

This closes P2, whose other endings ran on Unit A (§10.1).

### 10.7 Unit C, 2026-12-25: H-REC-6, five power cuts

The rc2 image, as in §10.6, on a 16 GB card with its root file system not
expanded (ext4, 574 MB). The unit has no battery reading; the owner cut its
power by pulling USB-C, 5 to 7 minutes into each recording. `pos-capture` was run by
hand on its synthetic source at 1,000 packets a second, HEADERS, KEEP THE
NEWEST. Beside each recording lay a saved capture with its record, an export
and an older recording. All of Captures was fetched before the first opening,
after it and after a second one, and compared on a PC; `hopen` did the opening.
VERIFIED for this unit, card and image only.

| Cut | Last sign of life, ms | Recovered to, ms | Lost | Packets kept | The open file |
| --- | --- | --- | --- | --- | --- |
| 1 | 308,750 | 307,409 | 1.3 s | 307,410 | 5,034,520 B, named as it was |
| 2 | 334,020 | 332,649 | 1.4 s | 332,650 | 553,988 B, named as it was |
| 3 | 422,730 | 418,389 | 4.3 s | 418,390 | 2,798,028 B, named as it was |
| 4 | 362,920 | 362,889 | 0.0 s | 362,890 | 3,918,340 B, named as it was |
| 5 | 394,960 | 393,216 | 1.7 s | 393,216 | none: six closed files, and no seventh |

**PASS, 5 of 5**, for each cut:
- the journal was whole as the cut left it (`torn=0`, `bad=none`, no end);
- after the first opening it was closed as INTERRUPTED, and
  `tests/pos_capture_rec_read.py check` found `bad=none`. No packet file was
  shortened. Only the journal, and the name of the file that was open, differed;
- the second opening changed nothing, and nothing beside the recording changed;
- listing CAPTURES in the app before the opening changed nothing;
- ext4 replayed its journal at boot, with no error logged.

The last sign of life is a line the unit sent about every 0.1 s over the serial
console, so the seconds lost are good to a few tenths.

**Different from the plan (§5):**
- the storage was 100 MB, not 1 GB: the card's root was not expanded;
- before it is opened, the list does not say that a recording was interrupted.
  It says how long it is, as RECORDER.md has it; the plan's "listed as
  interrupted" is wrong there;
- the app opened the timeline of the fifth recording after `hopen` had closed
  it. It says INTERRUPTED, that no end was written, and that its last seconds
  may be missing.

The first boot after cut 1 stopped at U-Boot's prompt because the test script
sent key presses during the boot. It was then started with `boot`; the four
others started by themselves.

No cut can be aimed at a moment, and none here fell in the middle of a write
that the journal had to be cut back for. That case is shown on the host only
(RECORDER.md §8).

## Results: Unit A, 2026-12-26, B5 and B6

Master `da68f422`: `doors-shell`, `pos-capture` and `doors` built against the 0.7.0 sysroot and run
from a folder of their own under the unit's supervisor, beside the installed Doors, which was put back
and checked by hash. Taps were injected into the touch panel's device, not made by a finger. The computer was
Windows 11 on Wi-Fi, SSH by a key made for the run and removed after it, `cmd.exe`, tshark 4.6.10.

| Check | Result |
| --- | --- |
| **H-BG-1** | **PASS.** `kill -9` of the shell during a capture 14 of 14, during a recording 10 of 10: after 2 s no `pos-capture`, no group left on eth0, not promiscuous; the shell back, nothing captured, no mark. The ten recordings open with their packets. (Four more captures left nothing either, but the supervisor's growing pause kept the shell away for longer than the script waited; one round was spoiled by a helper started by hand.) |
| **H-BG-2** | **Open for the owner: finger, panel, an external display.** With injected taps and screenshots: the mark is over Home, 22 apps and the lock, portrait and landscape, 24 of 24 each, and over Controls, which has its row. The first tap opens the sheet; under the lock it offers Stop and Close only, and Stop stops. Not opened: Camera, Vision, WAVE and Recorder (camera, microphone), Files, Photo and Browser (the owner's own content; Browser and Vision were seen earlier in the day). **Two faults, below** |
| **H-LIVE-1** | **PASS from Windows** over Wi-Fi SSH, HEADERS and FULL, IPv4 and IPv6 addresses. Unit, command and tshark count the same packets in every run; nothing malformed. The stream's own connection: 0 packets (IPv4, eight runs, by its port). Other SSH sessions are in it. **Not done:** from Linux; the own port under IPv6 was not looked up; five minutes at a time (at most 77 s) |
| **H-LIVE-2** | **PASS** 3 of 3 each: Wireshark's reader ended, SSH ended, `kill -9` of `doors-shell`, the unit locked while the sheet was up. No helper after leaving, no pipe left. **Not done:** cables pulled |
| **H-LIVE-4** | not run |

**H-LIVE-3**, UDP of 1,442-byte frames to eth0 for 10 s, SSH over the same cable:

| | Mbit/s | Packets seen | Sent | Not sent | Kernel drops | The shell answers in |
| --- | --- | --- | --- | --- | --- | --- |
| HEADERS | 20 | 17,479 | 17,479 | 0 | 0 | 23 ms |
| HEADERS | 50 | 43,495 | 43,495 | 0 | 0 | 15 ms |
| HEADERS | 90 | 78,149 | 78,149 | 0 | 0 | 37 ms |
| FULL | 10 | 8,835 | 8,835 | 0 | 0 | 27 ms |
| FULL | 25 | 21,823 | 21,823 | 0 | 0 | 22 ms |
| FULL | 50 | 43,483 | 30,625 | 12,858 | 0 | 31 ms |

About 36 Mbit/s of FULL got through; the computer's Wi-Fi was part of the way, so this is not the
unit's own limit. Large frames only: small ones at a high rate were not tried. Processor figures were read
but are left out, since this kernel under-reports them.

Unit A has eth0 and wlan0 on one network and answers for either address on both, so a capture of one may
hold traffic meant for the other: read which with `ip route get` first.

Found: the RECORDER sheet and the NO LIMIT question said that leaving PacketShark ends the capture, also with
*Keep running when I leave* on. Corrected with these results.

Found by H-BG-2:
- **Back did not close the mark's sheet**, and reached the app under it. Corrected with these results; run on a unit later the same day,
  below. Esc on a keyboard still does not close it.
- **The mark takes taps meant for tabs under it in landscape.** Its target reaches 48 px down, so the upper part of MAP
  in RIFT and of Watch in Clock opens the sheet; from 54 px down the tab gets the tap. At Large text it also covers
  words: the end of Calendar, Calculator, Settings, Relay Nine, RetroAmp, DeskBuddy and Terminal in portrait, the
  names of the card tables, and PROBLEMS in Zabbix in landscape. The owner decided the same day: a lower target,
  now to 40 px, and the words stay covered. Run later the same day, below.

### Unit A, 2026-12-26, later: PR 257's corrections, COMPARE and DNS over TCP

Build `62b8c424` beside the installed Doors, over the console; touches injected, portrait. Traffic was made on the unit
itself with plain sockets. Every reading is VERIFIED on Unit A.

| Check | Result |
| --- | --- |
| Back closes the mark's sheet | PASS, 4 of 4, over Calculator |
| The mark's target | PASS: 4, 20, 34 and 38 px open it; 43, 48 and 56 reach the app |
| Stop from the mark in portrait | PASS |
| DNS over TCP, eth0 HEADERS and wlan0 FULL | PASS: 8 of 8 messages, one NXDOMAIN, one length in a segment of its own; slowest 9.4 and 12.2 ms against 9.9 and 12.7 measured by the asking program; the connection opened before START counted as not followed; the name in the inspector |
| COMPARE, a capture of 315 s against itself | PASS: `SAME` in all six rows; 57 answers, as the asking program counted |
| COMPARE, a second capture of 315 s | PASS: `SAME GATEWAY`; DNS and gateway `SAME`; DHCP `CAN'T TELL` (none seen); two devices not seen now, named. Files 0600, the capture identity's |
| COMPARE on the screen: open, compare, keep with the touch keyboard | PASS |

Found: a **reopened** capture did not know the gateway, so `SAME GATEWAY` was missing and the row said `CAN'T TELL`; CAPTURES
did not name a reference's place; the name field's focus ring was cut. Corrected, and the first run again with build `6aefa55a`, the helper alone:

| Check | Result |
| --- | --- |
| A capture of 315 s, saved and opened again | PASS: the record says the gateway, `SAME GATEWAY`, the same six words as before it was saved |
| IPv6 ND: an address on the link that nobody has, asked for by the unit | PASS: 3 solicitations, *nothing heard from an IPv6 address* once, with the address |
| IPv6 ND: 31 router advertisements from one router | PASS: no event |

Not done: two captures on different days, another DNS server, landscape, a finger; a probed address in use, a redirect and
*no router heard*; the place's name in CAPTURES and the focus ring on the panel.
