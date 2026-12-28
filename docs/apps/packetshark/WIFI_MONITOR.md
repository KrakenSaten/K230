# PacketShark: Wi-Fi monitor capture on a USB adapter (AIR)

Status: **W1 implemented, merged by pull request KrakenSaten/K230#198 on 2026-12-01 and in Doors 0.6.0**; the rules it depends on,
ADR-016 amendment 4, were **accepted** by the owner on 2026-12-01, and the
Unit B gate (`docs/hardware/AIR_W1_GATE.md`) is run: 13 of 14 checks pass,
G9 partly (G11, the unplug, passed on 2026-12-01 after a fix). Date: 2026-11-30, revised 2026-12-01.
A merge-readiness review on 2026-12-01 fixed three ways a real station
address could reach the stored copy (a bandwidth-signalling TA, a control
wrapper's carried TA) or be read wrongly, and the tuner's handling of a
refused channel; see `AIR_W1_GATE.md`, "Follow-up review". Sections 3 to 5
are the proposal as written before the code; where W1 differs, the code
(`ppc_air.h`) and ADR-016 amendment 4 are what hold.

## W1 as built (2026-11-30)

| Part | Where | Host evidence |
| --- | --- | --- |
| Driver in the image, no new kernel | `platforms/k230/package/doors-rtw88` (external modules of the kernel tree's rtw88, linux-firmware's rtw88 set, `S42doors-usbwifi` after the onboard Wi-Fi) | Built with Buildroot in the SDK against the pinned tree (vermagic 6.6.36, alias 2357:0138); the image build with linux-firmware not run |
| Radiotap, 802.11, pseudonyms, keep rule, tables | `core/pocketpcap/ppc_air.[ch]` | `tests/ppc_air_test.c`: 67 checks, the privacy invariant over 20000 frames, every cut length, a 300000-frame mutation fuzz |
| Rows, INSPECT, view, pcap 127, synthair | `ppc_format.c`, `ppc_dissect.c`, `ppc_view.c`, `ppc_pcapfile.c`, `ppc_source_synth.c` | the same, and the existing suites |
| Protocol 8 | `ppc_proto.[ch]` | `ppc_air_test`, `ppc_proto_test`, the evidence goldens |
| Tuner | `tools/capture/capture_tune.[ch]` (`pos-capture tune`) | message builders by test; the netlink path itself only on hardware (G5, G10) |
| Helper | `tools/capture/pos_capture.c` | an AIR session end to end with the fake tuner (test build) |
| App | `apps/packetshark/psk_air.[ch]`, `psk_app.c`, `ui/psk_live.c`, `ui/psk_netview.c`, `ui/psk_sheets.c`, `psk_ev.c`; sysd's `wifi_driver` | `tests/psk_air_test.c`; the shell's PacketShark app test |
| Lint | `tests/packetshark_lint.sh` | rules 22 to 27 as checks |

Not in W1, as planned: suspicious-behaviour signals and NEURAL observers
(W2), probe-request SSID display, any KPU work.
Hardware evidence: [USB_WIFI_MONITOR_GATE.md](../../hardware/USB_WIFI_MONITOR_GATE.md).
Binding context: ADR-002, ADR-016 with amendments 1–3,
[PACKETSHARK.md](../PACKETSHARK.md) §2a, §3 and §5, and [NEURAL.md](NEURAL.md).

## 1. Starting point

- The onboard rtl8189fs cannot do monitor mode (PACKETSHARK.md §2a,
  VERIFIED 2026-11-18).
- A TP-Link Archer T3U Plus (RTL8822BU, `2357:0138`) on U1, with the
  upstream rtw88 driver built for the Doors kernel, gives a monitor-only phy
  with radiotap on 2.4 GHz and 5 GHz. Retuning takes 10–20 ms. There was no
  host-side loss over an 8-minute hopping soak, and whole-system CPU was
  6.5 % (VERIFIED 2026-11-30, gate §4).
- Limits that shape the design:
  - Monitor needs the adapter's phy to itself.
  - One channel at a time.
  - The FCS is included in every frame.
  - No VHT radiotap field was seen.
  - 2.4 GHz reception was 62 % of our own AP's beacons, against 97 % on
    5 GHz; the cause is not yet isolated.
- PacketShark today is Ethernet-framed end to end:
  - `ppc_source_pcap.c` refuses anything but `DLT_EN10MB` (`notether`).
  - `ppc_pcapfile.c` reads and writes linktype 1 only.
  - The 80-byte `ppc_record`, the eight class counters, `ppc_signals`
    (TCP/DNS), `ppc_net` (DHCP/ARP) and N1's evidence are all L2/L3/L4
    Ethernet concepts.

## 2. Ethernet capture and Wi-Fi monitor capture are different instruments

| | Ethernet / managed Wi-Fi (today) | Wi-Fi monitor (proposed) |
| --- | --- | --- |
| What is seen | this device's traffic plus the LAN's broadcast | every 802.11 frame on one channel within range: other networks, other people's devices |
| Payload | decrypted IP | almost all data frames encrypted (protected bit); management and control frames in clear |
| Useful layers | ARP, DHCP, DNS, TCP | radiotap (RSSI, rate, channel), 802.11 header, management IEs |
| Privacy scope | own LAN | the neighbourhood: outside ADR-016's assumptions |
| Privilege during capture | none after the drop | the same, plus channel changes, which need `CAP_NET_ADMIN` over nl80211 |

The conclusion: **a separate source and decoder, with the existing
infrastructure shared.** The two modes do not mix in one session.

## 3. Architecture

```
 doors-shell                         pos-capture (one per START)            pos-capture --tune (child, no packet input)
  apps/packetshark                    ppc_source_pcap  DLT 127 allowed        nl80211 socket only, CAP_NET_ADMIN only
   setup: medium = AIR    <------->   ppc_decode80211  radiotap + 802.11  ->  80-byte record (same store, view, pins)
   same tabs, AIR words   lines       ppc_air          BSS / station /        hop schedule from argv, fixed table
                                                       channel tables         PDEATHSIG, own seccomp filter
                                      ppc_stats, ppc_store, ppc_view, ppc_proto, ppc_pcapfile (linktype 127)
```

### Shared, unchanged or lightly extended

- `ppc_store`: summary ring, byte ring and pins.
- `ppc_view`: the filter field matches the record's `src`/`dst` MAC slots.
- `ppc_stats`: counters and 1 s bins.
- `ppc_proto`: hello gains a `medium` word.
- SAVE.
- The helper spawn, lock, nice level, shed mode, privilege drop and
  netns.
- The NEURAL per-second series, as a new observer.

### New, helper-only (bounds-checked, allocation-free, fuzzed: ADR-016 rule 18)

**`ppc_decode80211.[ch]`** decodes:

- The radiotap walk: TSFT, Flags (FCS present, bad FCS), Rate, Channel,
  dBm signal, per-chain signal, MCS.
- The 802.11 frame control, the addresses, the sequence number, and the
  protected bit.
- These IEs: SSID, DS parameter set (channel), RSN/WPA (AKM and cipher
  suites only), HT/VHT capability presence, and the vendor OUI only.

It writes the same `ppc_record`. In an AIR session the record's fields carry:

| Field | Carries |
| --- | --- |
| `cls` | an AIR class set, positional like today's: MGMT, BEACON, PROBE, CTRL, DATA, PROTECTED, DEAUTH/DISASSOC, OTHER. Each session has one legend, chosen by `medium` |
| `src` | TA, the first 6 bytes |
| `dst` | RA, the first 6 bytes; the BSSID in bytes 8–13 |
| `a` | frequency << 16 \| (RSSI as uint8) << 8 \| subtype |
| `b` | sequence number |
| `info` | new `PPC_INFO_80211_*` sentences |

The record stays 80 bytes, and the shell needs no new parser.

**`ppc_air.[ch]`** holds one allocation at START, about 100 KiB:

- **BSS table (256).** BSSID, SSID (32), channel, security summary,
  first/last seen, beacon count, and the RSSI EWMA, min and max.
- **Station table (1,024).** A pseudonymous id (§5), the associated BSSID
  if seen, frame counts, RSSI, and the randomised-MAC flag.
- **Per-channel utilisation (39 channels; 48 as built).** Frames, bytes,
  airtime estimated from length and rate, and dwell time.
- **Event ring.** Deauth/disassoc bursts, and new BSSIDs on a known SSID.
  Not in W1: its events go to MARK's evidence (rule 29); bursts and
  same-SSID heuristics are W2.

As built, the record's fields differ from the table above: `ppc_air.h`
documents them.

`ppc_dissect` gains radiotap, 802.11 and IE layers, so INSPECT works
unchanged for the shell. `ppc_signals`, `ppc_net` and N1's DHCP/ARP/DNS
evidence do not run in an AIR session: there is no clear L3 to feed them.

### The channel tuner

Hopping cannot live in the capture helper. After amendment 3 it holds no
capability, cannot create sockets, and sits in its own network namespace.
nl80211 `SET_CHANNEL` and `NEW_INTERFACE` check `CAP_NET_ADMIN` against
both the socket opener and the caller, at send time. The proposal:

- `pos-capture` forks a tuner child before its own reduction. The tuner
  keeps `CAP_NET_ADMIN` only and one generic-netlink socket. It gets a
  seccomp filter of its own: `sendmsg`/`recvmsg` on that socket,
  `clock_nanosleep`, `exit`.
- The schedule is fixed by the START parameters: a single channel, or a
  hop list with a dwell time. It never parses frames.
- On START it makes the adapter monitor-only: it deletes the driver's
  managed vif and adds `psk-mon0` at HT20 or wider (gate §4: never "no HT").
  On STOP or exit it restores the managed vif.
- The capture side needs no channel synchronisation: every radiotap header
  carries its frequency.
  **Corrected 2026-12-28:** the header names the channel the driver is on when
  it hands the frame up, so up to about 5 ms after a hop it can name the next
  channel. The tables book such a frame of a known access point to the channel
  just left (H-AIR-3 in `../../hardware/PACKETSHARK_R2_GATE.md`).

Alternative: give monitor-phy ownership to `netd`, as the owner of Wi-Fi
under ADR-002. That is rejected for W1. It would put a long-lived process in
charge of a capture-capable radio, against ADR-016 rule 5's "no capture
capability unless START", and it couples PacketShark to `netd`'s release
cycle. Revisit this if background survey is ever wanted.

### Discovery of the adapter

- `pocketsys` / sysd list interfaces by `/sys/class/net`.
- The app classes interfaces by name prefix (`psk_app.c`, `psk_remote.c`
  `kinds`). It would show a new `air` kind for a phy whose driver offers
  monitor mode (nl80211 `GET_WIPHY` from the tuner, not the shell), and an
  "adapter busy" state when its vif is managed and UP.
- The onboard wlan0 stays with `netd`, untouched. The gate verified that
  the two radios coexist.

## 4. What the features are, and what is left out on purpose

| Item | Proposal | Status |
| --- | --- | --- |
| Raw 802.11 and radiotap | `ppc_decode80211`, FCS stripped by the Flags bit; bad-FCS frames counted and not stored | W1 |
| Nearby APs from beacons | BSS table: SSID, channel, security, RSSI and trend, beacon rate. Hidden SSIDs shown as hidden | W1 |
| Passive device discovery | station table from TA/SA of data and management frames. Pseudonymous ids. Randomised MACs flagged and counted, not de-randomised | W1 |
| Channel utilisation | frames, bytes, estimated airtime per channel per second; a survey view with hopping | W1 |
| Probe-request analysis | counted per channel and per pseudonymous station. Requested SSIDs **not shown** by default (§5) | W1 (counts), later (SSIDs, behind confirmation) |
| Suspicious behaviour | deauth/disassoc rate per BSSID; the same SSID from a new BSSID with different security or channel (evil-twin heuristic); an AP answering probes for many SSIDs (karma-like); beacon-rate anomalies. All receive-only detection; the app never acts | W2, as facts and not verdicts: [ADR-016 amendment 17](../../decisions/ADR-016-amendment-17-air-health.md). Name, channel and security are built; leaves wait for a test; beacon rates are left out |
| Incident Timeline / NEURAL | the AIR observers feed the engine's per-second series and ledger as observations with numerator, denominator and coverage (dwell-limited coverage made explicit: "saw 250 ms of every 2 s on ch 36"). MARK and WHEN work unchanged on those series | W2 |
| KPU-assisted anomaly detection | not before NEURAL's G4-N gate passes. The tables above are small and fit CPU. A KPU model would only be considered for RSSI-trace or traffic-rhythm shapes, behind the same review that governs the DNA encoder | not planned |
| Injection, deauth, active probing, cracking | **never**. Rule 2 of ADR-016 extends to the tuner: no transmit path (lint) | excluded |

Duplication avoided: no new store, filter engine, SAVE path, spawn code,
tab or line protocol. The work is one source capability, one decoder, one
analyst module, the tuner, and AIR words in existing screens.

## 5. Privacy: needs an ADR-016 amendment before any code

Monitor capture records people who never joined the owner's network. This
is a different privacy class from everything ADR-016 accepted. Proposed
rules for amendment 4:

1. Everything from ADR-016 still applies: START only, the visible state,
   the 15-minute stop, memory-bounded storage, SAVE only on request, no
   upload, no logging of content.
2. **Pseudonymous stations.** A station that is not a BSSID is shown as a
   short id: a keyed hash (as built: SipHash-2-4, rule 24) of the MAC
   under a random per-session key, never
   stored or saved. The full MAC appears only for the unit's own adapters
   and for BSSIDs.
3. **Probe-request SSIDs are not shown or kept by default.** Only counts
   are kept. Showing them needs a confirmation per session that says what
   they reveal.
4. **No cross-session identity.** Nothing links a station between sessions.
   There is no history file, no presence DNA for AIR stations, and no
   "seen before".
5. **SAVE in an AIR session** keeps radiotap and the 802.11 header and
   management frames. Data frame bodies are cut to the header unless the
   person confirms. Frames are encrypted anyway, but the length and timing
   are themselves metadata.
6. **Receive-only stays enforced by the kernel.** The capture socket is
   already write-blocked by amendment 3. The tuner's filter allows nl80211
   messages only, and the lint refuses `NL80211_CMD_FRAME`,
   `CMD_TRIGGER_SCAN` and any TX command in its source.
7. The setup screen states that monitor capture sees nearby networks and
   devices, and that it is for networks the person administers or is
   authorised to analyse. Whether passive capture of third-party
   management frames is lawful in each deployment is for the owner and
   legal counsel to decide; this document makes no legal claim.

## 6. Resources on the K230

- Measured: about 580 frames/s at the busiest channel; 0 kernel drops at
  ~90 frames/s average while hopping; tcpdump at 4.7 MB RSS; whole-system
  6.5 % CPU including 1,800 `iw` process forks. An in-process tuner costs
  less.
- The existing store bounds (65,536 records, 16 MiB bytes, 32 MiB total)
  hold an AIR session of minutes at these rates. Most stored bytes are
  management frames (100–400 B).
- The single hart is shared with the shell. The existing nice 5 and shed
  mode apply unchanged.
- USB: high speed on U1. The adapter declares 500 mA. Its power draw was
  not measured.

## 7. Proposed milestone: W1, "AIR: passive Wi-Fi survey"

Prerequisites (owner decisions):

- **P1.** ADR-016 amendment 4 (§5) accepted.
- **P2.** Image delta approved. Kernel `CONFIG_RTW88=m` and
  `CONFIG_RTW88_8822BU=m` (new kernel image, flash), or an external-module
  package against the shipped kernel. `linux-firmware` rtw88 (`rtw8822b`
  only), and its licence recorded (gate §7).
- **P3.** U1 is used as a host port for the adapter. A USB gadget on that
  port (RNDIS/ACM) is then unavailable while the adapter is attached.

Scope:

1. `ppc_source_pcap`: accept `DLT_IEEE802_11_RADIO` when the session's
   medium is AIR. A new `notradio` open error covers the mismatched case.
   The libpcap open is unchanged: receive-only, not promiscuous, since
   monitor needs no promiscuous membership.
2. `ppc_decode80211` and its dissector layers. A fuzz target. Synthetic
   802.11 frames in `ppc_source_synth`, so host tests, UI tests and the
   simulator run without third-party captures.
3. `ppc_air` tables and AIR words in LIVE, PACKETS, INSPECT and the
   network view: an AP list and a channel survey. No new tab.
4. The tuner child: fixed channel and hop list, monitor-only vif
   lifecycle, its own seccomp filter, and the lint.
5. `ppc_pcapfile`: linktype 127 read and write. SAVE with the AIR keep
   rules.
6. Host tests, plus a Unit B gate: setup, survey across 2.4 and 5 GHz,
   STOP restores the adapter, the 15-minute stop, SAVE, the helper killed
   mid-hop (the tuner dies and the vif is restored), and a 30-minute soak.

Out of W1:

- Suspicious-behaviour signals and NEURAL observers (W2).
- Probe-request SSID display.
- Any KPU work.
- Retesting the 2.4 GHz reception on an extension cable. Do this before
  W1's gate, because it decides whether 2.4 GHz numbers can be trusted.

## 8. Open items

- 2.4 GHz beacon reception at 62 % (gate §4): retest on a USB extension
  cable and with wlan0 moved to 5 GHz or down.
- No VHT radiotap field. Check rtw88's RX status for VHT on 6.6.36 before
  promising VHT rates in INSPECT.
- **A tuner killed outright** (`kill -9` of `pos-capture tune`, the OOM
  killer, a seccomp kill) cannot run its restore: `psk-mon0` stays and the
  adapter's own interface is gone. Setup then offers `psk-mon0` itself
  (LEFT LISTENING · START RESTORES IT); a capture on it makes it again and
  ends by putting the station back as the next free `wlanN` (rule 27).
  `S42doors-usbwifi restart`, a replug or a reboot also recover it.
  Killing the helper is handled (G10): the tuner then sees its pipe close.
- **What HEADERS keeps of management bodies** (rule 25, 2026-12-01): a
  beacon's and probe response's fixed fields and a fixed list of elements
  that describe the network; every other management frame its fixed fields
  alone. Elements that can carry a station's address or name (Wi-Fi 7
  Multi-Link, Wi-Fi Direct, WPS, NAN and other vendor elements, neighbour
  reports) are cut; FULL keeps them. Network names are shown live and
  replaced by session pseudonyms in a HEADERS export (rule 26).
- **Access points in control frames** are pseudonymised: only a frame's
  own BSSID field exempts an address, never having beaconed (rule 24).
- **Pseudonyms of a re-read file.** `pos-capture decode` uses a fixed zero
  key and the HEADERS minimisation (a developer's view of a file already
  on hand). Replaying a saved
  AIR file pseudonymises its `0e:` pseudonyms again under a new key.
- `wireless-regdb` is not on the image, so the regulatory domain is world.
  This is fine for receive-only use; a country setting needs the signed
  database.
