# PacketShark AIR W1: the Unit B gate

## Results, 2026-11-30 (Unit B)

Run on Unit B with the owner's approval to install. The amendment was
still proposed. The run began on kit `f04795a5` (G1 to G10). After RESTORE
(G14), the unit was reinstalled with kit `d8b0273a`, which carries the
fixes this run found; G12 and G13 ran on it. UI driving used a test-hooks
shell of the same commit, bind-mounted over the installed one only for
the checks. Results are counts; no address or network name is recorded
here.

| # | Result | Evidence |
| --- | --- | --- |
| G1 | PASS | `INSTALL.sh` printed `OK`; four rtw88 modules loaded; the adapter is `wlan2`; `wlan0` stayed associated. Run twice (`f04795a5`, `d8b0273a`). |
| G2 | PASS | After a reboot: `S42doors-usbwifi` loaded rtw88 12 s into boot, after `8189fs`; `wlan2` down; firmware 27.2.0 from `/lib/firmware`; `wlan0` rejoined. |
| G3 | PASS | sysd: `wifi_driver` `rtw_8822bu` for `wlan2`, `rtl8189fs` for `wlan0` and `wlan1`. `wlan2` is listed as USB WI-FI ADAPTER · PASSIVE MONITOR, chosen only by a tap. The third option reads Channels and cycles through the plans. |
| G4 | PASS | START on `wlan2` showed "Listen to the air around?"; CANCEL left no helper and `wlan2` unchanged; LISTEN started the capture. |
| G5 | PASS | `psk-mon0` (ARPHRD 803) replaced `wlan2`. Tuner: uid 0, CapEff, CapPrm and CapBnd 0x1000 (CAP_NET_ADMIN only), NoNewPrivs 1, Seccomp 2. Helper: uid 65532, no capabilities, own network namespace, Seccomp 2. |
| G6 | PASS | Survey of 11 channels, 5.6 min: 111,827 frames seen and stored, 0 kernel drops, 0 shed. 126 to 129 access points and 130 to 141 stations; frames on all 11 channels. NEARBY listed access points by SSID, channel and security, and stations by pseudonym. |
| G7 | PASS | Fixed CH 36 (38 s, cut short by the operator): all 7,243 frames at 5180 MHz. The owner's 5 GHz access point: 373 of 374 beacons received (99.7 %), against 96.7 % at the driver gate. |
| G8 | PASS | Saved file (65,536 frames, radiotap, 0600, owned by the capture identity). Checked on the PC with counts only: 49,824 pseudonymised addresses; 0 probe requests with a body; 0 data frames with a body; 0 FCS flags left. The 2 unicast addresses that are neither pseudonym nor in-file access point were explained: a CF-End's BSSID field, and the receiver of one ACK. The ACK case is an access point the helper had heard beacon before the oldest frame the file keeps; an ACK's receiver is kept as sent only when the helper has heard it beacon. The PC copy was deleted after the check. Since `1c0e3a09` (rule 24 as revised) an address in a control frame is always pseudonymised, beaconed or not; G8 did not count bandwidth-signalling TAs (fixed in `4c0bbb85`). |
| G9 | PARTIAL | CH 1 while the unit's own `wlan0` left and rejoined: MARK's evidence counted JOIN 4 (authentication and association both ways), NEW STATION and NEW ACCESS POINT on both sides; INSPECT and FILTER BY were exercised in the simulator. The leave itself was not heard (LEAVE 0): 2.4 GHz reception on this channel is about 62 % (`USB_WIFI_MONITOR_GATE.md` §4). |
| G10 | PASS | STOP, leaving the app and `kill -9` of the helper all left `psk-mon0` gone and `wlan2` back, down, within 2 s; the app said KILLED (SIG 9) · INTERFACE RELEASED; the next capture started. |
| G11 | PASS (2026-12-01, kit `63461d77`) | First run on `f80dd092` FAILED (helper killed by its filter, orphaned `wlan2`); fixed in `63461d77` and run again after a reboot: an owner unplugged and replugged the adapter during a survey and during a fixed CH 36 capture. Both: STOPPED · LINK LOST, 0 dropped, no seccomp kill, no kernel warning, no interface left; `wlan2` back, down, firmware 27.2.0; a second capture started. See the follow-up review. |
| G12 | PASS | Survey, 30.6 min, screen on: 277,981 frames, 0 kernel drops, 0 shed. Helper RSS rose to 28 MB as its fixed buffers filled (by minute 10), then stayed flat. MemAvailable flat from minute 10, Slab ±0.1 MB, tuner 1.6 MB. Helper about 1 % CPU, shell about 3 %. No kernel message during the soak. |
| G13 | PASS (wlan0) | A managed `wlan0` capture: no LISTEN sheet, Ethernet's legend, DNS and TCP diagnosis, SIGNALS, 0 drops, `wlan2` untouched. `eth0` had no cable during the run. |
| G14 | PASS | `RESTORE.sh` printed `OK`: the original shell, `pos-capture` and `sysd` back by hash, rtw88 and its files gone. Then reinstalled for G12 and G13. |

Found and fixed during the run (`d8b0273a`):
- PROTOCOLS kept Ethernet's words in an AIR capture.
- Null frames counted as data (the encrypted share read low).
- The SAVE sheet lacked rule 26's sentence.
- The evidence page's group column wrapped AIR's words.

Observations for the owner:
- **Personal names in SSIDs.** Phone hotspots carry personal names, so
  NEARBY shows third parties' names (rule 26 shows SSIDs as sent). An
  amendment decision.
- **A kernel warning from the onboard driver.** One `8189fs` warning
  (`rtw_lps_state_chk`, its transmit thread) appeared 3.5 min into the
  first survey and never again. It is the onboard driver, not rtw88; it
  was not compared against a run without AIR.
- **The setup screen's PRIVACY panel** still showed Ethernet's text when
  the AIR adapter was chosen (fixed afterwards, see the follow-up review).

State left on Unit B:
- AIR W1 kit `d8b0273a` installed; `/root/air-w1/kit-d8b0273a/RESTORE.sh`
  undoes it. (Replaced on 2026-12-01 by kit `f80dd092`, see the follow-up
  review.)
- The two test captures were deleted on 2026-12-01 at the owner's request;
  `/root/Captures` is empty (checked 2026-12-01).

## Follow-up review, 2026-12-01

- **PRIVACY panel.** Fixed after the run: with the AIR adapter chosen the
  panel states AIR's rules (stations only by pseudonym, networks as they
  broadcast, HEADERS without probed names and data bodies) and returns to
  Ethernet's text when another interface is chosen. Host-tested in
  `tests/packetshark_app_test.c`, and seen on Unit B with kit `f80dd092`.
- **The `8189fs` warning.** Read again from Unit B's kernel log: it is the
  only warning since the G2 reboot (16 h of uptime, including G6 to G13),
  at 326 s, during the first survey. The source (`hal/hal_com.c`,
  `rtw_lps_state_chk`, rtl8189fs `94cc959d`) warns when the onboard chip
  does not clear its power-save bit within the driver's wait while leaving
  power save. It is a timing check of the onboard SDIO chip; rtw88 and the
  USB adapter share no code, bus or register with it, and `wlan0` stayed
  associated. It is not attributed to AIR, and no driver change is made.
  ASSUMED, not shown: that it would also occur without AIR. Watch for it in
  later runs; a repeat would justify a baseline run without the adapter.
  **Update, 2026-12-01:** after the reboot for G11 it came twice more, at
  751 s (during a survey) and at 940 s (between captures: rtw88 loaded,
  `psk-mon0` absent). Each time `wlan0` stayed associated. Three times in
  about 2 h of AIR testing, once with no capture running, is a pattern
  worth a baseline: the same 2 h with the adapter unplugged (or rtw88
  not loaded). Until then it stays an open observation, not attributed
  either way, and the onboard driver is unchanged.
- **G9's missing LEAVE.** Not a decode defect: deauthentication and
  disassociation are classed LEAVE whether protected or not, every one is
  reported to the evidence, and the leave lay 21 s before MARK, inside the
  60 s window. `wpa_cli disconnect` is expected to make the onboard station
  send a single deauthentication frame (ASSUMED for `8189fs`); on 2.4 GHz this adapter receives about 62 % of
  frames (`USB_WIFI_MONITOR_GATE.md` §4), so a single lost frame is the
  likely cause. ASSUMED: the run kept no count that tells a frame lost on
  air from one not sent. G9's LEAVE stays PARTIAL.
- **Fixed in review, host-tested only** (`tests/ppc_air_test.c` "review:"
  checks fail on `d8b0273a`'s parser and pass after; `tests/capture_tune_test.c`
  is new). On Unit B since kit `f80dd092` (below):
  - a bandwidth-signalling TA (an RTS, CF-End, NDP announcement or report
    poll from a VHT station sets the group bit on its own address) was
    kept as sent, one bit from the real address. G8 could not see it: it
    counted unicast addresses only;
  - a control wrapper's carried TA was kept as sent;
  - with more than eight radiotap present words, fields were read from
    the ninth word (a flags byte there could cut four frame bytes as FCS);
  - a beacon with an HT control had its interval read from the timestamp;
  - INSPECT's broadcast test compared against a mis-encoded string;
  - a radiotap file replayed without `air` used the zero pseudonym key;
  - the tuner ended the whole capture when one planned channel was
    refused three times in a row (now skipped; a round of refusals or the
    adapter gone ends it);
  - a refused START did not wait for a late tuner to put the adapter back;
  - a SIGTERM between the tuner's check and its wait could be lost.
- **Kit `f80dd092` on Unit B, 2026-12-01.** With the owner's approval:
  `kit-d8b0273a/RESTORE.sh` printed `OK` (the original shell 131460…,
  `pos-capture` cbf7d5… and `sysd` d50b86… back, rtw88 gone; the second
  exercise of RESTORE), then `kit-f80dd092/INSTALL.sh` printed `OK`:
  `doors-shell` 7b893252…, `pos-capture` 22bfb422…, `sysd` unchanged
  (d223e108…), the four rtw88 modules loaded, the adapter `wlan2`, down,
  `wlan0` associated, firmware 27.2.0. Rollback:
  `/root/air-w1/kit-f80dd092/RESTORE.sh`. A smoke run with the test-hooks
  shell of the same commit (bind-mounted for the run, then removed):
  - with `wlan2` chosen, the PRIVACY panel shows AIR's text (screenshot);
  - LISTEN started a survey: `psk-mon0` in place of `wlan2`; the tuner
    uid 0 with CapEff and CapBnd 0x1000, NoNewPrivs 1, Seccomp 2; the
    helper uid 65532, no capabilities, Seccomp 2; the radio moved from
    channel 157 to 40 in 10 s;
  - 30 s: 4,106 frames, 0 dropped, CPU 19 % in the status bar;
  - STOP and DISCARD: `psk-mon0` gone, `wlan2` back, down, no helper
    left, dmesg clean.
  The fixed paths themselves (a bandwidth-signalling TA, a refused
  channel) were not provoked on the unit: nothing was saved to inspect,
  and no channel was refused.
- **G11, first unplug (2026-12-01 07:29 UTC, kit `f80dd092`), PARTIAL.**
  The owner unplugged and replugged the adapter with no capture running
  (the smoke run had ended 2 min before). Unplug: rtw88 logged three
  `status -104` and `USB disconnect`; no oops, warning or trace. Replug
  4 s later: device 3 (2357:0138), firmware 27.2.0, `wlan2` back, down;
  rtw88 stayed loaded, `doors-shell` ran on, `wlan0` stayed associated.
  So the replug half (step 4) passes; the unplug during a capture
  (steps 1 to 3 and 5) is still to run.
- **G11, unplug during a survey (07:33 UTC, kit `f80dd092`), FAIL.**
  The capture ran on `wlan2` (tuner and helper as in G5); the owner pulled
  the adapter. Two defects:
  - the app said "Capture ended unexpectedly · FILTERED (SIG 31)", not
    LINK LOST: the audit log shows the helper killed by its own filter on
    system call 204, `getsockname`, which libpcap 1.10.5 calls after
    ENETDOWN to tell an interface gone from one down
    (`device_still_exists`). An Ethernet capture whose interface goes away
    or down would end the same way;
  - `WARNING ... net/wireless/core.c:1103 wiphy_unregister` (an interface
    still on the adapter as the kernel unregistered it), and an orphaned
    `wlan2` left in `/sys/class/net` with no device; the replugged adapter
    came up as `wlan3`. The tuner's restore had made the station again in
    the moment between mac80211 removing the adapter's interfaces and
    unregistering it.
  No oops; `doors-shell`, `sysd` and `wlan0` ran on; the replug itself
  enumerated and loaded firmware. Fixed in `63461d77` (the filter allows
  `getsockname`; the tuner puts nothing back after ENODEV), each with a
  test that fails without the fix. To be run again on kit `63461d77`.
- **G11 on kit `63461d77`, PASS.** Unit B was rebooted (the orphan gone,
  dmesg clean), `kit-f80dd092/RESTORE.sh` and `kit-63461d77/INSTALL.sh`
  printed `OK` (`pos-capture` e9525ccc…, `doors-shell` 6524cad3…). The
  owner unplugged and replugged the adapter twice:
  - survey (08:10 UTC): `psk-mon0` gone, the helper alive, the app
    STOPPED · LINK LOST with 11,067 frames, 0 dropped; the tuner ended
    without putting the station back; `wlan2` again 11 s later, down,
    firmware 27.2.0; a second capture on it ran (6,911 frames, 0 dropped);
  - fixed CH 36 (08:15 UTC; the tuner never retunes, so only the helper's
    interface check sees it): STOPPED · LINK LOST after 322,830 frames,
    0 dropped; `wlan2` again 12 s later; a second CH 36 capture started.
  No audit (seccomp) record, no `wiphy_unregister` warning, no orphaned
  interface; `doors-shell` and `wlan0` ran on. Screenshots in
  `C:/K230-artifacts/packetshark-air-w1/unit-b/g11-63461d77/` (not in the
  repository). The steps as run:
  1. Start a SURVEY capture on `wlan2` and wait for CAPTURING.
  2. Pull the TP-Link adapter out of U1.
  3. Passes when, within about 5 s, the app shows the capture stopped with
     LINK LOST, `doors-shell` and the unit keep running, `psk-mon0` and
     `wlan2` are gone, no tuner is left (the helper holds the stopped
     capture until DISCARD, as after any stop), and dmesg has no oops (a
     USB disconnect line from `rtw_8822bu` is expected).
  4. Plug it back in. Passes when `wlan2` returns, down, with
     `Firmware version 27.2.0` in dmesg, and a new capture on it starts.
  5. Repeat once on a fixed channel (CH 36), where only the helper's
     interface check sees the loss.
  A software removal (`authorized=0` in sysfs) is not a substitute: it
  does not cut power or the bus as an unplug does.
- **Final privacy rules and tuner recovery, kit `1c0e3a09` (2026-12-01).**
  The owner's product decisions (ADR-016 amendment 4, rules 24 to 27):
  HEADERS cuts station-bearing management elements, a HEADERS export
  replaces network names by session pseudonyms, a beacon alone exempts no
  address, and a tuner killed outright is recovered through setup. The
  payload and export rules are host-tested (`tests/ppc_air_test.c`
  "final:"); nothing was saved on the unit. Installed on Unit B after
  `kit-63461d77/RESTORE.sh` (both `OK`; `pos-capture` 2795937d…,
  `doors-shell` e2dc467d…). Recovery, on the unit:
  - a survey on `wlan2`, then `kill -9` of the tuner: `psk-mon0` (type
    803) stayed and `wlan2` was gone; the helper stopped its capture;
  - after DISCARD, setup listed `psk-mon0` as "USB WI-FI ADAPTER · LEFT
    LISTENING · START RESTORES IT" (never chosen by default: rule 22);
  - a capture on it: the tuner ran as `pos-capture tune psk-mon0`, made the
    monitor interface again and hopped (channel 153 seen);
  - STOP: `wlan2` back (type 1, down, `rtw_8822bu`), no `psk-mon0`, no
    helper left; `wlan0` up; no kernel warning, no audit record.
  G1 to G14 were not repeated: the change touches the decoder's stored
  copy, the export and the tuner's set-up only. Rollback:
  `/root/air-w1/kit-1c0e3a09/RESTORE.sh`.

## The gate as planned

The hardware validation that W1 needs before its pull request
(KrakenSaten/K230#198) can leave draft. What W1 is:
`docs/apps/packetshark/WIFI_MONITOR.md`. Its rules: ADR-016 amendment 4
(proposed then; accepted 2026-12-01). The adapter and the driver: `USB_WIFI_MONITOR_GATE.md`.

The plan as written before the run (results above). Each line names what
passes.

## Before

1. **Owner decisions.**
   - ADR-016 amendment 4 accepted, or accepted for the gate only.
   - Approval to install the validation kit on Unit B. The kit replaces
     `doors-shell`, `pos-capture` and `sysd` together (protocol 8), and
     adds the rtw88 driver as the `doors-rtw88` package would.
2. **Unit B as left by the driver gate.**
   - Doors 0.5.0 (BUILD_ID d189c2c1), kernel 6.6.36.
   - The TP-Link adapter (2357:0138) on U1.
   - No rtw88 loaded.
3. **The kit.** It is in `C:/K230-artifacts/packetshark-air-w1/kit-<id>/`,
   copied to `/root/air-w1-<id>/`. `INSTALL.sh` checks every file
   against `SHA256SUMS`, backs up what it replaces, and refuses to run
   twice. `RESTORE.sh` puts everything back.
4. **A test network the owner administers.**
   - An access point whose BSSID and channel are known, on 2.4 and 5 GHz.
   - Optionally, a phone to join and leave it.

## The checks

| # | Check | Passes when |
| --- | --- | --- |
| G1 | Install | `INSTALL.sh` prints `OK`. `lsmod` shows the four rtw88 modules. The adapter's interface is `wlan2`. `wlan0` stays associated (netd). |
| G2 | Boot | After a reboot, `S42doors-usbwifi` loads the driver after `8189fs`. The adapter is again `wlan2`, down. `wlan0` reconnects. dmesg shows `Firmware version 27.2.0`. |
| G3 | Setup | sysd's `system.status` carries `wifi_driver: rtw_8822bu` for `wlan2`. PacketShark lists `wlan2` as USB WI-FI ADAPTER · PASSIVE MONITOR, never chosen by default. The third option reads Channels. |
| G4 | LISTEN sheet | START on `wlan2` shows "Listen to the air around?". CANCEL starts nothing. LISTEN starts the capture. |
| G5 | Tuner | During a capture `iw dev` (or `/sys/class/net`) shows `psk-mon0` and no `wlan2`. The tuner runs with CapEff 0000000000001000 and `Seccomp: 2`. pos-capture shows the capture identity, no capabilities and `Seccomp: 2` (both from `/proc/<pid>/status`). |
| G6 | Survey | The survey plan on 2.4 + 5 GHz for 5 minutes. NEARBY lists the owner's AP with its SSID, channel and security. The channels list shows listening time on every planned channel, about 250 ms each. kernel drops 0 or near it. |
| G7 | Fixed channel | CH 36 for 2 minutes. Every frame's radiotap frequency is 5180. The owner's 5 GHz beacons arrive at no less than 90 % of the rate the driver gate measured. |
| G8 | Privacy | Save the capture and copy the `.pcap` to the PC. In Wireshark (802.11 + radiotap): no real station MAC appears anywhere; stations are 0e:… pseudonyms. Probe requests carry no SSID element under HEADERS. No data frame has a body. The phone's real MAC is checked for explicitly. The helper's log names no SSID, BSSID or address. |
| G9 | Joins and MARK | The phone leaves and rejoins the owner's AP. MARK, then its evidence lists JOIN (and LEAVE) for one pseudonym. INSPECT on the frame shows the 802.11 and Management layers. FILTER BY that station lists only its frames. |
| G10 | STOP restores | After STOP (and after leaving the app, and after `kill -9` of pos-capture), `psk-mon0` is gone. `wlan2` is back, down. dmesg is clean. A second capture starts again. |
| G11 | Unplug | Unplugging the adapter during a capture stops it with LINK LOST, without a crash. Replugging gives `wlan2` again. |
| G12 | Soak | A 30-minute survey with the screen on: kernel drops reported, MemAvailable and Slab flat (±1 MB), pos-capture RSS flat after the first minute, the shell responsive. |
| G13 | Ethernet untouched | An eth0 capture and a wlan0 (managed) capture run as before: rows, INSPECT, DNS/TCP diagnosis, NETWORK, MARK/WHEN. |
| G14 | Restore | `RESTORE.sh` prints `OK`. The previous binaries are back by hash. rtw88 is gone. The unit is as before G1. |

## Not covered by W1

- Suspicious-behaviour signals (deauthentication floods, evil twins): W2.
- VHT rates in radiotap; the 2.4 GHz reception question
  (`USB_WIFI_MONITOR_GATE.md` §4).
- The Buildroot image build with `doors-rtw88` and linux-firmware.
  The package was built alone in the SDK. A full image build and
  flashing need the owner's approval.
