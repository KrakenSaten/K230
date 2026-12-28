# PacketShark R2: vantage and trust

Research report, 2026-12-02. Host only: no unit was touched, nothing was
installed, no image was built. Base: master `eda03ce8` (AIR W1 #198 and R1
#199 merged).

The question: **can PacketShark's measurements be trusted under realistic
operating conditions, and where do they stop being trustworthy?**

Short answer: the instrument is honest about what happens **inside the unit
above the kernel's packet socket**: helper shedding, HOLD, ring expiry, capture
filters and kernel ring drops are counted and carried into the summary, the
evidence pages and the session record. Several losses are **invisible to it**:

- below that socket, in the NIC, the USB driver and the radio;
- on the air;
- at a switch's mirror port.

The words `EVERY FRAME SEEN` can therefore be true on the unit while frames were
missed. Line rate has never been measured on hardware. Promiscuous mode, and
with it SPAN visibility, is still not offered. The 2.4 GHz AIR shortfall is
measured but not explained.

Evidence classes follow AGENTS.md:

- **VERIFIED**: measured on a unit or run here.
- **DOCUMENTED**: read in the pinned sources: kernel `7d4e1f44` (6.6.36), libpcap 1.10.5, Buildroot 2025.02.1.
- **ASSUMED**: inference or estimate, not shown.

---

## 1. Verified technical baseline

### 1.1 Capture path (Ethernet and managed Wi-Fi)

| Item | Value | Class |
| --- | --- | --- |
| Socket | libpcap 1.10.5, TPACKET_V3, 4 MiB kernel ring, 100 ms block timeout, snaplen 65535, nanosecond stamps, non-blocking (`ppc_source_pcap.c`) | DOCUMENTED (code) |
| Helper loop | one thread, `poll()`; at most 32 dispatches × 256 frames per wake; stats every 250 ms; nice 5 | DOCUMENTED (code) |
| Shedding | after 50 dispatches in a row come back full (12,800 frames), frames are counted, not stored or analysed, until one comes back short | DOCUMENTED (code) |
| Store | 65,536 summary records, 16 MiB byte ring, 8 pins | DOCUMENTED (code) |
| Losses the helper counts | `kdrop` = `ps_drop` (socket ring full, `tp_drops`); `ifdrop` = growth of `rx_missed_errors + rx_fifo_errors` in sysfs since open | DOCUMENTED (libpcap `pcap-linux.c` 774-775, 1418-1473) |
| Eth NIC | RTL8152 USB, 100 Mb/s, `CONFIG_USB_RTL8152=y` | VERIFIED (units), DOCUMENTED (.config) |
| Confinement | uid 65532, no capabilities, `no_new_privs`, own netns, seccomp: socket receive-only, no `setsockopt` after the drop | VERIFIED (Unit A, Unit B) |
| Promiscuous | the helper accepts the flag (set by `pcap_activate` before the drop, as a `PACKET_MR_PROMISC` membership); the app always sends OFF | DOCUMENTED (code), VERIFIED never set (Unit A, flags `0x1003`) |

### 1.2 Measured load: everything PacketShark has seen on hardware

| Run | Rate | Drops / shed | CPU (helper / shell, % of hart) | Class |
| --- | --- | --- | --- | --- |
| Unit A eth0, quiet LAN | tens of pps | 0 / 0 | 0.05 / 1.3 | VERIFIED |
| Unit A eth0, N1.0 | ~206 pps peak, 10,194 pkts in 10 min | 0 / 0 | 0.17-0.3 / 2-8 | VERIFIED |
| Unit B wlan0 download (M10) | ~1,100 pps, 10 Mbit/s, 45 s | 0 / 0 | 0.2 / 3.4 | VERIFIED |
| Unit B `synth:8000` | 8,020 pps, **generated inside the helper** | 0 / 0 | 0.9 / 1.6 | VERIFIED, but no kernel or NIC path |
| Unit A `synth`, rings full (P3) | ~19,860 pps, **in the helper** | 0 / 0 | peak RSS 23.2 MB | VERIFIED, no kernel path |
| Unit B AIR survey G12 | ~151 fps mean, 30.6 min | 0 / 0 | ~1 / ~3 | VERIFIED |
| Unit B AIR, driver gate | bursts ~580 fps (ch 44) | 0 kernel drops | - | VERIFIED |
| C908 bench | decode 158-160 ns; decode + store 688-742 ns; libpcap dispatch not included | - | - | VERIFIED |
| Host bench | +2-4 ns a frame for WHEN; +8-10 ns for network tables + history | - | - | VERIFIED (host only) |

**The highest real (kernel-path) rate PacketShark has ever been measured at is
about 1,100 pps.** Every higher figure comes from the synthetic source, which
skips libpcap, the socket ring, the NIC and the driver.

### 1.3 AIR (W1)

| Item | Value | Class |
| --- | --- | --- |
| Adapter | RTL8822BU (2357:0138) on U1, rtw88 of kernel 6.6.36 built as external modules; firmware 27.2.0 (linux-firmware 20250211) | VERIFIED |
| Mode | monitor-only phy (`psk-mon0`), radiotap (DLT 127), FCS included, no VHT field, no noise field | VERIFIED |
| Tuner | a separate process, uid 0 with CAP_NET_ADMIN only, seccomp; nl80211 set channel; dwell 250 ms; retune 10-20 ms | VERIFIED |
| Reception, own AP beacons | 5 GHz ch 36: 96.7 % (driver gate), 99.7 % (G7). 2.4 GHz ch 1: **62 %** (same at HT20 and no HT) | VERIFIED |
| Host-side loss | 42,386 on the interface, 42,382 captured, 0 kernel drops; netdev `rx_dropped` +4 | VERIFIED |
| Stability | 30.6 min soak flat; unplug during capture ends it cleanly (G11, after the fix in `63461d77`) | VERIFIED |
| Onboard `8189fs` warning | `rtw_lps_state_chk` warning, 3 times in about 2 h of AIR testing, once with no capture running | VERIFIED (occurrence), cause not attributed |

### 1.4 Packaging (`doors-rtw88`)

Checked here on 2026-12-02 with focused checks, without an image build.

| Check | Result | Class |
| --- | --- | --- |
| Enabled in the image | `BR2_PACKAGE_DOORS_RTW88=y` in `platforms/k230/configs/k230_pocketos.fragment`; `apply_to_sdk.sh` copies the six files and sources `Config.in` | VERIFIED (repo) |
| Kernel preconditions | pinned tree `.config`: `CONFIG_MAC80211=y`, `CONFIG_CFG80211=y`, no `CONFIG_MODVERSIONS`, no `CONFIG_RTW88`, no module signing; `rtw8822bu.c` lists 2357:0138; release 6.6.36 | VERIFIED (SDK tree) |
| Doors kernel patches | 0070-0075 touch only DRM drivers and device trees: no header or ABI that rtw88 uses | VERIFIED (patch listing) |
| Firmware | Buildroot 2025.02.1 `linux-firmware` 20250211, `RTL_RTW88` installs `rtw88/rtw*.bin`; licence hash in `doors-rtw88.hash` equals Buildroot's own (`a6135166…`) | VERIFIED |
| depmod | Buildroot's `LINUX_RUN_DEPMOD` finalize hook with host-kmod covers `updates/rtw88` | DOCUMENTED (linux.mk 567-573) |
| Licence notices | rtw88 SPDX `GPL-2.0 OR BSD-3-Clause`; firmware licence installed to `/usr/share/licenses/doors-rtw88/`; `package_sync_test.sh` checks the hook | VERIFIED (repo) |
| What Unit B ran | the AIR kits' four `.ko` are byte-identical to the SDK package build of 2026-11-30 (`~/work/air-w1/pkg-out`): the gate exercised the package's modules, not a side build | VERIFIED (sha256) |
| Reproducibility | the same external build twice in one directory: identical. In another directory, `rtw88_core.ko` and `rtw88_8822b.ko` differ (absolute `__FILE__` paths from `WARN` sites, also after `strip --strip-debug`). `rtw88_usb.ko` and `rtw88_8822bu.ko` do not differ. The build path is part of the module's bytes | VERIFIED (here, `C:/K230-artifacts/psk-r2/repro.sh`) |
| Image build with the package, flashed | never done | - |

---

## 2. Confirmed limitations

Each limitation is deliberate, technical or unresolved, as marked.

1. **Losses below the socket are not counted (technical, unresolved).**
   - `ifdrop` reads only `rx_missed_errors` and `rx_fifo_errors`.
     - The pinned r8152 never sets either: its hardware tally `rx_missed` is reachable only through `ethtool -S` (r8152.c 8843, 8881).
     - mac80211 and rtw88 set neither.
     - **On both of Doors' capture NICs `ifdrop` is structurally 0** (DOCUMENTED).
   - rtw88 6.6's USB receive path frees frames silently: a full `rx_queue` (512) logs only `dev_dbg`, and nothing increments a counter (usb.c 567-570) (DOCUMENTED).
   - A failed 32 KiB `GFP_ATOMIC` allocation leaves that URB **unsubmitted for good**, one of four (usb.c 587-589) (DOCUMENTED). What that does to reception is suspected issue S5.
   - So `LOST` means "dropped at the socket ring". `EVERY FRAME SEEN` means "no socket-ring drop, no shedding, no HOLD", not "every frame on the wire or the air".
2. **The air is sampled (technical, deliberate design).**
   - One radio, one channel at a time.
   - A survey hears roughly 1/N of each channel's time, minus 10-20 ms of retune per hop.
   - Even on a fixed channel, 2.4 GHz reception of the owner's AP was 62 % (VERIFIED).
   - The summary's LIMITS says `ONE CHANNEL AT A TIME`. Neither the summary nor the record says that frames on the listened channel can be missed on the air: `COVERAGE` can read `EVERY FRAME SEEN` on a capture that heard 62 % of the beacons it was sent.
3. **Switch-port vantage (deliberate).** Without promiscuous mode an interface sees broadcast, multicast and its own traffic (VERIFIED Unit A). Promiscuous mode is held back by ADR-016's constraint until the kernel's reversion of the flag is verified on the RTL8152 (deliberate, unresolved). Nothing technical blocks it:
   - The flag is a socket membership set before the drop.
   - The seccomp filter is not in the way.
   - It needs no change to a security boundary.
   - What remains is hardware verification and a UI decision.
4. **A SPAN port is useless today (follows from 3).** Mirrored unicast for other MACs is discarded by the NIC's address filter without promiscuous mode. When promiscuous mode comes, two losses stay invisible to PacketShark (ASSUMED, standard switch behaviour; the second is limitation 1):
   - A 100 Mb/s port mirroring faster or several ports **loses at the switch**.
   - Overruns in the RTL8152 are not counted either.
5. **Line rate is unmeasured (unresolved).** Derived from the constants, not measured (ASSUMED):
   - **Socket ring.** The 4 MiB TPACKET_V3 ring holds about 0.3 s of full-size frames at 100 Mb/s (about 8,100 fps), or about 0.2 s of minimum-size frames (about 148,800 fps).
   - **Helper cost.** The per-frame cost is about 1-2 µs (decode + store 0.74 µs measured, plus analyses and libpcap). Full-size line rate would then cost the helper about 1.5-2 % of the hart. Minimum-size line rate would cost about 25-30 %, before the kernel's own softirq cost for a USB NIC, which is unknown and likely larger.
   - **Where it breaks first.** The first bottleneck at small frames is expected below the helper, in the r8152 and USB softirq path. That loss is counted nowhere (limitation 1).
6. **Buffer horizon under load (technical, deliberate).**
   - At 8,000 fps the 65,536-record ring holds about 8 s. Under FULL the 16 MiB byte ring holds about 1.3 s of full-size frames.
   - SAVE writes only what is still held. The record says what expired, and the summary says `LEFT THE BUFFER`.
   - A capture at load is therefore a recent window, not a session.
   - The evidence history (2,048 observations) shortens a mark's window above about 34 relevant messages a second (documented in PACKETSHARK.md §10).
7. **GRO (technical, unresolved).**
   - The r8152 hands frames to GRO, and packet taps see merged records. Packet counts, sizes and gaps then describe records, not wire frames.
   - The decoder labels them `[GRO]`.
   - Whether they occur at the unit's rates has never been looked at.
8. **Timestamps carry USB batching (technical).** Stamps are taken when the kernel receives the frame, after USB transfer and the NIC's own aggregation (ASSUMED). Sub-millisecond gaps are not wire gaps. Millisecond-scale DNS answer times are unaffected in practice.
9. **AIR radiotap channel is the driver's current channel, not the frame's (technical).**
   - rtw88 6.6 fills `rx_status->freq` from `hw->conf.chandef` when the frame is processed (rx.c 159-160) (DOCUMENTED).
   - Per-channel frame counts use that frequency.
   - Access points take their channel from the beacon's DS parameter set when present (`ppc_air.c` 1152-1155), so NEARBY's channel column is not affected.
10. **No VHT rate, no noise floor in radiotap (technical).** These come from the driver, as measured in the driver gate.
11. **SAVE durability (technical, minor; fixed in R3, pull request #204: the folder is synced after the renames and abandoned parts are swept at START, `pos_capture.c` `parts_sweep`; the text below is the finding as it was written).** SAVE `fsync`s each file and then `renameat`s it, but never `fsync`s the folder. On ext4 a power loss within the journal's commit interval may lose a rename that the app had already reported done (ASSUMED, standard ext4 semantics). A power loss mid-save leaves `.capture-….part` files: they are hidden from the app's list, nothing removes them, and under FULL they may hold payload and network names.
12. **WHEN (deliberate).** Observation-only, verdicts off. Known engine findings:
    - E2: an asymmetric return path reads as fewer DNS answers, with quality "good", 4 of 4 times. The face's wording covers it.
    - E1: a wrong reason on bursty rates.
    - Abstention on 17 % of healthy windows, and on all DHCP fault windows.
    - Its cost has been measured on the host only (G1 open).
    - Its code ran on Unit B in R1's validation, but neither its cost nor its figures against controlled traffic were checked there.

---

## 3. Suspected issues that need hardware evidence

Each is a hypothesis. None is a confirmed defect, and no driver was changed.

| # | Suspicion | Why suspected | What would settle it | Gate test |
| --- | --- | --- | --- | --- |
| S1 | **The 2.4 GHz shortfall (62 %) is caused by the unit itself**, through one of: desense from the onboard rtl8189fs (associated on 2.4 GHz a few cm away); antenna time sharing in rtw88's coexistence logic on 2.4 GHz; board or USB noise at U1. **The onboard radio's association is refuted as the cause on Unit B, 2026-12-28** (H-AIR-1 b), and U1's placement is not the main one (d); S2 is the likelier | 5 GHz is 96.7-99.7 % on the same unit; 2.4 GHz is the same at HT20 and no HT; the onboard radio was on 2.4 GHz during the test (M10 notes) | the same ch 1 beacon count with: wlan0 down; wlan0 on 5 GHz; the dongle on a 30 cm USB extension; and on a PC with the same dongle as reference | H-AIR-1 |
| S2 | The 2.4 GHz shortfall is the channel, not the unit | ch 1 was heavily used (RTS/CTS); a monitor decodes only what it hears cleanly | the PC reference at the same spot and time reads about 62 % as well | H-AIR-1 |
| S3 | **Channel labels near a hop are wrong**. **Confirmed on Unit B, 2026-12-28** (H-AIR-3) | radiotap freq is the driver's current channel at processing time (§2.9); frames queued in 4 URBs and the rx work queue at a retune get the new channel | a survey where one AP's beacons (DS IE says channel X) are counted under another radiotap frequency; expected share ≈ queue latency / dwell | H-AIR-3 |
| S4 | **Silent driver-level loss on AIR at high frame rates** (rx_queue overflow, URB starvation) | DOCUMENTED code paths with no counter (§2.1); highest load seen was about 580 fps | a busy channel or a controlled frame source near saturation: compare frames counted by a reference sniffer with the unit's, watch `rx_dropped` and `dev_dbg` with dynamic debug | H-AIR-4 |
| S5 | **URB starvation after an allocation failure** (fewer than 4 URBs in flight until the driver reloads) | usb.c 587-589: no resubmission and no retry | a long busy soak under memory pressure; the frame rate stepping down and staying down while the channel stays busy | H-AIR-4, H-STAB |
| S6 | **r8152 drops at minimum-size line rate, invisible to PacketShark** | §2.1, §2.5 | `ethtool -S eth0` `rx_missed` (if `ethtool` is present) or a reference counter on the switch, against PacketShark's count | H-ETH-1 |
| S7 | **GRO records at load** | r8152 uses NAPI GRO | a TCP bulk transfer to the unit: `[GRO]` rows and wire size over MTU | H-ETH-2 |
| S8 | **The onboard `8189fs` warning comes with the USB adapter or AIR** | 3 times in ~2 h of AIR testing, once without a capture; no baseline | a 2 h baseline with the dongle unplugged and rtw88 unloaded, then the same with it loaded and idle | H-STAB-2 |
| S9 | **Promiscuous mode reverts on socket close on the RTL8152** | DOCUMENTED (packet(7)), ADR-016's open condition | flags before, during, after STOP, after `kill -9`, after unplug | H-PROMISC |
| S10 | WHEN's cost at load is small on the C908 (host: +2-4 ns a frame) | the ratio of host to C908 bench figures is about 5-8×, suggesting under 50 ns a frame | `pos-capture bench` on the unit, and helper CPU at controlled rates with and without marks | H-WHEN |
| S11 | The netdev `rx_dropped` +4 in the monitor soak is mac80211 discarding frames it cannot hand up (e.g. bad FCS or a malformed header) | unexplained in the driver gate | read `rx_dropped` before and after each AIR test; correlate with the FCS-bad flag in radiotap | H-AIR-2 |

---

## 4. Recommended fixes, ranked

Ranked by what they do for trust. None is implemented in this branch.

1. **Done in R3** (pull request #204, merged 2026-12-02). **Say what "seen" covers** (summary, evidence, record; small, host-testable). This is the most important fix:
   - Replace `EVERY FRAME SEEN` with wording that names the scope, e.g. `NO LOSS ON THIS UNIT`.
   - Add record limitations:
     - `losses_below_socket_not_counted`, always;
     - `air_reception_partial`, always for AIR;
     - `mirror_port_losses_not_counted`, once promiscuous mode exists.
   - This needs the owner's wording decision and a DS amendment; the schema stays at version 1, because only limitation words are added.
2. **Run the line-rate gate before any new detector.** Every finding, the WHEN figures and the record's coverage rest on the assumption of no unseen loss at the unit's real rates. It has never been tested above about 1,100 pps. This is H-ETH-1 and H-ETH-2.
3. **Verify promiscuous reversion on the RTL8152, then decide on offering it** (H-PROMISC; ADR-016 condition). No security boundary changes: the flag is set before the drop. What it needs:
   - a setup row;
   - a sheet that says what a mirror port shows and what it cannot count;
   - the record field `promiscuous` (already there).
4. **Isolate the 2.4 GHz shortfall** (H-AIR-1) before AIR is used for anything that counts on 2.4 GHz, such as joins and leaves. If S1 holds, the cheapest remedy is procedural: an extension cable, or wlan0 on 5 GHz during AIR captures, said on the LISTEN sheet. No driver change.
5. **Read the NIC's own counters where they exist.** Where the r8152 tally or the netdev `rx_dropped` can be read without new privilege, carry it as a separate, labelled figure, not folded into `LOST`. For example, the shell or sysd reads sysfs `rx_dropped` before START and after STOP, outside the confined helper. Needs a protocol and record decision.
6. **Done in R3** (pull request #204; H-PERSIST passed on Unit B, PACKETSHARK.md §9.21). **SAVE durability.**
   - `fsync` the captures folder after the renames.
   - At START, remove stale `.capture-*.part` files left by a crash. That is a small change inside the helper's existing folder descriptor and filter: `unlinkat` is already used.
   - Host-testable.
7. **Hop-boundary attribution.** S3 was confirmed on 2026-12-28, and the tables now book a late frame of a known access point to the channel just left (`heard_at` in `ppc_air.c`). Frames that name no known access point keep the radio's label, and so do the stored bytes and the packet list. As planned: if S3 is confirmed, discount the first frames after a retune, or attribute by the tuner's timeline instead of radiotap. Decide only on evidence.
8. **rtw88 receive path.** If S4 or S5 is confirmed on hardware, propose a backport of upstream's later USB receive work, such as the RX aggregation support of 2024 (commits `df3d8f46`, `002a5db9`, `4aefde40`). It needs an AGENTS.md dependency proposal; it is not a silent change.
9. **Reproducible module paths.** Build `doors-rtw88` with `KCFLAGS=-fmacro-prefix-map=$(@D)/=` (or the equivalent `-ffile-prefix-map`). Its modules would then not depend on the output directory. Low priority: the kernel tree is pinned, and only same-path rebuilds need to match.

---

## 5. Hardware validation checklist

The full gate, with purpose, expected result, acceptance criteria and rollback for every test, is
[docs/hardware/PACKETSHARK_R2_GATE.md](../../hardware/PACKETSHARK_R2_GATE.md).
In summary:

| Test | Covers |
| --- | --- |
| H-ETH-1 | Ethernet throughput: loss onset, helper and shell CPU, shedding, at 1k / 8k / 30k / 80k / 148k fps |
| H-ETH-2 | GRO and timestamps under TCP bulk |
| H-PROMISC | Promiscuous membership and its reversion on the RTL8152 (STOP, `kill -9`, unplug) |
| H-SPAN | Mirror-port visibility, and over-subscription at the switch |
| H-AIR-1 | 2.4 GHz reception: the four controls of S1 and a PC reference |
| H-AIR-2 | 5 GHz reception repeat; radiotap fields; `rx_dropped` |
| H-AIR-3 | Hop timing and labels at a hop |
| H-AIR-4 | AIR under high frame rates, driver-level loss |
| H-WHEN | WHEN's cost (G1) and its figures against controlled traffic |
| H-PERSIST | SAVE and the record after a loaded capture; power loss during SAVE |
| H-STAB-1, H-STAB-2 | Driver soak; the `8189fs` baseline |
| H-IMG | The image built with `doors-rtw88` (only with the owner's approval of a build and flash) |

---

## 6. Risks for future development

- **Detectors on unseen loss.** Every new detector inherits the blind spots of §2.1. A detector built before H-ETH-1 may be calibrated on a capture that silently lost frames. Its false positives, for example "unanswered" or "retransmitted", would then be artefacts of the vantage.
- **Trusting AIR counts.** Joins, leaves, station counts and the absence of a frame are weak evidence at 62 % reception (G9's missing LEAVE was a likely example). Any AIR W2 signal, such as deauthentication bursts, depends on S1-S4.
- **The record is durable evidence.** R1 made the account portable. Over-confident wording in it, like `every frame seen`, now leaves the unit inside a file. Fix 1 matters more after R1 than before.
- **The driver is pinned old.** rtw88's USB path in 6.6 predates upstream's 2024 receive work. A kernel or driver change needs a proposal (AGENTS.md), and the AIR gate must be re-run after it.
- **No MODVERSIONS.** The modules load on a vermagic match alone. This is safe while the package builds against the image's own tree, as `doors-rtw88.mk` does. It is unsafe for kits built against one tree and loaded into another. The kits so far used the pinned tree (VERIFIED, §1.4).
- **The two units differ.** Unit B is on a 0.3.6 base image with replaced binaries; Unit A is on 0.4.0. No R2 result should be generalised from one unit without saying so.
- **Synthetic figures look like capacity.** The 8,000 and 19,860 pps runs never touched the kernel path. Quoting them as throughput would overstate the instrument.

---

## 7. Recommendation for the next milestone

**R3: Line-rate and vantage gate, no new features.**

1. Done in R3 (pull request #204, merged 2026-12-02): fix 1 (wording and record limitations) and fix 6 (SAVE durability). Both are small, host-testable, and need an owner decision on wording.
2. Run the hardware gate in this order:
   - H-ETH-1, H-ETH-2;
   - H-PROMISC;
   - H-AIR-1;
   - H-AIR-3, H-AIR-4;
   - H-WHEN;
   - H-PERSIST;
   - H-STAB-2.
   This needs an authorised, isolated traffic source: a PC on a dedicated switch or a direct cable, not the owner's LAN, a managed switch with a mirror port, a USB extension cable, and a second monitor-capable reference (a PC with the same dongle).
3. Then decide, on the evidence:
   - whether promiscuous mode, and a mirror-port mode, are offered;
   - whether AIR's 2.4 GHz figures need a stated reliability or a procedural fix;
   - whether an rtw88 backport is proposed.

New detectors, AIR W2 and NEURAL verdicts should wait for step 2's results.

---

## Appendix: what was run for this report

- Read:
  - ADR-016 and amendments 1, 4, 5;
  - PACKETSHARK.md §2-§10;
  - WIFI_MONITOR.md, AIR_W1_GATE.md, USB_WIFI_MONITOR_GATE.md;
  - neural/N1.2.md, SESSION_RECORD.md;
  - `ppc_source_pcap.c`, `pos_capture.c` (loop, shedding, SAVE), `capture_tune.c`, `ppc_air.c` (channel attribution), `ppc_report.c` (limitations).
- Read in the pinned sources:
  - libpcap 1.10.5 `pcap-linux.c` (drop accounting);
  - kernel 6.6.36: `r8152.c`, `rtw88/usb.[ch]`, `rtw88/rx.c`, `.config`;
  - Buildroot 2025.02.1: `linux-firmware.mk`, `linux.mk`.
- Built: the four rtw88 modules three times against the pinned tree (`repro.sh`). Compared them with the SDK package build and with the AIR kits (sha256).
- Upstream rtw88 history: a web search for Bitterblue Smith's 2024 USB RX aggregation commits, cited by commit id only.
- Not run:
  - no image build;
  - no PacketShark suite (no code changed);
  - nothing on Unit A or Unit B.
