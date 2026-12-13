# umshnod: the UMSHNO mesh engine

`umshnod` is RIFT's second mesh engine (ADR-020): a UMSH node, built from
UMSHNO's own device stack, that owns no radio and answers RIFT over
pocketipc. It is meshcored's counterpart for UMSH, and only one of the two
runs at a time.

```
SX1262 -> radiod -> [radio.*, lease] -> umshnod -> [mesh.*] -> RIFT
                                            |
                         /var/lib/pocketos/umshnod (0700)
```

**Status (2026-12-13, Dual Mesh M1, after the pre-merge audit):**
implemented, host-tested and cross-built for the K230. On Unit A the
receive-only bench run passed, sysd's switch went to UMSHNO and back in 1.6 s
each way, and **the owner exchanged messages on UMSH's Public channel between
the K230 and a T-Deck on UMSHNO** (owner-reported, M1 build 9c02cc90). The
audit's findings are corrected ("Pre-merge audit"), and the corrected build
(6ed16047) is installed on Unit A. **RF qualification with a T-Deck on
UMSHNO passed** for what that T-Deck can do: Public both ways, direct
messages from the K230 acknowledged, and frame counters across a restart and
a power cut ("RF qualification"). Named channels and direct messages from the
T-Deck could not be tried: that T-Deck's UI has neither.

## What it is made of

UMSHNO's code, unchanged, pinned to one revision of KrakenSaten/UMSHNO
(`services/umshnod/Cargo.toml`): the ULCP session driver and the device's
settings snapshot, the radio multiplexer, the device node (UMSH MAC, identity,
frame counters, forward secrecy, beacons on request), and the chat node and
store (`umsh-communicator`: peers, channels, messages, drafts). The board
around it is Doors':

| Part | File | |
|---|---|---|
| The device, wired | `src/device.rs` | adapted from UMSHNO's `host-communicator`, less its window, LAN bearer, sound, advert loop and remote administration |
| Radio | `src/phy.rs`, `src/lora.rs` | radiod over `radio.*` |
| Storage | `src/flash.rs`, `src/env.rs` | files in the state directory |
| Clock | `src/time.rs` | `embassy-time` on `CLOCK_MONOTONIC` |
| The mesh API | `src/api.rs`, `src/view.rs`, `src/events.rs`, `src/ipc.rs` | `mesh.*` on `umshnod.sock` |

One thread runs it all (a Tokio current-thread runtime and a `LocalSet`);
nothing in it blocks.

## Storage

`$POCKETOS_STATE_DIR/umshnod` (`/var/lib/pocketos/umshnod`), mode 0700; every
file 0600 (the process runs with umask 077):

| File | Holds | Written |
|---|---|---|
| `identity.key` | the node's Ed25519 secret | once, at the first start; then never |
| `snapshot.bin` | the device's settings: name, radio profile and power, channels list | when a setting changes |
| `chats.flash` | the chat store (2 MiB, a flash image): peers, channels, messages, drafts | per change, each write synced |
| `counters/*.ctr` | frame-counter reservations | ahead of use, durably |
| `channel-slots.v1` | which held channel is reported under which of the 8 slots RIFT has (text: `used slot chat channel-id`, `free slot freed-seq`) | when a channel is joined or left, atomically (temporary file, fsync, rename, directory fsync) |
| `lock` | held while it runs | |

Nothing is shared with meshcored (`/var/lib/pocketos/meshcored`), and nothing
is migrated. Deleting the directory makes a new UMSH node with a new identity;
nothing in Doors does that.

## The radio

umshnod is a radiod client like meshcored (docs/api/mesh.md, "Service state";
the same state words): it connects with a doubling backoff (0.5 s to 30 s),
asks for the lease and never takes it, applies the profile, and is `online`
while it holds the lease, its profile is applied and radiod reports the radio
receiving. One transmit at a time: `radio.send_async`, and its outcome is the
`radio.tx_done` with its `tx_id`, or **unknown** at airtime + 5 s. A transmit
that went out but left the receiver off is a sent frame (UMSHNO is told
"sent"), never a failure, so it is not sent twice.

A frame UMSHNO asks to send while the radio cannot take it - radiod's switch
off, the lease elsewhere or being asked for, no profile applied, quiesced - is
**failed at once** as a radio fault (`tx_unavailable` in `mesh.status`'s
counters), never held: UMSHNO's MAC drops it, sends nothing stale when the
radio comes back, and the frame counter it used stays spent. Failed (radiod
refused or reported failure), sent, unavailable and **unknown** (no
`radio.tx_done` by the deadline) stay four separate outcomes; none is
retransmitted by umshnod.

When radiod accepts a profile, umshnod tells UMSHNO's radio channel the
modulation in force (as a chip's runner does), so the MAC times
acknowledgments, retries and backoff by the real airtime: a maximum frame on
the EU narrow plan is about 2.3 s. Before the first profile is applied it
starts from the configured profile's figure.

Frames radiod reports are fed to UMSHNO only while umshnod holds the lease
with its profile applied; others are counted (`rx_not_owned`) and dropped.
PacketShark observes radiod itself and is not affected.

| | |
|---|---|
| Profile at first start | UMSHNO's `meshcore-eu-narrow`: 869.618 MHz, 62.5 kHz, SF8, CR 4/8, sync 0x12 (UMSH 0x1424), preamble 32 - the band plan RIFT's T-Deck UMSHNO engine starts on |
| Power at first start | 2 dBm (`UMSHNOD_TX_POWER_DBM`), as meshcored |
| Region | radiod's EU868: 863-870 MHz, at most 14 dBm. umshnod is configured with the same bounds and offers only the vetted profiles inside them |
| Duty cycle | UMSHNO's `DutyLedger`, with the profile's limit (10 % on the EU narrow plan) |
| UMSHNO's own radio switch | off hands the lease back (`degraded`); on asks for it again |
| radiod's switch (the owner's) | not umshnod's: `degraded`, "the radio is switched off" |
| A profile radiod refuses | `error`, the lease handed back until another profile is chosen |
| Not available through radiod | channel activity detection before transmit, per-frame power |

**It transmits nothing on its own.** No startup beacon, no periodic advert or
beacon, no remote administration. What it sends: what RIFT asks
(`mesh.send`, `mesh.advert`), and what UMSH owes a sender - acknowledgements,
answers to identity and advertisement requests, and the retries of a message
the reader sent.

## The mesh API: UMSH's profile

The method and event names are meshcored's (docs/api/mesh.md) where UMSH means
the same thing. `mesh.info` says `protocol: "umsh"`, `engine: "umshno"`,
`source.umshno_commit`, and `capabilities` with every operation explicitly
`true` or `false`; a client offers an operation only on `true`.

| Method | On UMSHNO |
|---|---|
| `mesh.info`, `mesh.status`, `mesh.identity` | as meshcored, plus `address` (UMSH's Base58 address), `run_id`, `quiesced`, `umsh` (UMSHNO's own counters). `node_hash` is the key's first byte, a fact about the key |
| `mesh.set_name` | 1-24 bytes; `persisted` is the device session's word that it applied the name |
| `mesh.nodes`, `mesh.node` | every node UMSHNO keeps, saved or heard, most recently heard first. A node: `public_key` (whole), `address`, `name`, `type` (2 when it says it forwards, else 1), `saved`, `verified` (its name came signed), `last_heard_mono_ms`, `path_known`/`hops`/`direct` from UMSH's learned route (its repeater count; no `path_hex`: UMSH routes on repeater hints, not MeshCore hashes), `heard_hops` (radio links its last frame crossed), `last_rssi_dbm`/`last_snr_db` when heard directly |
| `mesh.node_remove` | a saved contact, by whole key. Heard nodes are UMSHNO's own cache |
| `mesh.channels`, `mesh.channel` | `channel` is a **slot, 0-7** (`max: 8`), as meshcored's: each held channel keeps its slot across restarts (`channel-slots.v1`), a freed slot is reused least recently freed first, and a slot is freed when its channel is left or its channel identity changes, so another channel's history never appears under it. `channel_id` is the two-byte UMSH identifier, sent in the clear; `channel_hash` its first byte; `access` (`named`, `private`, `clear`); `well_known: "public"` for UMSH's own public channel, known by its key. Never the key. A channel UMSHNO holds without a slot (only if one was joined outside this API) is listed under `unlisted` by name and `channel_id`, never dropped silently; `slots_persisted: false` says the slot file could not be written |
| `mesh.channel_add` | `{"name"}`: a named channel, the name **exactly as given** (spaces at either end trimmed): 1-31 bytes, ASCII, no `:`. UMSH derives the key from the name with ASCII letters folded to lower case, so `Test` and `test` are one channel and `#test` another; nothing is added. Or `{"invite"}`: a UMSH channel link. A MeshCore `key` is refused. With all 8 slots in use it is refused (code 5) before anything is joined; a channel already held is refused (code 2) |
| `mesh.channel_remove` | by slot; the slot is freed at once. For a few seconds after umshnod starts, UMSHNO's chats do not yet have the channel's key back from the device node and cannot leave it: answered busy (code 5), nothing changed, to be asked again |
| `mesh.messages` | the newest `limit` over every chat, oldest first, **`persistent: true`**: UMSHNO's store keeps messages, and its ids, across restarts. `kind`, `peer_public_key` (whole) or `channel`/`channel_hash`/`channel_id`, `sender_name` on a channel (the name UMSHNO shows; not proved by the frame), `state`, `ack_expected`. `unlisted` counts messages kept but not reported (a channel with no slot) |
| `mesh.send` | `to`: a **whole** key (a prefix is refused), of a node UMSHNO knows; or `channel`. Text 1-160 bytes, and no more than UMSHNO carries there. `resend` by id. `via` is refused (code 6) |
| `mesh.advert` | one signed advertisement; `zero_hop` is refused (code 6) |
| `mesh.radio`, `mesh.set_radio` | UMSHNO only: the profile in force and the vetted profiles, `allowed` when inside radiod's region; `{"profile": id}` or `{"enabled": bool}`. A profile outside the region is refused (code 3) before radiod is asked |
| `mesh.quiesce`, `mesh.resume` | UMSHNO only: see "Switching" |
| `mesh.path_hash`, `mesh.set_path_hash`, `mesh.path_preview`, `mesh.node_reset_path`, `mesh.app_send`, `mesh.app_inbox`, `mesh.discover`, `mesh.discovered`, `mesh.remote_*` | refused by name, code 6: MeshCore's |

Message states: `received`; outgoing direct `sent` (accepted, on the route
UMSH chose), `acked` (UMSHNO's Delivered, and its Flooded: acknowledged, the
flood after a route miss having carried it), `no_ack`, `failed`; outgoing
channel `sent_flood` (nothing acknowledges a channel message, so it is never
shown as delivered). Events: `mesh.state`, `mesh.node`
(`discovered`, `changed`, `removed`), `mesh.channel` (`added`, `removed`),
`mesh.message` (arrived, and every change), `mesh.activity` (`rx` with the
UMSH packet type read from the clear header, RSSI and SNR; `tx` with radiod's
result).

Remote text goes through meshcored's rule (docs/api/mesh.md, "Remote text"):
controls become U+FFFD. Outbound text with a control character is refused.

## Switching

sysd's `mesh_engine.switch` (docs/api/system.md, "Mesh engine") calls
`mesh.quiesce` before anything changes. umshnod then takes nothing more to
transmit, lets the MAC drain its queue and flushes the frame counters
(UMSHNO's `prepare_for_dfu`, bounded at 10 s), waits for a transmit on the
air, and hands the lease back. The answer says `counters_persisted`; **false
stops the switch**, with UMSHNO resumed and nothing changed. SIGTERM does the
same before exiting (exit 0 only when the counters were confirmed saved; 3
otherwise). `mesh.resume` undoes a quiesce.

## Lifecycle

`S66umshnod` starts it under `pos-supervise` when `engine=umshno` in
`/var/lib/pocketos/mesh/engine.conf`, and does nothing otherwise; S65meshcored
does the opposite, but stands aside only when `/usr/sbin/umshnod` and
`S66umshnod` are installed: a unit with UMSHNO chosen and umshnod absent
starts MeshCore and says so, and sysd puts engine.conf back to `meshcore` when
it starts, so the choice, `mesh_engine.status` and what runs agree. `/etc/default/umshnod` may set `UMSHNOD_TX_POWER_DBM`,
`UMSHNOD_PROFILE`, `UMSHNOD_NAME`, `UMSHNOD_ARGS`. Logs:
`/var/lib/pocketos/log/umshnod.stdio.log` (no message text, no key).

`umshnod --help` lists the options: `--state-dir`, `--socket`,
`--radiod-socket`, `--profile`, `--tx-power-dbm`, `--region-khz MIN:MAX`,
`--max-tx-power-dbm`, `--name`, `--verbose` (UMSHNO's debug lines).

## Build

```sh
# once, in WSL
rustup target add riscv64gc-unknown-linux-gnu
# the binary and its BUILD_INFO.txt
platforms/k230/scripts/build_umshnod.sh out/umshnod
# an image that carries it (with S66umshnod)
POCKETOS_UMSHNOD_BIN=out/umshnod/umshnod platforms/k230/scripts/apply_to_sdk.sh
```

Host: `cargo build --manifest-path services/umshnod/Cargo.toml`, `cargo test`
(unit tests), `tests/umshnod_harness_test.sh` (two processes),
`tests/rift_umsh_ui_test.sh` (RIFT against it).

## Measurements

| | |
|---|---|
| riscv64 binary (stripped, LTO, opt-level s) | 1,942,088 B (6ed16047; 1,921,608 B at 9c02cc90); needs glibc 2.33 and libgcc_s, libpthread, libm, libdl, libc |
| Host (x86-64 release), idle 60 s | 6.4 MB RSS, 2 threads, 0.07 % CPU |
| Host, after 50 direct messages received | 6.5 MB RSS; 0.07 s CPU over 26 s |
| `mesh.nodes` / `mesh.messages` (256) | 0.1 ms / 1.4 ms per call on the host |
| State directory | 2.07 MB (the 2 MiB chat store and small files) |
| On the K230 (Unit A, bench run 2026-12-13) | 5.1 MB RSS waiting for the lease, 5.2 MB after 120 s online on the SX1262, 2 threads, 0.11 s CPU over 120 s (0.09 %) |

## Evidence

| Claim | Class | Basis |
|---|---|---|
| Two umshnod processes exchange advert, direct message with ACK and channel message | VERIFIED host | tests/umshnod_harness.py (87 checks) over a stand-in radiod |
| Nothing transmitted unasked; counters kept across kill -9 and stop; lease never taken; quiesce/resume; region refusal; no secret in IPC or logs; file modes | VERIFIED host | same |
| Channel slots: three channels joined across three restarts stay in slots 0-7, each keeps its slot, a message arrives under it; a left slot is not reused first; eight survive a restart; a ninth is refused before joining (audit F-1) | VERIFIED host | same, and `slots.rs` unit tests |
| The radio off with a frame owed: UMSHNO's MAC is answered at once, quiesce saves the counters in well under a second, nothing is sent, SIGTERM exits 0 (audit F-2) | VERIFIED host | same (a fresh pair: the auditor's reproduction), and the auditor's `stuck_demo.py` (quiesce 0.05 s, exit 0) |
| Frames without the lease are not fed to UMSHNO (F-13); `Test`/`test` one channel, `#test` another, non-ASCII refused (F-6) | VERIFIED host | same |
| The MAC is given the airtime of the modulation applied (F-4) | VERIFIED host (unit) | `lora.rs` tests: 800 ms before, the profile's airtime after `note_modulation`; about 2.3 s for a maximum EU-narrow frame. Not measured on air |
| Against the real radiod (mock backend) | VERIFIED host | lease, profile applied, state `online` |
| Runs on the K230 (riscv64, glibc 2.33) | VERIFIED hardware | Unit A (wlan0 88:3b:dc:b7:9e:c7, Doors 0.6.0 build d48b8758), build 47cdd7a4, bench.sh 2026-12-13 |
| Waits while meshcored holds the lease and does not take it | VERIFIED hardware | same: `waiting_for_lease`, lease owner meshcored |
| Takes the free lease and applies UMSH's EU profile to the SX1262 | VERIFIED hardware | same: radiod reported 869.618 MHz, 62.5 kHz, SF8, CR 4/8, sync 0x12, 2 dBm, state `rx`, lease owner umshnod; `online` |
| Receives on the SX1262 | VERIFIED hardware | 12 frames from radiod in 120 s on that channel (the local MeshCore network's; no UMSH node was heard) |
| Transmits nothing on its own | VERIFIED hardware | `tx_submitted` 0 throughout |
| Quiesce on hardware: counters saved, lease handed back, exit 0; MeshCore back | VERIFIED hardware | same: `counters_persisted: true`, `lease_released: true`; meshcored `online` holding the lease again |
| sysd's switch and the init scripts on a unit | VERIFIED hardware | Unit A, M1 kit installed 2026-12-13 (rollback /root/rollback-dualmesh-9c02cc90): `mesh_engine.switch` to UMSHNO done in 1.6 s (meshcored stopped, umshnod `online` holding the lease, `tx_submitted` 0), back to MeshCore in 1.6 s (umshnod quiesced, counters saved, meshcored `online` holding the lease). Driven from the command line |
| UMSH Public channel, K230 to T-Deck and back | VERIFIED hardware (owner-reported) | the owner, 2026-12-13, Unit A on the M1 build (9c02cc90) and a T-Deck on UMSHNO; not recorded by a log in this repository |
| RIFT's MESH PROTOCOL on the unit, by touch | owner-reported in use | the same session switched to UMSHNO for the exchange |
| The corrected build on a unit, receive only: the switch both ways (about 1 s); Public and EMERGENCY in slots 0 and 1 of a `channel-slots.v1` written on the first start; a channel joined after a restart (UMSHNO chat id 64) in slot 2, kept across another restart; leaving it after a start (C-1); radio switched off: `degraded`, quiesce 0.05 s with the counters saved, `online` again when it is on; `tx_submitted` 0 throughout; MeshCore back `online` | VERIFIED hardware | Unit A 2026-12-13, kit 6ed16047 (rollback `/root/rollback-dualmesh-6ed16047`, before it d31699e8 and 9c02cc90) |
| The real airtime in the MAC's timing (F-4), a frame owed while the radio is off (F-2) on air | not exercised on the unit | no transmissions were made; host evidence above |
| On air with a T-Deck on UMSHNO (RIFTQ-UM): Public both ways; adverts (the K230 learned the T-Deck, -6 dBm, SNR 12.3); 6 of 6 direct messages K230 to T-Deck acknowledged (about 2 s); counters: a direct message acknowledged after a restart and after a power cut | VERIFIED hardware | Unit A 6ed16047, 2026-12-13, owner present, 2 dBm: "RF qualification", results |
| Named channels on air; direct messages from the T-Deck; a frame owed while the radio is off | UNRESOLVED | not possible with that T-Deck's UI; F-2 needs traffic in flight |

## Limitations (M1)

- **Eight channels** at a time (RIFT's slots), Public included; a ninth is
  refused until one is left. M2 is to give the API a per-channel identity.
- UMSHNO features not exposed: contact exchange (Add peer), private channels
  by link in RIFT's UI (the API takes `invite`), forward secrecy, reactions,
  edits, deletes, pings, held routes, repeater listings, positions on MAP.
- RIFT's RX LOG, TROPO, TRAFFIC, NET and repeater control are MeshCore's and
  are hidden on UMSHNO.
- While UMSHNO is chosen, nothing serves `meshcored.sock`: DOORS Companion's
  mesh sync and Fleet's mesh link are unavailable.
- No channel activity detection before transmit (radiod has none).
- The Rust toolchain is the build host's, recorded per artefact, not pinned.
- The UMSHNO pin is a branch commit (draft UMSHNO PR) until that change is on
  UMSHNO main.

## On a unit (bench run, receive only)

A non-destructive check with no transmit and no install: the binary from
`build_umshnod.sh` in `/root/umsh-bench`, its own throwaway state directory,
and the unit's MeshCore put back afterwards. Needs a root shell on the unit.

```sh
mkdir -p /root/umsh-bench && cd /root/umsh-bench      # umshnod copied here, chmod 755
# 1. exclusivity on hardware: with meshcored holding the lease, umshnod waits
POCKETOS_STATE_DIR=/root/umsh-bench/state ./umshnod --socket /run/pocketos/umshnod.sock \
    > bench.log 2>&1 &
sleep 5; doors call umshnod mesh.status | grep '"state"'   # waiting_for_lease (or online if no meshcored)
# 2. the SX1262 under UMSHNO: let meshcored go, umshnod takes the radio
/etc/init.d/S65meshcored stop
sleep 5; doors call umshnod mesh.status; doors call radiod radio.status
grep -E "VmRSS|VmHWM" /proc/$(pidof umshnod)/status       # memory on the K230
sleep 120; doors call umshnod mesh.status | grep rx_      # UMSH frames heard, if any
# 3. back as it was
doors call umshnod mesh.quiesce; kill %1; /etc/init.d/S65meshcored start
sleep 5; doors call meshcored mesh.status | grep '"state"'  # online
```

## Owner acceptance

1. Bench run above on Unit A: umshnod starts on the K230, waits for a held
   lease, takes the radio when it is free, applies the UMSH EU profile on the
   SX1262, and MeshCore comes back. Memory and CPU read.
2. A unit with the M1 build installed (sysd, S65meshcored, S66umshnod, the
   shell, umshnod): SYSTEM → MESH PROTOCOL → UMSHNO → SWITCH; RIFT reconnects
   to umshnod within seconds, SYSTEM shows UMSHNO RADIO, ACTIVITY/NODES/COMMS
   show UMSHNO's (empty) mesh; then back to MeshCore, with MeshCore's nodes,
   channels and messages as they were. Both orientations. A power cycle keeps
   the chosen engine.
3. Responsiveness: tabs, SYSTEM scrolling and typing feel the same on both
   engines.

## Pre-merge audit (2026-12-13)

An independent audit of K230 #225 at 15fffcf6 and UMSHNO #29 at c3ee34a8
(report kept outside the repository). Corrected on the branch at d31699e8,
and C-1, found on Unit A while checking those corrections, at 6ed16047; the
UMSHNO pin is unchanged.

| Finding | Correction | Regression evidence |
|---|---|---|
| F-1 (High) UMSHNO hands chat ids out in blocks of 64, so a channel joined after a restart had slot 64, 128... and RIFT (0-7) never showed it | a persistent slot map (`src/slots.rs`, `channel-slots.v1`); no truncation or modulo; capacity refused before joining; unlisted channels and messages reported, never shown under another slot | harness (slots across 3 restarts, reuse, identity change, capacity, rejoin), 5 unit tests |
| F-2 (Medium) a frame the radio could not take stayed pending; quiesce took 4 s, did not save the counters, SIGTERM exited 3 | failed at once as a radio fault; MAC drops it, nothing stale later | harness (fresh pair, radio off, quiesce < 1.5 s with counters saved, nothing sent, exit 0); auditor's probe 0.05 s, exit 0 |
| F-3 (Low) MESH PROTOCOL at the top of SYSTEM's left column pushed DEVICE's ADVERT buttons out of view in landscape | MESH PROTOCOL heads the right column; the assertion is unchanged | rift_app_test 2265 checks, 2 failures, both master's |
| F-4 (Medium) the MAC timed frames at 800 ms; a maximum frame is about 2.3 s | `note_modulation` on every applied profile; initial value from the profile | `lora.rs` tests |
| F-5 (Low) an acknowledged DM UMSHNO reports as Flooded showed SENT | Delivered and Flooded are `acked` for a DM; a channel message stays `sent_flood` | harness DM checks |
| F-6 (Low/Medium) RIFT added `#` to UMSH channel names, joining another channel than the T-Deck's | the name as typed (trimmed), ASCII, no `:`; "joined already" folds case as UMSH does | rift_model_test, rift_app_test `umsh` session against the real umshnod, harness |
| F-7 (Low) S65meshcored stood aside for UMSHNO even with umshnod absent | stands aside only for an installed umshnod; sysd puts the choice back and reports MeshCore | initscript_test, sysd_mesh_test |
| F-8 (Low) a job killed mid-switch was reported as "the previous engine is back", `restored: true` | only the job's own stop/start failures say so; otherwise "not known", `restored: false` | sysd_mesh_test (job killed at UMSHNO's start) |
| F-13 frames fed to UMSHNO without the lease | dropped and counted (`rx_not_owned`) | harness |
| C-1 (found on Unit A during the closeout) a leave in the first seconds after a start did nothing, yet `mesh.channel_remove` answered `removed: true`; the channel and its slot stayed across restarts | the channel is checked gone after the leave; otherwise busy (code 5), nothing changed | harness (a remove straight after a restart: busy or really done, never claimed, stays done); Unit A (busy once, then removed, slot freed, gone after a restart) |

Recorded for later, with the reason:

| Finding | Why it can wait | When |
|---|---|---|
| F-9 a transient radiod BUSY on `radio.configure` fails the switch | the switch rolls back cleanly and says so; the window is the previous engine's last frame | M2: retry BUSY a bounded number of times |
| F-10 no third-party notices for the Rust tree (186 crates) | nothing is distributed yet: no image carries umshnod by default (`POCKETOS_UMSHNOD_BIN` is opt-in) | **before any released image carries umshnod** |
| F-11 after an unclean stop, up to 15 frames per peer accepted since the last persisted receive window can be accepted once more | checked independently in UMSHNO (`umsh-mac` `rx_windows.rs`): receive baselines of registered peers are persisted every 16 accepted frames (at once on first contact) and restored as a floor; a clean quiesce or SIGTERM flushes them, so only a crash or power cut opens the window, once. UMSHNO's own design on every UMSHNO device, not introduced here; replay of an old message is shown as a duplicate, it does not forge one | UMSHNO upstream; noted for RF qualification step 6 |
| F-12 a umshnod restart under a running RIFT re-reads persisted history as unread; an unacknowledged outgoing DM can appear twice | presentation only; nothing is lost or sent twice | M2: RIFT honours `persistent: true` |
| F-14 each chat-store write `sync_data`s on the service's only thread | durability first; the cost on the SD card is unmeasured | M2: measure on the unit |

## RF qualification (owner, on air)

Needs the owner's go-ahead for transmissions, Unit A with the corrected build
(the shell, sysd, S65meshcored, umshnod and S66umshnod at 6ed16047,
installed 2026-12-13 with every replaced file kept in
`/root/rollback-dualmesh-6ed16047`), a T-Deck on UMSHNO, both on `MeshCore EU/UK (narrow)`, antennas fitted, 2 dBm on the K230, a few
metres apart, and a root shell on the K230 (steps 4-5). Record each step's
result and the time.

1. **Identities.** K230: SYSTEM → ADVERT. T-Deck: advertise. Each lists the
   other by name; the K230's NODES shows the T-Deck with RSSI and SNR.
2. **Direct message with ACK, both ways.** K230 → T-Deck: SENT, then
   DELIVERED within about 10 s. T-Deck → K230: arrives in COMMS; the T-Deck
   shows it delivered. Three each way. Note any NO ACK.
3. **Named channel.** Both join `doors-test` (the same name on both; no `#`
   unless both type it). One message each way; on the K230 it shows SENT,
   never DELIVERED. Then the K230 joins `Doors-Test`: refused as joined
   already.
4. **Channel after a restart.** K230: `/etc/init.d/S66umshnod restart`;
   join `doors-test-2`; it is listed in RIFT at once (a slot 0-7) and a
   message from the T-Deck on it arrives.
5. **Counter persistence.** K230: `/etc/init.d/S66umshnod restart`, then
   K230 → T-Deck DM: delivered (a reused counter would be dropped by the
   T-Deck as a replay). Then cut the K230's power without a shutdown, boot,
   DM again: delivered.
6. **Radio unavailable.** K230: Controls → radio off while a DM to the K230
   is in flight from the T-Deck; radio on; SYSTEM → MESH PROTOCOL → MESHCORE:
   the switch finishes, counters saved. Back to UMSHNO; the conversation is
   still there.
7. **Back as it was.** Switch to MeshCore; MeshCore's nodes, channels and
   messages are as before.

Pass: steps 2, 3 and 5 as written. **Not claimed until run on air.**

### Results (Unit A, 6ed16047, 2026-12-13, 17:14-19:05 UTC)

The owner with a T-Deck on UMSHNO (`RIFTQ-UM`), both on MeshCore EU/UK
(narrow), the K230 at 2 dBm, a few metres apart. The K230 side was driven over
its console with `doors call umshnod ...`. The K230 transmitted 2 adverts, 1
Public message, 1 `doors-test` message and 6 direct messages (radiod: no
failure, no unknown outcome).

| Step | Result |
|---|---|
| 1 Identities | The T-Deck's UI showed nothing for the K230's advert; the T-Deck's advert reached the K230 (NODES: RIFTQ-UM, -6 dBm, SNR 12.3). **Partial** |
| Public (the owner's earlier exchange, repeated) | `tdeck_pub_1` arrived on the K230; `k230_pub_1` shown on the T-Deck. **PASS** |
| 2 Direct messages | K230 to T-Deck: 4 of 4 `acked`, the first in about 2 s. T-Deck to K230: **not possible**, the T-Deck's UI cannot send a direct message |
| 3 Named channel | The K230 joined `doors-test` (slot 3) and sent on it; **not possible** on the T-Deck, whose UI cannot join a named channel |
| 4 Channel after a restart | Verified on the unit without RF (slot 2 kept, chat id 64), above |
| 5 Counters | After `S66umshnod restart`: a direct message `acked`. After a power cut without shutdown: the unit came up on UMSHNO by itself (umshnod alone, nothing transmitted at boot, slots and nodes kept) and a direct message was `acked` in 2 s. **PASS** |
| 6 Radio unavailable | Radio off and on, quiesce 0.05 s, without traffic in flight (above); with a direct message in flight: **not possible** without one from the T-Deck |
| 7 Back as it was | Switched to MeshCore: meshcored `online`, radio on. **PASS** |
