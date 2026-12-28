# Architecture Decision Records

One file per decision, numbered, never rewritten once Accepted. A change of
mind gets a new ADR that supersedes the old one.

Status values: Proposed, Accepted, Superseded by ADR-nnn, Rejected.

Template:

```markdown
# ADR-nnn: Title
Status / Date / Deciders
## Context        (problem and constraints)
## Options        (meaningful alternatives with trade-offs)
## Decision       (what and why)
## Consequences   (needed now / useful soon / future; risks; migration cost)
## Evidence       (what this rests on, with VERIFIED / DOCUMENTED / ASSUMED)
```

Accepted ADRs are binding. Proposed ADRs are drafts awaiting the product
owner's decision.

## Index

The status is each ADR's own status line, shortened; the ADR file is
authoritative.

| ADR | Decision | Status (from the file) |
|---|---|---|
| [001](ADR-001-pocketos-base.md) | Base platform | Accepted, 2026-09-04 |
| [002](ADR-002-app-model.md) | Application and service model | Accepted, 2026-09-04 |
| [003](ADR-003-wifi-credentials.md) | Storing Wi-Fi credentials | Accepted for this milestone, 2026-09-13 |
| [004](ADR-004-audio-ownership.md) | Who owns the audio hardware | Accepted for this milestone, 2026-09-13 |
| [005](ADR-005-product-name-doors.md) | Product name Doors | Accepted for Phases 1, 2 and 3 |
| [006](ADR-006-camera-ownership.md) | Who owns the camera | Accepted, 2026-09-25 |
| [007](ADR-007-zabbix-viewer.md) | A Zabbix monitoring viewer | Accepted, 2026-09-26 (decisions 1-3) |
| [008](ADR-008-fleet-multiplayer.md) | Two-player Fleet over the mesh | Accepted, 2026-11-20 |
| [009](ADR-009-browser-engine.md) | A browser without a browser engine | Accepted, 2026-09-27; Amendment 2 (ATLAS map packs) accepted 2026-12-06; Amendment 3 (Browser 2.0: DuckDuckGo search, private tabs, WebP, the engine looked at again) accepted 2026-12-08, hardware acceptance pending |
| [010](ADR-010-recorder-audio.md) | Audio hardware for the Recorder | Accepted, 2026-09-27 |
| [011](ADR-011-kernel-patches.md) | Doors-owned kernel patches | Accepted, 2026-09-27 |
| [012](ADR-012-video-playback.md) | Video decoder and sound card for Video | Proposed |
| [013](ADR-013-licence-apache-2.md) | Licence: Apache-2.0 | Accepted, 2026-10-01 |
| [014](ADR-014-foreground-audio-effects.md) | Foreground mixed audio effects | Accepted scope by owner instruction, 2026-10-22 |
| [015](ADR-015-offline-library.md) | An offline library from Kiwix archives | Proposed |
| [016](ADR-016-packet-capture.md) | Packet capture: ownership, privilege and privacy | Accepted, 2026-11-16, subject to its documented security constraints |
| [017](ADR-017-peer-datagrams.md) | IP peer datagrams (`peerd`) and their security | Accepted, 2026-11-20 (design; implementation not validated) |
| [018](ADR-018-fleet-link-profile-and-saves.md) | Fleet link profiles and a match save per transport | Accepted, 2026-11-20 |
| [016-A1](ADR-016-amendment-1-companion.md) | PacketShark and a paired companion (amends rules 1 and 11 of ADR-016) | Proposed |
| [016-A4](ADR-016-amendment-4-air.md) | PacketShark AIR: passive Wi-Fi monitoring on a USB adapter (adds rules 22 to 30: pseudonyms, minimisation, the tuner) | Accepted, 2026-12-01 (proposed 2026-11-30; implemented by PR #198, Unit B gate G1 to G14 run, G9 partial) |
| [016-A5](ADR-016-amendment-5-session-record.md) | PacketShark R1: the session record SAVE writes beside a capture (adds rules 31 to 35: only by SAVE, no packet text, no network name under HEADERS, bounded, written whole) | Accepted, 2026-12-01, with the owner's answers (FULL records name networks; no host names; no checksum yet). Implemented by PR #199, host-tested only |
| [016-A6](ADR-016-amendment-6-reopen.md) | PacketShark R5: reopening a saved capture, read-only and offline (replaces rule 10's "never opened"; adds rules 36 to 41: the helper alone, by name, through the folder; nothing beyond what was retained; FULL said; the record checked before it is believed; local only) | Accepted, 2026-12-02, by the owner as written. Implemented by PR #206, host-tested only |
| [016-A7](ADR-016-amendment-7-port.md) | PacketShark PORT: the switch's own protocols (adds rules 42 to 45: six link-layer memberships of the capture socket on wired Ethernet, before the drop; HEADERS keeps LLDP, CDP and BPDUs whole and EAPOL headers only; neighbour names in the record only for infrastructure or FULL; absence is not a fault) | Accepted, 2026-12-15, by the owner as written. Implemented by PR #229 (stacked on #228), host-tested only; gate H-PORT not run |
| [016-A8](ADR-016-amendment-8-span.md) | PacketShark MIRROR: the mirror-port mode (amends rule 3: promiscuous mode only as MIRROR, wired Ethernet, after H-PROMISC; rule 8: a larger MIRROR store set from H-ETH-1; adds rules 46 to 52: modes kept apart, no MIRROR from elsewhere, the flag checked after every end, what a mirror shows said as that, PORT identity not certain, counting continues, companions unchanged) | **Accepted as the architectural direction** 2026-12-15 (MIRROR memory budget provisional; activation on hardware not authorized). Designed only: not implemented, not hardware-validated, not available; gates not run |
| [016-A9](ADR-016-amendment-9-export.md) | PacketShark EVIDENCE OUT: exports beside SAVE and pcapng (adds rules 53 to 57: by a person's tap from a stopped or reopened capture, with SAVE's durability; pcapng by default; PacketShark's own words only in comments; every export says what it leaves out and is never wider than it says; reports keep ADVERTISED, SEEN and INFERRED) | Accepted, 2026-12-16. Implemented by PR #233, host-tested only |
| [016-A10](ADR-016-amendment-10-recorder.md) | PacketShark RECORDER: recording sessions that write to the card while they run (changes rules 6, 8, 9, 10, 14 and 19 for a recording only; adds rules 58 to 71: its own choice each time, HEADERS only, always bounded in time and storage, its own folder and nothing else, WHEN FULL chosen before START, nothing lost unsaid, foreground to the end and the screen dark only by the owner's hand, a confined writer process, recovery that cuts only torn ends; 36 MiB in all, provisional) | Accepted, 2026-12-16, with the owner's clarifications. Implemented by PR #234, host-tested only |
| [016-A11](ADR-016-amendment-11-background.md) | PacketShark: a capture that goes on when the app is left (changes rules 5, 13, 14, 19 and 64 for a capture it is chosen for; adds rules 72 to 84: chosen each time, HEADERS or FULL, marked over every app, the screen may go dark, STOP from the shell, ends with the shell) | Accepted, 2026-12-25; hardware checks H-BG-1 to H-BG-4 not run |
| [019](ADR-019-companion-gateway.md) | An authenticated Companion Gateway (`gatewayd`) | Accepted, 2026-11-21 (`services/gatewayd`, M2 to M4.2; in the image since 0.6.0 under amendment 2, off by default) |
| [019-A2](ADR-019-amendment-2-product-integration.md) | Companion in the image, its Settings switch (sysd `companion.*`), the device password and SSH hardening | Accepted, 2026-11-25 (implemented by PR #190; hardware gate PASS on Units B and A, 2026-11-27) |
| [020](ADR-020-umshno-engine.md) | UMSHNO as a second mesh engine for RIFT (`umshnod`), switched by sysd without a reboot | Proposed, 2026-12-13 (Dual Mesh M1 implemented, host-tested; not on a unit) |
| [019-A3](ADR-019-amendment-3-relay.md) | An optional self-hosted DOORS Relay: outbound TCP 443, local-first, end-to-end gateway TLS (amends rules 2, 3, 5 and 13) | Accepted, 2026-11-27 (phase 1 relay server in `relay/`, PR #194; the unit and app phases not started) |
| [019-A4](ADR-019-amendment-4-remote-start.md) | Remote start: a phone opens RIFT, PacketShark and Vision with nobody at the unit; Companion over Tailscale | Accepted, 2026-12-27 |
| [016-A15](ADR-016-amendment-15-remote-start.md) | A capture started from a phone with Remote start | Accepted, 2026-12-27 |
| [016-A16](ADR-016-amendment-16-server-names.md) | PacketShark: the server name a TLS connection asks for (amends rule 7; adds rules 105 to 110: chosen each time, the name and nothing else, on the screen only) | Accepted, 2026-12-28; host-tested only |
| [016-A17](ADR-016-amendment-17-air-health.md) | PacketShark: AIR W2, what the air says about itself (amends rules 26 and 29; adds rules 111 to 118: only what was heard, how well it was heard, facts and not verdicts, no station singled out) | Accepted, 2026-12-28 (W2.1 and W2.2; W2.3 after its test) |
| [006-A2](ADR-006-amendment-2-remote-open.md) | Vision opened from a phone with Remote start | Accepted, 2026-12-27 |
| [021](ADR-021-tailscale-developer-access.md) | Tailscale as an optional, separately installed package for developer SSH (userspace networking, off by default) | Accepted, 2026-12-27 |
