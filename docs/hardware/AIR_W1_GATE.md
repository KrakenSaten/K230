# PacketShark AIR W1: the Unit B gate (not run yet)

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
