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

**Status (2026-12-13, Dual Mesh M1):** implemented, host-tested and
cross-built for the K230; **the receive-only bench run passed on Unit A**
(below), and the M1 build is installed on Unit A, where sysd's switch went
to UMSHNO and back in 1.6 s each way. The owner's acceptance of RIFT's
MESH PROTOCOL on the unit is open; **nothing has been transmitted**. See "Evidence" and "Owner acceptance".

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
| `mesh.channels`, `mesh.channel` | `channel` is the channel's chat id (stable, never reused); `channel_id` its two-byte UMSH identifier, sent in the clear; `channel_hash` that identifier's first byte; `access` (`named`, `private`, `clear`); `well_known: "public"` for UMSH's own public channel, known by its key. Never the key |
| `mesh.channel_add` | `{"name"}`: a named channel, its key derived from the name by UMSH; or `{"invite"}`: a UMSH channel link. A MeshCore `key` is refused |
| `mesh.channel_remove` | by slot |
| `mesh.messages` | the newest `limit` over every chat, oldest first, **`persistent: true`**: UMSHNO's store keeps messages, and its ids, across restarts. `kind`, `peer_public_key` (whole) or `channel`/`channel_hash`/`channel_id`, `sender_name` on a channel (the name UMSHNO shows; not proved by the frame), `state`, `ack_expected` |
| `mesh.send` | `to`: a **whole** key (a prefix is refused), of a node UMSHNO knows; or `channel`. Text 1-160 bytes, and no more than UMSHNO carries there. `resend` by id. `via` is refused (code 6) |
| `mesh.advert` | one signed advertisement; `zero_hop` is refused (code 6) |
| `mesh.radio`, `mesh.set_radio` | UMSHNO only: the profile in force and the vetted profiles, `allowed` when inside radiod's region; `{"profile": id}` or `{"enabled": bool}`. A profile outside the region is refused (code 3) before radiod is asked |
| `mesh.quiesce`, `mesh.resume` | UMSHNO only: see "Switching" |
| `mesh.path_hash`, `mesh.set_path_hash`, `mesh.path_preview`, `mesh.node_reset_path`, `mesh.app_send`, `mesh.app_inbox`, `mesh.discover`, `mesh.discovered`, `mesh.remote_*` | refused by name, code 6: MeshCore's |

Message states: `received`; outgoing direct `sent` (accepted, on the route
UMSH chose), `acked`, `no_ack`, `failed`; outgoing channel `sent_flood`
(nothing acknowledges a channel message). Events: `mesh.state`, `mesh.node`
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
does the opposite. `/etc/default/umshnod` may set `UMSHNOD_TX_POWER_DBM`,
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
| riscv64 binary (stripped, LTO, opt-level s) | 1,921,608 B; needs glibc 2.33 and libgcc_s, libpthread, libm, libdl, libc |
| Host (x86-64 release), idle 60 s | 6.4 MB RSS, 2 threads, 0.07 % CPU |
| Host, after 50 direct messages received | 6.5 MB RSS; 0.07 s CPU over 26 s |
| `mesh.nodes` / `mesh.messages` (256) | 0.1 ms / 1.4 ms per call on the host |
| State directory | 2.07 MB (the 2 MiB chat store and small files) |
| On the K230 (Unit A, bench run 2026-12-13) | 5.1 MB RSS waiting for the lease, 5.2 MB after 120 s online on the SX1262, 2 threads, 0.11 s CPU over 120 s (0.09 %) |

## Evidence

| Claim | Class | Basis |
|---|---|---|
| Two umshnod processes exchange advert, direct message with ACK and channel message | VERIFIED host | tests/umshnod_harness.py (60 checks) over a stand-in radiod |
| Nothing transmitted unasked; counters kept across kill -9 and stop; lease never taken; quiesce/resume; region refusal; no secret in IPC or logs; file modes | VERIFIED host | same |
| Against the real radiod (mock backend) | VERIFIED host | lease, profile applied, state `online` |
| Runs on the K230 (riscv64, glibc 2.33) | VERIFIED hardware | Unit A (wlan0 88:3b:dc:b7:9e:c7, Doors 0.6.0 build d48b8758), build 47cdd7a4, bench.sh 2026-12-13 |
| Waits while meshcored holds the lease and does not take it | VERIFIED hardware | same: `waiting_for_lease`, lease owner meshcored |
| Takes the free lease and applies UMSH's EU profile to the SX1262 | VERIFIED hardware | same: radiod reported 869.618 MHz, 62.5 kHz, SF8, CR 4/8, sync 0x12, 2 dBm, state `rx`, lease owner umshnod; `online` |
| Receives on the SX1262 | VERIFIED hardware | 12 frames from radiod in 120 s on that channel (the local MeshCore network's; no UMSH node was heard) |
| Transmits nothing on its own | VERIFIED hardware | `tx_submitted` 0 throughout |
| Quiesce on hardware: counters saved, lease handed back, exit 0; MeshCore back | VERIFIED hardware | same: `counters_persisted: true`, `lease_released: true`; meshcored `online` holding the lease again |
| sysd's switch and the init scripts on a unit | VERIFIED hardware | Unit A, M1 kit installed 2026-12-13 (rollback /root/rollback-dualmesh-9c02cc90): `mesh_engine.switch` to UMSHNO done in 1.6 s (meshcored stopped, umshnod `online` holding the lease, `tx_submitted` 0), back to MeshCore in 1.6 s (umshnod quiesced, counters saved, meshcored `online` holding the lease). Driven from the command line |
| RIFT's MESH PROTOCOL on the unit, by touch | UNRESOLVED | the owner's acceptance |
| UMSH frames on the air, to or from another UMSH node | UNRESOLVED | none heard; nothing sent |

## Limitations (M1)

- **No hardware evidence yet**; see "Owner acceptance".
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

## Interoperability with RIFT on T-Deck (UMSHNO engine)

Needs the owner's explicit go-ahead for transmissions, a T-Deck on the
UMSHNO engine, and the same profile on both (`MeshCore EU/UK (narrow)`, the
T-Deck engine's default) at low power (2 dBm on the K230):

1. Both on UMSHNO, same profile; antennas fitted.
2. K230: ADVERT. T-Deck: the K230 appears under its name (Doors-xxxx or the
   name set). T-Deck: advertise; K230: NODES lists the T-Deck by whole key,
   with RSSI and SNR.
3. K230 → T-Deck direct message: delivered (DELIVERED on the K230). T-Deck →
   K230: arrives in COMMS.
4. Both join the named channel `#doors-test`; one message each way.
5. Switch the K230 to MeshCore and back: the T-Deck conversation is still
   there on UMSHNO; MeshCore's is untouched.

**Not claimed until run on air.** Simulation proves the code path only.
