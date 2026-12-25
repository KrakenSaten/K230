# Doors roadmap

What DOORS is working on next, in priority order. The product owner sets the
priorities. This page promises no dates or versions: an item
is ready when it has been built and tested, and the release notes say what
each release actually contains.

The current release is **Doors 0.7.0**
([release notes](releases/v0.7.0.md)). What works today is in the
[README](../README.md#highlights); known limitations are in
[KNOWN_ISSUES.md](KNOWN_ISSUES.md).

**How to read this page.** The order is the order of priority, not a
schedule, and not every item has started. Each item is marked:

- **Ongoing**: work has started.
- **Planned**: agreed as a direction; work has not started.

Bug fixes and stability improvements continue alongside all of these
priorities.

## Priorities

### 1. Vision: our own trained AI model (Ongoing)

Doors 0.3.5 shipped without a detector model; 0.3.6 to 0.6.0 ship the
project's own first one, R0, as a beta ([VISION.md](apps/VISION.md),
[MODEL_LICENSES.md](../MODEL_LICENSES.md)). The aim is a detector trained by
the DOORS project, on data whose licences allow it to be shipped.

Done so far, on a research branch: a reproducible training pipeline, the
first training dataset (R0) from licence-checked COCO and Open Images
images with a held-out test split, the R0 training run (completed
2026-10-09), its evaluation, including small and distant objects, and its
export to the K230's KPU format. R0 ran on unit A in a bench A/B
comparison. It misses many small and distant vehicles.

Now: R0 ships in Doors since 0.3.6 (2026-10-09) as an experimental beta
("R0 · Beta"), under Apache-2.0, unchanged in 0.3.7 to 0.6.0. It passed a fresh-card smoke test on
hardware. A second training round (R1-A), aimed at the cars R0 misses in
street scenes, is running; no result from it is claimed here.

### 2. DeskBuddy development (Ongoing)

DeskBuddy, the desk companion, is in the image today with its BUDDY, GUARD
and NIGHT modes ([DESKBUDDY.md](apps/DESKBUDDY.md)). Next: more personality,
better animations, and improved BUDDY, GUARD and NIGHT experiences.

Built, and run once on a unit, not yet by finger: Pip tells the next alarm and how many RIFT
messages are unread, keeps focus sessions, and leaves the camera off until it is
turned on ([Pip and the day](apps/deskbuddy/DAY.md)).

### 3. RIFT development (Planned)

RIFT already provides MeshCore direct messages with delivery
acknowledgement, channels, nodes, a map, repeater control, an RX log and the
radio's status ([RIFT.md](apps/RIFT.md)). Next: extend the mesh
communication features and improve everyday usability. Candidates come from
the open RIFT and meshcored items in [KNOWN_ISSUES.md](KNOWN_ISSUES.md), for
example per-channel flood scopes, the command line (`/msg`, `/join`) that
RIFT's design describes, and telling a stalled mesh service apart from a
quiet one.

### 4. Vision improvements (Planned)

Once the new model is integrated (priority 1), improve detection, tracking
and traffic counting based on how that model performs. This is separate
from the first model integration and starts from its measured results.

### 5. New and improved games (Ongoing)

- **Poker**: an offline Texas Hold'em game against three computer players,
  for play chips only, is in the Games folder
  ([#71](https://github.com/KrakenSaten/K230/pull/71); tested on unit B,
  docs/apps/poker/VALIDATION.md). Next: keep the table across a rotation
  and across attaching or detaching the keyboard. Today a rotation
  restarts the shell and Poker deals a fresh table. Planned.
- **Existing games**: improvements to Fleet, Radar, Timber, Solitaire,
  Blackjack and 2048. Planned.

### 6. PacketShark (In progress)

A receive-only network analyzer for Ethernet and Wi-Fi ([PACKETSHARK.md](apps/PACKETSHARK.md),
ADR-016 accepted), **in the image since Doors 0.5.0** with milestones M0 to
M12.1: the capture helper, live counters, the graph, the packet list and
the inspector, signals, SAVE and the saved captures, the wide layout and
keys (pull request #141), Wi-Fi capture in managed mode (M10, #146), DNS
and TCP diagnosis (M11.1, #149) and network intelligence (M12.1, #185:
devices, DHCP exchanges, servers and leases, ARP pairs and conflicts,
findings with their evidence). All are host-tested; M5 to M12.1 were run on
Unit B. **Doors 0.6.0** adds, through R5: N1.0, MARK and a mark's evidence
(#188, the wide back target #191; run on Unit A, PACKETSHARK.md §9.16),
WHEN, observation only (N1.1-N1.2, #196; host only), the helper's least
privilege (#197), AIR, monitor capture on a USB RTL8822BU adapter (#198;
Unit B), the session record and summary (R1, #199; Unit B), trust,
durability and navigation (R2-R4, #203-#205; Unit B) and reopening a saved
capture (R5, #206; Unit B) - docs/releases/v0.6.0.md. The line-rate gate on
Unit A is not started.

**On master since 0.6.0, in no release and run on no unit:** PORT, the
switch's own protocols (#229), FLOW, conversations and services (#231),
EVIDENCE OUT, pcapng and selective exports (#233), and RECORDER, hours on the
card with a timeline (#234). Next is their hardware acceptance, when the owner
asks for it ([plan](hardware/PACKETSHARK_ACCEPTANCE.md)); where it all stands:
[STATUS.md](apps/packetshark/STATUS.md). No further PacketShark phase is
started.

## History

Earlier roadmap phases, status tables and per-release summaries up to
Doors 0.3.5 are kept in [ROADMAP_HISTORY.md](ROADMAP_HISTORY.md). Release
notes for every release are in [releases/](releases/).
