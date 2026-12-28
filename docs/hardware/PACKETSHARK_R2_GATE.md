# PacketShark R2: the vantage and trust gate (hardware)

**Status:** H-PERSIST run on Unit B for R3 on 2026-12-02 and passed (PACKETSHARK.md §9.21). One gap: no power cut left a part file, so the sweep was shown only on parts left by `kill -9`. H-AIR-1 (in part), H-AIR-2 and H-AIR-3 run on Unit B on 2026-12-28, and the synthetic part of G1: see [Results](#results-unit-b-2026-12-28). Every other test is planned and not run.

**The order** of H-ETH-1, H-ETH-2, H-PROMISC and H-SPAN is in [PACKETSHARK_ACCEPTANCE.md](PACKETSHARK_ACCEPTANCE.md) (2026-12-16), with everything else of PacketShark that waits for hardware. Their definitions are here.

**Why:** [R2_VANTAGE_TRUST.md](../apps/packetshark/R2_VANTAGE_TRUST.md) §3 lists the suspicions this gate settles.

**Hardware:**
- Unit B, or Unit A where the test says so;
- an **authorised, isolated** traffic source: a PC on a dedicated switch or a direct cable, never the owner's production LAN at line rate;
- a managed switch with a mirror port;
- a 30 cm USB 2.0 extension;
- a PC with a second RTL8822BU (or another monitor-capable adapter) as the AIR reference.

**General rules:**

- **Approval first.** Each install needs the owner's approval. Use a kit with `INSTALL.sh` and `RESTORE.sh` checked by hash, as for AIR W1 and R1.
- **Base state.** Every test starts from a recorded state: the binary hashes, `wlan0`, `eth0` and `wlan2` state, and `dmesg | tail`.
- **Rollback.**
  - Every test restores its own changes: interface state, modules loaded, files in `/root/Captures`.
  - It ends with the base state compared.
  - The whole gate ends with the kit's `RESTORE.sh` printing `OK`, if a kit was installed.
- **What is recorded.** Results are counts and rates only, with no captured address, network name or payload; captures taken for the gate are deleted after counting.
- **Receive only.** Nothing is transmitted from `psk-mon0`. The traffic generator is the PC, on the isolated segment only.
- **Classes.** A result is VERIFIED only for the unit and image it ran on.

| ID | Purpose | Procedure | Expected result | Acceptance criteria | Rollback |
| --- | --- | --- | --- | --- | --- |
| **H-ETH-1** Ethernet throughput | Find where loss starts and whether PacketShark counts it (S6) | PC → unit eth0 on an isolated link, UDP at 1k, 8k (≈ full-size 100 Mb/s), 30k, 80k, ~148k fps, 60 s each, frame sizes 1518 and 64; capture ALL and `DNS AND DHCP`; read PacketShark's seen, kdrop, ifdrop, shed, and alongside: `/sys/class/net/eth0/statistics/rx_packets`, `rx_dropped`, `ethtool -S eth0` if present, the PC's sent count; `top` for helper, shell, softirq | Full-size line rate: 0 loss, helper ≤ 3 % of the hart. Small frames: loss starts below the helper (sent > `rx_packets`) before kdrop | **Pass**: at every rate, sent = PacketShark seen + kdrop + shed-accounted, or the gap is shown by a NIC counter, documented as a fact of the unit; the shell keeps answering (`shell.ping` < 100 ms); no helper death. **Record** the rate at which seen < sent with `LOST 0` | Stop the generator; STOP and DISCARD; no capture saved; base state compared |
| **H-ETH-2** GRO and timestamps | Whether merged records appear (S7) and how gaps look | TCP bulk (iperf-like) PC → unit for 30 s; capture HEADERS; count `[GRO]` rows and records over 1514 B; histogram of inter-arrival gaps | Either no `[GRO]` row, or some at bulk rates | **Pass** if the count is recorded and PACKETSHARK.md §10 states it; a `[GRO]` record never yields a TCP finding (retransmission or gap) the PC's capture does not show | STOP, DISCARD; base state |
| **H-PROMISC** promiscuous reversion (ADR-016 condition) | Verify that the flag leaves with the socket on the RTL8152 (S9) | A build of the helper that requests promiscuous on eth0 (test kit only; the app still shows OFF); read `ip -d link` / sysfs `flags` and `/proc/net/packet` before START, during, after STOP, after `kill -9` of the helper, after unplugging the cable mid-capture, after leaving the app | `PROMISC` set during and gone in every case; `promiscuity 0` after | **Pass**: the flag is clear within 1 s in all five endings, ten times each; no other interface flag changes | RESTORE kit; if a run left it set the test FAILS: reboot the unit (`ip link set eth0 promisc off` cannot clear a socket's membership, ADR-016 amendment 12) |
| **H-SPAN** mirror-port visibility | What a mirror port shows and loses | Unit eth0 on the switch's mirror port, source = one PC port, then several ports, with the promiscuous test build; known traffic between two other PCs; then a source faster than 100 Mb/s | Unicast between others visible with promiscuous, absent without; at over-subscription, the switch's own drop counter rises while PacketShark shows `LOST 0` | **Pass** = the record of what is seen and what is silently lost; accepted when PACKETSHARK.md §2 can state SPAN behaviour as VERIFIED | Switch config back to its saved file; RESTORE kit |
| **H-AIR-1** 2.4 GHz reception | Isolate the 62 % shortfall (S1, S2) | Fixed CH 1 HT20, 60 s, owner's AP beacons scored against its TSF (method of USB_WIFI_MONITOR_GATE.md §4), in five conditions: (a) as in the gate; (b) wlan0 down; (c) wlan0 associated on 5 GHz; (d) dongle on the 30 cm extension; (e) the PC reference at the same spot and time. Repeat on CH 6 and 11 | 5 GHz-like (> 90 %) in some condition, or (e) also low | **Pass** = the cause narrowed to one of: onboard radio, U1 placement, channel, driver; result written as VERIFIED with conditions. **No driver change** whatever the result | wlan0 back to its network (`wpa_cli reconnect`), extension removed, base state |
| **H-AIR-2** 5 GHz and radiotap | Repeat 5 GHz reception; check fields and `rx_dropped` (S11) | Fixed CH 36 and 149, 120 s; beacons vs TSF; per-frame radiotap freq = set channel; FCS-bad frames counted; netdev `rx_dropped` before and after | ≥ 95 %; freq always the set one; `rx_dropped` explained by FCS-bad or 0 | **Pass**: reception ≥ 90 % of the driver gate figure; 0 frames with another freq | STOP, DISCARD |
| **H-AIR-3** hop timing and labels | Dwell accuracy and channel labels at a hop (S3) | Survey 1/6/11/36/40/44/48/149 at 250 ms for 5 min; per channel: tuner listening time vs the planned share; for each AP with a DS IE, count frames whose radiotap channel ≠ DS channel, by time since the last retune | Listening share within ±5 % of plan; mislabelled frames, if any, within ~20 ms after a retune | **Pass**: share within ±5 %; mislabelled < 1 % of an AP's frames, or measured and fix 7 of the report scheduled | STOP, DISCARD |
| **H-AIR-4** AIR under load | Driver-level loss at high frame rates (S4, S5) | Fixed channel on the busiest channel available, and a controlled load: an owner's test access point and client running a bulk transfer (ordinary associated traffic, no frame injection), 10 min; reference sniffer counts vs unit; dynamic debug for `rtw_usb` overflow messages if the image allows | Unit ≥ 95 % of the reference's frames on a channel both hear; no overflow message | **Pass**: no unexplained step-down in rate; any overflow seen is counted and recorded; S5 refuted if the rate recovers after bursts | STOP; `echo` dynamic debug back off; RESTORE kit |
| **H-WHEN** cost and figures (G1) | WHEN's cost on the C908 and its counts on the device (S10) | `pos-capture bench` on the unit; then eth0 at 1k and 8k fps (from H-ETH-1's setup) with eight marks vs none; controlled DNS (8 queries, 6 answers, 2 failures) and one DHCP exchange around a mark, as N1.0's Unit A run | Helper CPU difference within noise; counts equal the controlled traffic | **Pass**: WHEN adds < 1 % of the hart at 8k fps; counts exact; nothing reads as a verdict; E2 wording appears where fewer answers are seen | STOP, DISCARD, base state |
| **H-PERSIST** SAVE under load and power loss | The record and capture after a loaded run; what a crash leaves (report fix 6) | After an 8k-fps capture with full rings and marks: SAVE; check pcap frame count and every record reference (R1 method). Then: cut power 0.5 s into a SAVE of a full buffer, five times; boot; list `/root/Captures` including dot files | Saved pair valid; after power cuts either the complete pair, or nothing visible plus `.part` files | **Pass**: no visible file that is incomplete or unreadable; every leftover `.part` found and counted (fix 6 then scheduled); SAVE time recorded | Delete all test captures and `.part` files; base state |
| **H-STAB-1** driver soak | rtw88 and AIR stability over hours | 4 h survey, screen on; RSS, MemAvailable, Slab every minute; dmesg | Flat after the first 10 min; no warning | **Pass**: helper RSS ≤ 32 MiB; MemAvailable and Slab within ±2 MB of minute 10; no oops or warning from rtw88 | STOP, DISCARD |
| **H-STAB-2** `8189fs` baseline | Attribute the onboard warning (S8) | 2 h with the dongle unplugged and rtw88 unloaded (`DOORS_USBWIFI_ENABLE=0` or `S42doors-usbwifi stop`), wlan0 in normal use; then 2 h with the dongle in and idle; then 2 h AIR survey; count `rtw_lps_state_chk` warnings | Either the same rate without the adapter (onboard, unrelated) or only with it | **Pass** = attribution written as VERIFIED with counts; no driver change | `S42doors-usbwifi start`; default file back; base state |
| **H-IMG** the image with `doors-rtw88` | Packaging in a real image | Only after the owner approves an image build and flash: build `k230_pocketos_defconfig`; check `/lib/modules/6.6.36/updates/rtw88/*.ko`, `modules.dep`, `/lib/firmware/rtw88/rtw8822b_fw.bin` sha256 `378ff7b4…`, `/usr/share/licenses/doors-rtw88/`, `S42doors-usbwifi` order after S40; cold boot with and without the dongle | Driver loaded after `8189fs`; `wlan0` onboard; adapter `wlan2`, down | **Pass**: all present by hash; AIR W1 G2-G3 pass on the image | Reflash the previous image (owner) |

## Results, Unit B, 2026-12-28

Doors 0.7.0 at `0f45b417`, RTL8822BU on U1, `wlan0` associated on CH 1. The
helper and its tuner ran as shipped; a second packet socket on `psk-mon0`
counted beside them and stored nothing. Reception is the owner's access point's
beacons against its TSF and beacon interval. Only counts were kept. Figures are
VERIFIED for this unit, place and hour.

**H-AIR-1: not passed; the channel is the likely cause, not proven.** 30 s a
run on CH 1 (the plan says 60), 25 s on CH 6 and 11. First (a) and (b), the
adapter in U1:

| Channel | `wlan0` up | `wlan0` off |
| --- | --- | --- |
| 1 | 61.4 %, 38.7 % | 43.2 %, 42.5 % |
| 6 (no access point of the owner's; the best three others) | 14.9-50.9 % | 18.9-42.2 % |
| 11 | 76.9 % | 76.5 % |

- Turning the onboard radio off did not improve reception: it is not the cause.
- **A flaw in the CH 1 row:** the owner has two access points that change
  channel by themselves, at times both on CH 1. The runs counted the strongest
  one by network name, so they may not all be of the same one. CH 11 had one.

(d), the adapter on an extension, 09:04Z. It enumerated behind a USB hub (VIA
Labs, 2109:2817), so this is not the plain cable the plan names.

| Channel | Owner's access point | The best other |
| --- | --- | --- |
| 1, three runs | 8.2 %, 9.4 %, 9.0 % at -50 dBm | 49.5 %, 55.6 %, 61.7 % at -55 to -65 dBm |
| 6 | 68.5 % | 63.9 % |
| 11, two runs | none there | 92.6 %, 89.3 % |
| 36 | 97.6 % | 99.7 % |

Then 18 s on CH 1 with the two access points told apart, in the same run:

| Owner's access point | Signal | Beacon rate, length | Reception |
| --- | --- | --- | --- |
| one | -49 dBm | 6 Mb/s, 315 bytes | 61.7 % |
| the other | -50 dBm | 6 Mb/s, 315 bytes | 3.0 % |

- Moving the adapter away from the unit did not bring 2.4 GHz to 5 GHz's level:
  U1's placement is not the main cause.
- Two senders alike in signal, rate and length, 62 % and 3 % at the same time:
  a loss in the USB path or a deaf receiver would hit both. It points to what
  is on the air at each one's moment (collisions, a busy channel), or to an
  access point that sends fewer beacons. ASSUMED until a reference receiver
  counts the same beacons.
- The access points themselves say the channel is busy. 147 of 167 heard in
  55 s send BSS Load, their own measure of channel use. The medians from a
  40 s survey: CH 1 73 % (34 access points), CH 6 65 % (24), CH 11 49 % (24),
  CH 36 7 % (10), CH 149 2 % (3). Reception falls in the same order. This
  supports the channel as the cause (S2) without proving it.
- Not run: (c) `wlan0` on 5 GHz, (e) the reference receiver.
- For W2: on 2.4 GHz a low count says nothing about an access point, not even a
  strong one.

**H-AIR-2: passed**, at 60 s a channel (the plan says 120).

| Channel | Reception | Frames | With another frequency | FCS-bad | `rx_dropped` |
| --- | --- | --- | --- | --- | --- |
| 36 | 98.8 % (579 of 586) | 8,753 | 0 | 0 | +0 |
| 149 | 99.0 % (580 of 586) | 2,705 | 0 | 0 | +0 |

S11 stays open: `rx_dropped` did not move here, and rose by 2 in one hopping
run without an FCS-bad frame.

**H-AIR-3: the share passes; the labels were wrong, and are corrected in the
tables.** Eight channels at 250 ms.

- 300 s: listening share 12.48-12.58 % a channel, 12.5 % planned.
- 300 s: 371 of 20,972 beacons (1.8 %) carried the next channel's label.
- 100 s: more than 1 % of the beacons of 26 of 41 access points, 3.3 % at worst.
- 100 s: 119 of 120 came within 5 ms of the new label, the last at 5.3 ms.
- The helper's beacons per channel against the count by the access points' own
  channel, summed over the channels: the shipped helper was 55 off in 60 s; with
  the correction (settle time 5 ms) 15 in 60 s and 7 in 100 s. The settle time
  was then set to 10 ms, which is host-tested and not run on the unit.

**G1, the helper on synthetic traffic** (`synth:2000`, 25 s, twice each):

| | CPU of the hart | RSS | Lost |
| --- | --- | --- | --- |
| no mark | 1.92 %, 1.96 % | 14,464 kB | 0 |
| eight marks | 1.92 %, 1.96 % | 14,592 kB | 0 |

`pos-capture bench`, three runs: the engine adds 35-46 ns a frame (budget
150 ns), about 0.01 % of the hart at 2,000 a second. Not measured: the shell's
share, real traffic at line rate, and H-WHEN's counts against controlled traffic.

The `rtw_lps_state_chk` warnings did not increase during H-AIR-1 and H-AIR-2
(16 before and after).

**AIR W2 (ADR-016 amendment 17), Unit B, 2026-12-28.** The built helper ran from a temporary folder beside a second
counter on the same interface, receive only, counts only; nothing was installed. VERIFIED for that unit, place and hour.

| | Access points compared | HEARD against the counter, same seconds: median, largest | CPU of the hart |
| --- | --- | --- | --- |
| CH 1, 60 s | 32 | 0.37, 1.28 points | 0.20 % (the installed helper: 0.17 %, another minute) |
| CH 6, 60 s | 27 | 0.18, 1.06 points | 0.20 % |
| CH 36, 60 s | 15 | 0.18, 0.71 points | 0.27 % |

Two points were asked for: passed. Two faults were found on the way and corrected:

- **Hopping read up to 107 %.** The tuner's time leaves out the 16 ms a channel change takes, in which the radio still
  hears the old channel. A visit now lasts from one change to the next: 102 % at most.
- **A plan of one channel could miss its channel for the whole capture**, when the tuner's first two lines came in one
  read. LISTENING ON then said `-`. Older than W2, and tested now (`tests/pos_capture_air_test.py`).

No fact came up in these minutes. Not run: tests 2 to 5 of the amendment (an own access point changing channel, a second
own network with one name, ten own leaves, an hour in ordinary use).

## Order and stop rules

- **Order:**
  1. H-ETH-1 and H-ETH-2;
  2. H-PROMISC, then H-SPAN;
  3. H-AIR-1, H-AIR-2, H-AIR-3, H-AIR-4;
  4. H-WHEN;
  5. H-PERSIST;
  6. H-STAB-1 and H-STAB-2;
  7. H-IMG, when approved.
- **Stop rules:**
  - A helper killed by its filter: stop.
  - A kernel oops: stop.
  - An interface left in an unexpected state, such as promiscuous or monitor: stop.
  - Any change on the owner's LAN beyond the test segment: stop.
  - After a stop, restore and report before going on.
