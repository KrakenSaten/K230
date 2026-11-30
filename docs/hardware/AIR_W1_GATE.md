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
| G8 | PASS | Saved file (65,536 frames, radiotap, 0600, owned by the capture identity). Checked on the PC with counts only: 49,824 pseudonymised addresses; 0 probe requests with a body; 0 data frames with a body; 0 FCS flags left. The 2 unicast addresses that are neither pseudonym nor in-file access point were explained: a CF-End's BSSID field, and the receiver of one ACK. The ACK case is an access point the helper had heard beacon before the oldest frame the file keeps; an ACK's receiver is kept as sent only when the helper has heard it beacon. The PC copy was deleted after the check. |
| G9 | PARTIAL | CH 1 while the unit's own `wlan0` left and rejoined: MARK's evidence counted JOIN 4 (authentication and association both ways), NEW STATION and NEW ACCESS POINT on both sides; INSPECT and FILTER BY were exercised in the simulator. The leave itself was not heard (LEAVE 0): 2.4 GHz reception on this channel is about 62 % (`USB_WIFI_MONITOR_GATE.md` §4). |
| G10 | PASS | STOP, leaving the app and `kill -9` of the helper all left `psk-mon0` gone and `wlan2` back, down, within 2 s; the app said KILLED (SIG 9) · INTERFACE RELEASED; the next capture started. |
| G11 | NOT RUN | Needs a person to unplug the adapter. |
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
- **The setup screen's PRIVACY panel** still shows Ethernet's text when
  the AIR adapter is chosen.

State left on Unit B:
- AIR W1 kit `d8b0273a` installed; `/root/air-w1/kit-d8b0273a/RESTORE.sh`
  undoes it.
- The two test captures are still in `/root/Captures`.

## The gate as planned

The hardware validation that W1 needs before its pull request
(KrakenSaten/K230#198) can leave draft. What W1 is:
`docs/apps/packetshark/WIFI_MONITOR.md`. Its rules: ADR-016 amendment 4
(proposed). The adapter and the driver: `USB_WIFI_MONITOR_GATE.md`.

Nothing in this file has been run on hardware yet. Each line names what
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
