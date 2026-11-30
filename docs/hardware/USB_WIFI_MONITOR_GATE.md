# USB Wi-Fi adapter on U1: RTL8822BU, rtw88 and 802.11 monitor mode

Date: 2026-11-30. Unit B (`canaan`, Doors 0.5.0, BUILD_ID d189c2c1, kernel
6.6.36 #2 of 2026-10-07), reached over SSH on wlan0. Serial console on COM3
was present and not used. Unit A and every other device were left alone.
Evidence classes are those of `AGENTS.md`.

Outcome: the adapter is an **RTL8822BU**. The kernel's own **rtw88** driver,
built as external modules against the pinned Doors kernel tree, loads into
the running kernel **without a new kernel image**. It gives a **working
802.11 monitor interface with radiotap**, on 2.4 GHz and 5 GHz. Everything
deployed was runtime-only and was removed again; the unit is as it was
(§6).

## 1. Identification

| Item | Value | Class |
| --- | --- | --- |
| USB port | Adapter on `usb1`, controller `91500000.usb` (dwc2, host role), high speed (480 Mb/s); the PC sees only the CH342 (COM3/COM4), so the PC cable is on the UART/power port. That this controller is the port labelled U1 comes from the bench setup as described by the owner | VERIFIED (bus, controller, speed); DOCUMENTED (U1 label) |
| VID:PID | `2357:0138`, bcdDevice 2.10, bcdUSB 2.10, strings "Realtek" / "802.11ac NIC", 500 mA configuration | VERIFIED (sysfs, dmesg) |
| Interface | one vendor interface (ff/ff/ff), endpoints 0x84 bulk in, 0x05/0x06/0x08 bulk out, 0x87 interrupt in | VERIFIED (raw descriptors) |
| Product | TP-Link Archer T3U Plus v1 (the kernel's device-table comment for 2357:0138) | DOCUMENTED |
| Chipset | RTL8822BU: 2357:0138 is in `rtw8822bu.c`'s table with `rtw8822b_hw_spec`, and the chip runs RTL8822B firmware 27.2.0 (download and firmware-ready handshake succeed, the phy registers) | VERIFIED (driver probe) |
| Before any change | no driver bound (`1-1:1.0 drv=`), `CONFIG_RTW88` not set, `/lib/firmware` empty, no `iw` on the image | VERIFIED |
| Kernel | 6.6.36, `CONFIG_CFG80211=y`, `CONFIG_MAC80211=y`, `CONFIG_MODULES=y`, no `CONFIG_MODVERSIONS`, `CONFIG_FW_LOADER=y` | VERIFIED (`/proc/config.gz`) |
| Build tree | WSL `k230_pocketos_defconfig` kernel tree (commit 7d4e1f44): its `.config` has the same settings as the unit's `/proc/config.gz` (comparison of the set lines: no difference). The unit's kernel was built on another host on 2026-10-07; this tree is from 2026-09-29 | VERIFIED |
| Firmware | `rtw88/rtw8822b_fw.bin` needed (`MODULE_FIRMWARE`) | VERIFIED |

## 2. Driver

- **Upstream, in-tree, maintained:** rtw88 USB support has been in Linux since
  6.2. The pinned 6.6.36 tree already lists 2357:0138. No source patch, no
  out-of-tree vendor driver (`88x2bu` and similar) and no prebuilt binary
  were needed.
- **Built** with `platforms/k230/scripts/build_rtw88_kit.sh`: external
  modules `rtw88_core`, `rtw88_usb`, `rtw88_8822b` and `rtw88_8822bu`, built
  from the tree's own source with the pinned Xuantie gcc 14.1.1. Vermagic is
  `6.6.36 SMP mod_unload riscv`, the same as the unit's other modules. The
  modules use about 400 KiB of kernel memory. RISC-V needs nothing special;
  the build is a few seconds.
- **Firmware** comes from upstream linux-firmware at tag `20250211`, the
  version Buildroot 2025.02.1 pins. It was fetched with git from
  git.kernel.org, so git checks the object hashes. Blob `0934ffcc…`,
  150,984 bytes, sha256 `378ff7b4…`. The tag's `LICENCE.rtlwifi_firmware.txt`
  matches Buildroot's hash for that release. The firmware is redistributable
  under that licence (WHENCE lists it).
- **iw 6.9**, the version Buildroot pins, comes from kernel.org with
  Buildroot's sha256 checked. It is linked against the image's
  `libnl-genl-3.so.200` and was used for testing only.
- **Loaded** with `insmod` and a runtime `firmware_class.path`. The log
  shows `rtw_8822bu 1-1:1.0: Firmware version 27.2.0, H2C version 13`, then
  `phy2` and a managed `wlan2`. No warning, no oops, and nothing else in
  dmesg over the whole session.

## 3. Capabilities (nl80211, `iw phy`)

- Interface modes: IBSS, managed, AP, AP/VLAN, **monitor**. Monitor and
  AP/VLAN are software interface modes. "interface combinations are not
  supported".
- 2 × 2 antennas (TX/RX 0x3), HT20/HT40, RX LDPC, short GI, VHT on 5 GHz.
- Regulatory domain is world (`00`), because the image has no
  `regulatory.db`. 39 channels can be tuned: 2.4 GHz 1–14 and 5 GHz 36–165,
  28 of them no-IR. No-IR does not matter for receive-only use.
- `iw set monitor fcsfail control otherbss` is accepted.

## 4. Monitor-mode validation (receive only, own network present)

Nothing was transmitted from the monitor interface: no injection, no
deauthentication, no active scan. Third-party frames stayed on the unit.
Only counts left it. The only pcaps copied off the unit were filtered to the
owner's own access point's beacons, and they were deleted after use.

| Test | Result | Class |
| --- | --- | --- |
| Managed → monitor on the driver's interface (`iw dev set type`) and back, 5 cycles | all succeeded | VERIFIED |
| Dedicated monitor vif (`iw phy … interface add psk-mon0 type monitor`) | works; with the managed sibling deleted it is a monitor-only phy | VERIFIED |
| Monitor vif beside an UP managed vif on the same phy | `set channel` refused (EBUSY); only 3 frames in 5 s (the managed vif's filter wins) | VERIFIED: monitor needs the phy to itself |
| Link type | `IEEE802_11_RADIO` (DLT 127, radiotap) is the only link type offered | VERIFIED |
| Genuine 802.11 frames, 30 s, ch 1, no HT | 2,992 frames: 838 CTS, 696 beacons, 350 protected data, 252 ACK, 207 RTS, 168 probe responses, 72 probe requests, 18 BlockAck, 18 action, 5 auth, 2 reassoc | VERIFIED |
| Radiotap fields | 38-byte header, three present words: TSFT, Flags, Rate, Channel (freq + flags), dBm antenna signal, RX flags, then per-chain dBm signal and antenna index (two chains). Flags = 0x10: **frames include the 4-byte FCS**. MCS info is present on HT frames when the channel is set HT20. No noise field. **No VHT field was seen**, even at 80 MHz. | VERIFIED |
| Fields extractable | BSSID, SA/DA/TA/RA, frame type and subtype, SSID, channel IE, rates, privacy, RSSI (combined and per chain), receive TSF | VERIFIED (tcpdump decode) |
| Channel selection | 1, 6, 11, 36, 40, 44, 48, 149, 153, 157, 161: every frame's radiotap frequency matched the set channel. `set channel` took 10–20 ms (resolution of `/proc/uptime`) | VERIFIED |
| Width | `HT20`, `HT40+` and `80 MHz` (center 5210) tune. HT20 on ch 1 captured 6,936 frames in 20 s, including MCS 15, against about 2,000 per 20 s with no HT: **set HT20 or wider, never "no HT"** | VERIFIED |
| Passive discovery, 5 s per channel | 12 / 21 / 13 beaconing BSSIDs on ch 1 / 6 / 11; 11 / 9 / 13 / 18 on 36 / 40 / 44 / 48; 4 on 149 | VERIFIED |
| Probe requests, 20 s | ch 36: 44 requests, 24 distinct SAs, 18 with locally administered (randomised) SA; ch 1: 37, 27 and 11 | VERIFIED |
| Coexistence with the onboard Wi-Fi | wlan0 (rtl8189fs) stayed associated through every test; ping over wlan0 0 % loss; separate radios, separate phys | VERIFIED |

### Loss, CPU, memory, stability

- **Host-side loss: none.** The 8-minute soak counted 42,386 frames on the
  interface and tcpdump captured 42,382, with **0 dropped by the kernel**.
  The netdev `rx_dropped` counter rose by 4.
- **Air-side reception** was measured as beacons received from the owner's
  own APs, scored against the AP's TSF. Sequence numbers do not work for
  this: those APs share the counter across frames. On 5 GHz (ch 36,
  -45 dBm): 561 of about 580 beacons in 60 s (**96.7 %**), with 542 of 560
  gaps exactly one interval. On 2.4 GHz (ch 1, -53 dBm): 354–360 of about
  575 (**62 %**), the same at HT20 and with no HT. The AP's TSF shows it
  sent every beacon. **Cause not isolated:** the candidates are the
  congested channel (heavy RTS/CTS), desense from the onboard rtl8189fs
  transmitting on the same channel a few centimetres away, or board noise
  near a dongle plugged straight into U1. The next test is to retest on a
  USB extension cable, and with wlan0 on 5 GHz or down.
- **8-minute soak**, hopping 1/6/11/36/40/44/48/149 at 250 ms dwell: 1,800
  hops, 0 failures. Whole-system CPU was 6.5 %, most of it the shell loop
  forking `iw` 1,800 times; tcpdump itself used 6 ticks. Softirq was 0.7 %.
  MemAvailable stayed at 913 MB from start to end. Slab stayed at 28.7 MB
  (±30 kB). tcpdump RSS was 4.7 MB. No dmesg line. The driver stayed
  loaded and the interface stayed up.
- **Bursts:** the busiest 5 s window (ch 44) carried 2,915 frames,
  about 580 frames/s.
- **Load/unload:** modules were inserted and removed 4 times and the
  adapter re-enumerated each time without error.

## 5. Limits found

- Monitor needs the adapter's phy to itself: no managed and monitor at the
  same time on one adapter. The onboard radio covers managed use.
- One radio, one channel at a time. Hopping is practical (10–20 ms
  retune). The dwell time decides what is missed, and a hopping capture is
  a sample, not a record.
- No VHT radiotap field was seen. HT MCS is reported. VHT data frames are
  received, but without a VHT rate in radiotap (not investigated further).
- FCS is included. A parser must strip it, or use the flag to verify it.
- World regulatory domain: no `regulatory.db` on the image
  (`CONFIG_CFG80211_REQUIRE_SIGNED_REGDB=y` and none shipped). This is
  fine for receive-only use. Setting a country needs `wireless-regdb`.
- 2.4 GHz reception at 62 % is unexplained (§4).
- Power draw from U1 was not measured. The dongle declares 500 mA.
- Hot-plug while the modules are loaded was not tested. The adapter was
  plugged in from boot.

## 6. What was left on the unit

- Removed: all rtw88 modules, `psk-mon0`, and test pcaps in `/tmp`.
  `/lib/firmware` and `/lib/modules` were never written.
- `/sys/module/firmware_class/parameters/path` now reads `/lib/firmware`
  (it was empty). sysfs cannot store an empty string again. The loader
  treats this path the same as unset (it is its own last default
  directory). The next reboot clears it.
- The kit is in `/root/rtw88-k230-kit` (about 1 MB, inert):
  `./INSTALL.sh [channel]` loads it and brings up `psk-mon0` at HT20, and
  `./REMOVE.sh` undoes it. Both were exercised twice.

## 7. Making it part of the image (not done; needs approval)

Doors image work happens at a kernel or release boundary. These three
changes are the whole delta:

1. Kernel: `CONFIG_RTW88=m`, `CONFIG_RTW88_8822BU=m`, as a kernel config
   fragment beside the ADR-011 patches. This needs a kernel rebuild
   (`linux-dirclean`, about 17 min) and a new `Image`, which means
   flashing. Alternative without a new Image: a Buildroot package that
   builds these external modules against the image's kernel, as the script
   does. It is valid only while the shipped kernel and this tree keep the
   same configuration.
2. Firmware: `BR2_PACKAGE_LINUX_FIRMWARE=y` with
   `BR2_PACKAGE_LINUX_FIRMWARE_RTL_RTW88=y` (installs the rtw88 set), or a
   post-build step that keeps `rtw8822b_fw.bin` only. Licence:
   `LICENCE.rtlwifi_firmware.txt`, to be recorded in the image's licence
   inventory.
3. `iw` is not required by PacketShark if channel control uses nl80211
   directly. `BR2_PACKAGE_IW=y` (about 300 kB) is useful for support.

Reproduce in WSL:

```
POCKETOS_VENDOR_DIR=~/work/doors-vendor \
IW_SYSROOT=~/work/neon-p98/f398ecb/sysroot \
IW_CC=~/work/doors-vendor/k230_linux_sdk/output/k230_canmv_t_display_rm69a10_defconfig/host/bin/riscv64-unknown-linux-gnu-gcc \
  platforms/k230/scripts/build_rtw88_kit.sh
```
