# DOORS

*Open. Explore. Connect.*

**A complete Linux environment for the
[LILYGO T-Display K230](docs/hardware/T-DISPLAY-K230.md): mesh messaging,
on-device AI, network analysis, music and games on a pocket RISC-V computer.**

**[Download DOORS 0.6.0](https://github.com/KrakenSaten/K230/releases/download/v0.6.0/doors-0.6.0-tdisplay-k230-2ed566f9.img.gz)** (123 MB card image)
· [Install guide](docs/GETTING_STARTED.md)
· [Release notes](docs/releases/v0.6.0.md)

![The DOORS launcher in landscape, Carbon theme: the time, date, Lock and Controls in one row over a wall of picture tiles - Terminal, RIFT, Browser and Settings as large tiles, the Apps, Utilities and Games folders, and Vision, PacketShark and DeskBuddy as favorites](docs/images/launcher-landscape-carbon.png)

## New in 0.6.0

<!-- On each release, replace this gallery with the release's own captures and
move older news to docs/releases/HISTORY.md. Use real captures and stable image
paths; do not show unreleased work here. -->

<table>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/apps/retroamp/iris-landscape.png" alt="RetroAmp in landscape: a segment-display time readout, transport and volume controls, the IRIS visualiser and a seven-track playlist">
      <b>RetroAmp</b> · the new music player, with skins and live visualisers
    </td>
    <td width="50%" valign="top">
      <img src="docs/apps/wave/spectrum-landscape.png" alt="WAVE's SPECTRUM tab in landscape: peak frequency and level, a live spectrum with the Wave band highlighted, a 20 ms waveform and a waterfall">
      <b>WAVE</b> · live spectrum analyser, waveform and waterfall
    </td>
  </tr>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/apps/terminal/live-landscape.png" alt="Terminal 2.0 in landscape: a root shell with coloured output, the LIVE status rail and a key deck with Esc, Tab, Ctrl, Alt, arrows and paging keys">
      <b>Terminal 2.0</b> · a root shell with a key deck, palettes and safe paste
    </td>
    <td width="50%" valign="top">
      <img src="docs/design/shots/fleet2/battle-landscape.png" alt="Fleet 2.0 battle in landscape: the target grid with hits and misses, the turn panel with FIRE, and a small map of your own waters">
      <b>Fleet 2.0</b> · naval battle against the device or another unit over LoRa
    </td>
  </tr>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/design/shots/radar2/hit-landscape.png" alt="Radar 2.0 in landscape: a sweeping radar scope with contacts and a +148 hit, score, streak and sector integrity">
      <b>Radar 2.0</b> · a tactical scope game: select, acquire, engage
    </td>
    <td width="50%" valign="top">
      Also in 0.6.0: Calendar, Calculator and Clock 2.0 with alarms,
      PacketShark MARK and saved-capture reopening, RIFT MAP 2.0 with offline
      map packs, and the ANIMALS 7 model slot in Vision.
      <br><br>
      <a href="docs/releases/v0.6.0.md">Full release notes →</a>
    </td>
  </tr>
</table>

<sub>SDL simulator and host-test captures in landscape with staged content; no device data.</sub>

## Highlights

**RIFT** · MeshCore messaging over LoRa: direct messages, channels, nodes, a
map and a live view of the traffic the radio hears.
[Guide](docs/apps/RIFT.md)

![RIFT ACTIVITY in landscape, Carbon theme: six activity figures, a live signal scope, twenty minutes of stacked bars in six packet-type colours and a live feed of received frames](docs/apps/rift/activity-landscape-carbon.png)

**PacketShark** · a receive-only packet analyzer for Ethernet and the unit's
Wi-Fi link, plus passive Wi-Fi monitor capture with a supported USB adapter
(RTL8822BU), with live graphs, layer-by-layer decoding and `.pcap` export.
[Guide](docs/apps/PACKETSHARK.md)

![PacketShark LIVE in landscape, Carbon theme: 400 packets per second, a 60-second traffic graph stacked by protocol, protocol shares, session counters and five signal counts](docs/apps/packetshark/live-landscape-carbon.png)

**Games** · RotorTerror, Relay Nine, Fleet, Radar, Timber, 2048 and the
Lamplight card tables: Solitaire, Blackjack and Poker.

<p align="center">
  <img src="docs/apps/games-hub/hub-landscape-carbon.png" width="49%" alt="Games Hub in landscape: RotorTerror and Relay Nine as featured posters, seven posters for the other games and a Multiplayer Lobby poster marked COMING SOON">
  <img src="docs/apps/rotorterror/combat-landscape.png" width="49%" alt="RotorTerror gameplay in landscape: the Kestrel helicopter over Ember Coast with enemy drones, gold salvage and a combo counter">
</p>

**DeskBuddy** · Pip, an owl desk companion that reacts to touch and notices
who comes by. [Guide](docs/apps/DESKBUDDY.md)

![DeskBuddy in landscape, Carbon theme: Pip the owl on its perch with FEED and Settings buttons and the BUDDY, GUARD and NIGHT modes](docs/apps/deskbuddy/perch/pip-landscape-carbon.png)

**Themes** · seven, from the quiet Carbon to the arcade Neon.

![The DOORS launcher in landscape, Neon theme: a yellow clock, a magenta date, and each picture tile framed in its app family's colour](docs/images/launcher-landscape-neon.png)

<sub>SDL simulator captures, except RotorTerror (LVGL host test). RIFT and PacketShark run on synthetic test traffic.</sub>

## Vision

Object detection on the K230's KPU over the live camera: boxes, track ids
and a counting line for traffic. The image ships DOORS' own R0 · Beta
detector for vehicles and people; further models appear when you install
them. [Guide](docs/apps/VISION.md)

**Coming next:** an Animals mode, alerts when Vision spots something, and a
log of its findings.

## All apps

- **Communication**: RIFT, WAVE, Radio
- **Network and system**: PacketShark, Browser, Zabbix, Terminal, Files, Settings
- **Camera and media**: Vision, Camera, Photo, Video, RetroAmp, Recorder
- **Everyday**: DeskBuddy, Clock, Calendar, Calculator, Notes
- **Games**: RotorTerror, Relay Nine, Fleet, Radar, Timber, Solitaire,
  Blackjack, Poker, 2048

Each app has a guide in [docs/apps/](docs/apps/). In development, not in the
image: the [DOORS Companion](android/doors-companion/README.md) Android app.

## Install

1. Download
   [`doors-0.6.0-tdisplay-k230-2ed566f9.img.gz`](https://github.com/KrakenSaten/K230/releases/download/v0.6.0/doors-0.6.0-tdisplay-k230-2ed566f9.img.gz)
   and check its SHA-256
   ([checksums](https://github.com/KrakenSaten/K230/releases/download/v0.6.0/SHA256SUMS.txt)).
2. Write it, still compressed, to a microSD card with balenaEtcher or Rufus.
3. Insert the card into the K230 and power it on.

Connect an antenna before turning on the LoRa radio. The
[install guide](docs/GETTING_STARTED.md) covers Wi-Fi, RIFT and
troubleshooting.

## Hardware

Kendryte K230 (RISC-V) with a KPU AI accelerator and 1 GB RAM, a 4.1-inch
AMOLED touchscreen, SX1262 LoRa radio, camera, Wi-Fi and an optional keyboard
base. [Hardware baseline](docs/hardware/T-DISPLAY-K230.md) ·
[3D-printable desk stand](hardware/stand)

The hardware is LILYGO's; DOORS is an independent project and is not
affiliated with LILYGO. **Thank you, LILYGO ♥**

## Build and contribute

The Terminal is a real Linux shell with root access, and the shell runs as an
SDL simulator on a PC.
[Architecture](docs/ARCHITECTURE.md) ·
[Build environment](docs/BUILD_ENVIRONMENT.md) ·
[API contracts](docs/api/) ·
[Decisions](docs/decisions/README.md) ·
[Known issues](docs/KNOWN_ISSUES.md) ·
[Release history](docs/releases/HISTORY.md) ·
[Contributing](CONTRIBUTING.md)

---

<sub>[Apache-2.0](LICENSE) · [Notice](NOTICE) · [Third-party licenses](THIRD_PARTY_LICENSES.md) · [Model licenses](MODEL_LICENSES.md) · [Brand](docs/licensing/BRAND.md) · [Licensing readiness and open items](docs/licensing/APACHE_2_READINESS.md)</sub>
