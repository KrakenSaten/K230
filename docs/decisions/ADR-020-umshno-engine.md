# ADR-020: UMSHNO as a second mesh engine for RIFT (`umshnod`)

Status: Proposed (2026-12-13). Implemented on branch
`claude/rift-dual-mesh-umshno` (Dual Mesh M1); host-tested and cross-built;
umshnod's receive-only bench run passed on Unit A and sysd's switch ran
there both ways in 1.6 s (2026-12-13); the owner's acceptance in RIFT is open. Awaiting the product owner's decision and the hardware
gate in docs/services/UMSHNOD.md, "Owner acceptance".
Date: 2026-12-13
Deciders: product owner (final), AI engineering partner (author)

## Context

RIFT on the T-Deck can run either of two mesh protocols, MeshCore or UMSH
(UMSHNO), chosen in its SYSTEM, and the owner accepted that on hardware
(KrakenSaten/RIFT ADR 0001, merged as RIFT PR #5 `47b619ef`; UMSHNO PR #28
`a221c7cc`). RIFT on Doors should do the same: either engine behind the same
RIFT, switched without rebooting Doors, and in time able to talk to a T-Deck
running the same protocol.

What binds the design on Doors (VERIFIED from the tree at `cea3fd9b`):

- **Services own the hardware** (ADR-002). `radiod` alone opens the SX1262
  (docs/api/radio.md); protocol services reach it over `radio.*`, under a
  per-connection lease that radiod gives to one client and never takes away.
  meshcored is such a service and links no radio library.
- **RIFT is a client of `mesh.*`** on one socket, asynchronous throughout
  (apps/rift/rift_ipc.h), keyed by whole 32-byte public keys, and built on
  the rule that a value not known is absent (docs/api/mesh.md).
- **The image is a Buildroot build** with the pinned Xuantie GCC 14 glibc
  toolchain (docs/BUILD_ENVIRONMENT.md); Buildroot's config does not build
  Rust, and changing the build environment needs a proposal (AGENTS.md).
- **Lifecycle** is BusyBox init scripts under `pos-supervise`, and system-wide
  changes the owner asks for from the UI are sysd jobs in a child with a
  restore on failure (`radio_setup.*`, services/sysd/sysd_radio.h).

What UMSHNO is (VERIFIED from KrakenSaten/UMSHNO at `a221c7cc`): a Rust
workspace. Its protocol, MAC and crypto crates (`umsh-core`, `umsh-mac`,
`umsh-node`, `umsh-crypto`) are `no_std`; its **device stack** - the ULCP
session driver, radio multiplexer and device node (`umsh-ulcp-runtime`,
`umsh-ulcp-device`), the chat node and store (`umsh-communicator`) - is
shared by every UMSHNO board and already runs **on a Linux host** in
`firmware/host-communicator`, a whole UMSH device whose radio is an IP
multicast group and whose storage is files. Its persistence (identity file,
frame-counter reservations written durably, a flash-image chat store) and
entropy (the kernel's, through `rand`) are host implementations UMSHNO
maintains.

What the T-Deck taught (RIFT ADR 0001, the hardware qualification and the
pre-merge audit):

- each engine in its own runtime, unchanged, rather than one re-hosted in the
  other's (F9: UMSHNO's guarantees are properties of its runtime);
- the frame counters flushed before a switch, and a flush that fails stops
  the switch (`prepare_for_dfu`);
- full public keys for direct conversations, never a prefix (audit U-3);
- message history restored into RIFT at start (U-4);
- UMSH's North-American default profile is wrong for Europe: start on the
  EU/UK narrow plan;
- responsiveness comes from the client never waiting (a key showed up to a
  second late until UMSHNO drew in the turn that took the input), and from
  not repeating expensive work per frame (audit R-1).

## Options

**A. A UMSH implementation inside meshcored.** One protocol service with two
cores. *Challenged:* meshcored is a C/C++ port of MeshCore's runtime; UMSH is
Rust whose device stack is not designed to be embedded in a foreign event
loop. Two protocols would share one address space, one state directory and
one crash. It rewrites nothing UMSHNO would maintain, but it re-hosts all of
UMSHNO's runtime in someone else's process - exactly the T-Deck's rejected
option 1.

**B. UMSHNO's protocol crates only, a new device stack in Doors.** Link
`umsh-mac`/`umsh-node` and write identity, counter, chat and channel handling
here. Smaller binary. *Rejected:* it duplicates the chat store, counter
reservations, forward secrecy records and identity handling UMSHNO already
maintains and tests, and every one of those is where the T-Deck work found
its defects. "Reuse shared protocol code rather than duplicating it."

**C. A UMSHNO companion device over a serial or BLE link.** Run a separate
UMSH radio. *Rejected:* the K230 has one SX1262 and radiod owns it.

**D. Chosen: `umshnod`, a second protocol service.** A Rust daemon in
`services/umshnod` that **is** a UMSHNO device: UMSHNO's own ULCP session,
radio multiplexer, device node and chat node, wired as `host-communicator`
wires them, pinned to one UMSHNO revision; its radio is radiod over
`radio.*`, its storage files in its own state directory, and it answers RIFT
on `umshnod.sock` with the `mesh.*` method and event names wherever UMSH
means the same thing. Only one of meshcored and umshnod runs; sysd switches
between them; RIFT reads whichever is chosen.

| | A in meshcored | B crates only | **D umshnod** |
|---|---|---|---|
| UMSHNO code reused | protocol only, re-hosted | protocol only | protocol, MAC, device stack, store, counters |
| Doors code added | a second core in C++/Rust FFI | identity, counters, store, channels | a radiod PHY, the mesh.* mapping, lifecycle |
| Isolation | one process, one state dir | own process | own process, own 0700 state dir, own socket |
| Radio ownership | radiod's lease | radiod's lease | radiod's lease |
| RIFT | unchanged socket | new client | same client, other socket, capabilities |
| Build | Rust in meshcored's build | Rust service | Rust service, prebuilt into the image |

## Decision

Option D.

```
                 ┌─ meshcored ─ mesh.* (meshcored.sock) ─┐
SX1262 ─ radiod ─┤      one runs, chosen by sysd        ├─ RIFT
     radio.*     └─ umshnod  ─ mesh.* (umshnod.sock)  ──┘
     + lease        UMSHNO device stack, pinned
```

1. **`umshnod` is a UMSHNO device.** UMSHNO's code runs unchanged:
   `driver::run_with_storage`, `radio_mux`, `device_node::{bring_up,
   pump_loop, identity_blob_loop, dev_sync_loop, identity_profile_loop,
   beacon_loop, reboot_quiesce_loop}`, `task::{listen, run}` over a
   `CommunicatorNode` with a `FlashMapStore` in a file. Its PHY
   (`src/phy.rs`) serves the multiplexer's radio channel the way a board's
   `device_runner` serves a chip, over radiod: `radio.acquire` (never
   taken), `radio.configure` with the profile UMSHNO's session applies,
   `radio.send_async` and the one `radio.tx_done` per `tx_id` (or unknown at
   a deadline), `radio.rx` with radiod's RSSI and SNR. One transmit at a
   time, as radiod allows.
2. **Nothing transmitted unasked.** `advert_loop` (startup beacon, periodic
   adverts and beacons) and `admin_responder` (remote administration) are not
   run. umshnod transmits what RIFT asks (`mesh.send`, `mesh.advert`) and what
   UMSH owes a sender (acknowledgements, answers to identity and
   advertisement requests), as meshcored does.
3. **One API vocabulary, honest capabilities.** umshnod answers the `mesh.*`
   methods whose meaning UMSH shares - info, status, identity, set_name,
   nodes, node, node_remove, channels, channel, channel_add (by name),
   channel_remove, messages, send (to a whole key or a channel), advert,
   subscribe - and the events state, node, channel, message, activity. It
   reports `protocol: "umsh"` and a capability for every operation, each
   explicitly true or false. MeshCore's own methods (path hash, explicit
   routes, repeater sessions, app datagrams, the receive log) are refused by
   name (code 6). No MeshCore field is filled with a UMSH look-alike: UMSH's
   facts go under their own names (`address`, `verified`, `heard_hops`,
   `channel_id`, `saved`). Two UMSH-only methods: `mesh.radio` /
   `mesh.set_radio` (UMSHNO's vetted profiles, limited to radiod's region),
   and `mesh.quiesce` / `mesh.resume` (below).
4. **The engine is a choice sysd keeps.** `$POCKETOS_STATE_DIR/mesh/
   engine.conf` (`engine=meshcore|umshno`, absent = meshcore) decides which of
   S65meshcored and S66umshnod starts its daemon; a boot starts one.
   `mesh_engine.switch` (services/sysd/sysd_mesh.c) is a job in a child:
   validate → **umshnod's `mesh.quiesce`: nothing more transmitted, the frame
   counters flushed (UMSHNO's `prepare_for_dfu`), the lease handed back; a
   flush not confirmed stops the switch with nothing changed** → engine.conf
   written → the old engine stopped → the new engine started and proven by
   `mesh.status` holding the lease → on any failure the new one stopped, the
   file put back, the old one started and proven again. No reboot; Doors and
   radiod keep running.
5. **RIFT follows the choice.** It asks sysd (`rift_engine.c`, asynchronous,
   MeshCore until sysd says otherwise) and reads that service. When the
   engine changes, the connection is closed and the model - nodes, channels,
   messages, read marks, receive log, selection - is let go of before the
   other service is read: nothing of one engine's mesh is ever shown as the
   other's. SYSTEM gains MESH PROTOCOL (a confirmation whose default is
   STAY) and, on UMSHNO, UMSHNO RADIO; MeshCore-only parts are hidden on
   UMSHNO rather than approximated.
6. **Built outside Buildroot, installed whole or not at all.** umshnod is
   cross-built with the host's stable Rust for `riscv64gc-unknown-linux-gnu`,
   linked by the pinned Xuantie GCC against its glibc 2.33
   (`platforms/k230/scripts/build_umshnod.sh`, `--locked`). An image carries
   it only when `apply_to_sdk.sh` is given one (`POCKETOS_UMSHNOD_BIN`), and
   then carries `S66umshnod` with it; `check_rootfs.sh` refuses one half
   without the other. Without it an image is exactly as before. The
   Buildroot config is not changed.

### Pinning

Every UMSHNO crate comes from one revision of KrakenSaten/UMSHNO, named once
per crate in `services/umshnod/Cargo.toml`; `Cargo.lock` records every other
dependency; the two `lora-rs` patches UMSHNO's own workspace applies are
repeated at the same revision (a dependent does not inherit `[patch]`). M1
pins `c3ee34a8` on UMSHNO's `feat/k230-linux-host` (draft PR), which is
`a221c7cc` (main, PR #28) plus the one UMSHNO change this needed:
`CommunicatorNode::known_nodes` and `held_channels`, read-only plain facts
(whole keys, seconds since heard, channel identifiers) that a client other
than a screen needs and `PeerSummary` does not carry. **Before merge the pin
must move to a UMSHNO main commit** that contains that change.

The Rust toolchain is not pinned: the artefact records the `rustc` that built
it (BUILD_INFO.txt). Pinning one is a build-environment change, proposed
here, not made: if accepted, `rust-toolchain.toml` in `services/umshnod`
with the version UMSHNO's CI uses.

## Consequences

- **Isolation by process and file.** Each engine keeps its own identity,
  keys, contacts, channels, messages, drafts, radio profile and counters:
  meshcored in `/var/lib/pocketos/meshcored`, umshnod in
  `/var/lib/pocketos/umshnod` (0700, files 0600, umask 077). Nothing is
  migrated; MeshCore's data is never read or written by umshnod.
- **Exclusive radio ownership** is radiod's lease, which holds whatever runs.
  The init scripts and the switch make sure only one engine runs on purpose.
- **A switch takes seconds, not a reboot**: quiesce (bounded 10 s, usually
  milliseconds), stop, start, lease. While UMSHNO is chosen, MeshCore's
  dependents have no service: DOORS Companion's mesh sync (gatewayd reads
  meshcored), Fleet's mesh link (app datagrams), and anything else on
  `meshcored.sock` see "not answering", as on a unit where MeshCore is
  disabled. PacketShark is unaffected: it observes radiod passively and
  never holds the lease; it decodes MeshCore frames and shows UMSH frames
  as unrecognised.
- **Size and resources** (measured, see Evidence): a 1.92 MB riscv64 binary;
  on the host 6.4 MB RSS, 0.07 % CPU idle, 2.1 MB on disk.
- **A new language in the tree.** `services/umshnod` is Rust with
  `cargo fmt`, `cargo clippy` clean, unit tests, and a two-process harness.
- **UMSHNO's evolution reaches Doors by moving one pin.** A UMSHNO change to
  its device stack or chat store's on-disk format is a Doors change too; the
  harness is what checks it (UMSHNO's own rule, "persisted state is sacred",
  applies to the files in umshnod's state directory).

### Not in M1 (stated in docs/services/UMSHNOD.md, "Limitations")

UMSHNO's contact exchange, private channels by link, forward secrecy toggles,
reactions, edits, pings and route holds are not exposed; there is no MAP
position for UMSH nodes; `mesh.messages` keeps UMSH's own message ids (they
survive restarts, unlike meshcored's); CAD before transmit and per-frame
power are not available through radiod (radiod has no LBT); no RX LOG for
UMSH frames.

## Security and persistence

| Concern | How it is handled |
|---|---|
| Identity | Made once from the kernel's random source (`getrandom` via `rand`), written 0600, the directory synced after the rename. A file that exists and cannot be read stops the service; it is never replaced with a new key |
| Frame counters, replay | UMSHNO's own durable reservations (`TokioFileCounterStore`: write, fsync, rename, directory fsync) ahead of use, so a crash or power cut skips ahead and never reuses one. Flushed on quiesce and on SIGTERM; the switch refuses to continue when the flush is not confirmed. Tested: a `kill -9` and a clean stop, each followed by a frame the peer accepts (a reused counter would be dropped as a replay) |
| Two processes, one identity | UMSHNO's state lock: a second umshnod on the same directory exits; the init script also refuses to start one beside an unsupervised one |
| Secrets over IPC, in logs, in RIFT | No private key, channel key, channel tag or counter value is in any answer or event; channels are named by slot and their public two-byte identifier. The log carries no message text. Tested by searching every frame and the logs for the private key |
| Chat store durability | The store is `sequential-storage` (built for cut writes) over a file each write and erase of which is `sync_data`'d before it is reported done |
| Cross-protocol contamination | Separate processes, sockets, state directories; RIFT empties its model when the engine changes |
| What this is not | **Not a hardware security boundary.** Both services run as root on one Linux kernel; a compromised root process can read either state directory. Separation is by process and file permission, and by only one engine running, as on the T-Deck it is by layout and by one image running |
| Regulation | radiod's region guard (EU868: 863-870 MHz, at most 14 dBm) is the last word; umshnod's session is configured with the same bounds and offers only vetted profiles inside them; UMSHNO's duty-cycle ledger applies the profile's limit (10 % on the EU narrow plan). The start-up power is 2 dBm, as meshcored's |

## Evidence

| Claim | Class | Basis |
|---|---|---|
| UMSHNO's device stack builds and links for riscv64gc-unknown-linux-gnu with the Xuantie GCC | VERIFIED (compile) | build_umshnod.sh from a clean clone: 1,921,608 B, RISC-V lp64d (`0x5, RVC, double-float ABI`), glibc ≤ 2.33 = the toolchain sysroot's |
| A UMSH exchange between two umshnod processes: advert, discovery by whole key, direct message and ACK, named channel | VERIFIED host | tests/umshnod_harness.py, 60 checks, two processes over a stand-in radiod and mock air |
| Nothing is transmitted unasked | VERIFIED host | same: no frame on the air in the first 4 s after both are online |
| Counters survive kill -9 and stop; no reuse | VERIFIED host | same: the peer accepts the next frame after each |
| The lease is never taken; quiesce hands it back; resume takes it again | VERIFIED host | same |
| umshnod against the real radiod (mock backend) | VERIFIED host | smoke run: lease, profile 869.618/62.5/SF8/CR8/sync 0x12/preamble 32/2 dBm applied |
| The switch's order, quiesce gate and rollback | VERIFIED host | tests/sysd_mesh_test.c, 33 checks, scripts and services faked |
| RIFT follows the engine, hides MeshCore-only parts, asks behind a confirmation | VERIFIED host | tests/rift_engine_test.c (17), rift_app_test `umsh` session against the real umshnod (19, both orientations) |
| UMSH sync word 0x1424 is RadioLib's 0x12, which radiod takes | DOCUMENTED | RadioLib `setSyncWord` register layout; umshnod/src/lora.rs test |
| The profile's duty-cycle limit is enforced by UMSHNO's `DutyLedger` | DOCUMENTED | the session is given `default_duty_limit` from the profile and the device node the ledger, as on UMSHNO's boards; not exercised by a test here |
| Resource use on the host (x86-64 release build) | VERIFIED host | 6.4 MB RSS idle and after 50 direct messages, 0.07 % CPU over 60 s idle, `mesh.nodes` 0.1 ms, `mesh.messages` (256) 1.4 ms, 2.07 MB state directory. **Not** a K230 measurement |
| umshnod on the K230 and the SX1262, receive only: waits for a held lease, takes a free one, applies the UMSH EU profile, receives, sends nothing, quiesces with counters saved; 5.2 MB RSS, 0.09 % CPU | VERIFIED hardware | Unit A bench run 2026-12-13 (docs/services/UMSHNOD.md, "Evidence") |
| sysd's switch on a unit: MeshCore to UMSHNO and back, one engine holding the radio at a time, counters saved | VERIFIED hardware | Unit A 2026-12-13: 1.6 s each way, from the command line |
| UMSH Public channel between the K230 and a T-Deck on UMSHNO, both ways | VERIFIED hardware (owner-reported) | the owner, 2026-12-13, Unit A on the M1 build 9c02cc90; not logged in this repository |
| The pre-merge audit's findings F-1 to F-8 and F-13 corrected | VERIFIED host | d31699e8: harness 87 checks, sysd_mesh_test 39, initscript_test, rift_model_test, rift_app_test (master's 2 failures only) and its `umsh` session against the real umshnod; docs/services/UMSHNOD.md, "Pre-merge audit" |
| The corrected build on Unit A, receive only: switch both ways, channel slots across restarts, leave after a start, radio off and back, nothing transmitted | VERIFIED hardware | 6ed16047, 2026-12-13 (docs/services/UMSHNOD.md, "Evidence") |
| On air with a T-Deck on UMSHNO: Public both ways, direct messages from the K230 acknowledged (6 of 6), frame counters across a restart and a power cut | VERIFIED hardware | Unit A 6ed16047, 2026-12-13 (docs/services/UMSHNOD.md, "RF qualification", results) |
| Named channels on air; direct messages from the T-Deck | **UNRESOLVED** | that T-Deck's UI has neither |

## Pre-merge audit (2026-12-13)

An independent audit of the M1 PRs found two merge blockers - channels
joined after a restart never reached RIFT (F-1), and a frame the radio could
not take wedged UMSHNO's MAC so the switch away was refused (F-2) - and
smaller defects (F-3 to F-8, F-13); checking the corrections on Unit A found
one more (C-1: a channel leave in the first seconds after a start did
nothing but was reported done). All are corrected without changing this
decision: the slot RIFT names a channel by is now umshnod's own persistent
map onto UMSHNO's chat ids, a transmit the radio cannot take fails at once,
and the MAC is told the modulation radiod applied. F-9 (transient BUSY on
configure), F-10 (licence notices: required before a released image carries
umshnod), F-11 (UMSHNO's bounded receive-window replay after a crash,
upstream behaviour), F-12 (history re-read as unread) and F-14 (blocking
syncs) are recorded with their reasons in docs/services/UMSHNOD.md.
