# ADR-019 amendment 4: Remote start, and Companion over Tailscale

Status: **Proposed.** The product owner gave the direction on 2026-12-27:
remove what makes a person be at the unit to start PacketShark, RIFT or
Vision, and make Companion work while Tailscale is on. The rules below are the
author's reading of that and wait for the owner's acceptance.
Date: 2026-12-27
Deciders: product owner (final), AI engineering partner (author)

Amends ADR-019 rules 5, 6, 24 and 25, its amendment 1 ("Not allowed: opening an
app from the phone"), and ADR-021 ("Companion does not use it"). Goes with
ADR-016 amendment 15 and ADR-006 amendment 2.

## Remote start

43. A seventh scope, `remote_start`, is granted per phone on the unit, at
    pairing or later under Settings > Companion. It is **off** unless switched
    on, and never part of what a new pairing gets. It adds to a scope, and
    replaces none: each method below also needs the scope that shows the app.
44. Five rows are added to the allowlist: `rift.open` (`mesh_read`),
    `capture.open` (`capture_view`), `capture.start` (`capture_control`),
    `vision.open` and `vision.close` (`vision`). Each is served by the app of
    its name. There is still no `shell.*` row, and no way to open another app.
45. They open the app **through the lock**. The lock is no security: one swipe
    opens it (`ui/shell/shell_lock.h`). An alarm on the screen refuses.
46. An app that would lose a person's work is not left: a capture that is not
    kept, or a recording in Recorder.
47. Together at most twenty a minute per phone, counted with Vision's.

53. A phone with `remote_start` and `mesh_read` may switch the mesh engine
    between MeshCore and UMSHNO (`mesh_engine.switch`, through sysd, as RIFT's
    SYSTEM tab does). It is the one exception to rule 25, "no method that
    changes the node": the app reads MeshCore alone, and a unit on UMSHNO
    otherwise needs a person at it. The app asks before it switches. sysd goes
    back to the former engine when the new one does not start. Any phone with
    `mesh_read` may read which engine runs. (Owner, 2026-12-27.)

Without `remote_start` everything is as before: a start request raises a sheet
on the unit, and Vision is opened there.

## Companion over Tailscale

48. While `doors-tailscale` is signed in it keeps the unit's address in
    `/run/doors-tailscale/ip4`. While that file names an address of
    100.64.0.0/10 and a phone is paired, `gatewayd` has a second listener on
    `127.0.0.1:47231`. Tailscale's userspace networking hands inbound
    connections to loopback (VERIFIED on Unit A, ADR-021).
49. It is the same service: TLS 1.3, both keys pinned, scopes, revocation. It
    **admits paired phones only**. Pairing stays on the unit's own network.
50. A paired phone hears the address in `gateway.hello` (`tailnet`) and keeps
    it beside the local one. It tries the local address first.
51. The app reaches a tailnet address only from the phone's own address on a
    VPN network, once the kernel's route leaves from there. Without Tailscale
    on the phone nothing is sent: mobile operators use the same range.
52. ADR-021's start check lets this one loopback listener through.

The Relay (amendment 3) stands for phones and units without a tailnet.

## What this costs

- A lost, unlocked phone with `remote_start` and `vision` can turn the unit's
  camera on from anywhere the tailnet reaches. What stands against it: the
  switch is off by default, the unit wakes and shows the phone's name with
  STOP, a STOP tapped there holds, and the phone is removed on the unit.
- Every device of the tailnet can open a TCP connection to `gatewayd`. It gets
  a TLS handshake that ends without a pinned key. The handshake limit (four a
  second) is shared with the local network.
- A `gatewayd` older than this reads a paired list that holds `remote_start`
  as damaged and stays closed. Switch it off for every phone before going back
  to an older Doors.

## Evidence

- Host: `tests/gatewayd_remote_e2e_test.py`, `tests/remote_start_shell_test.sh`,
  `tests/tailscale_test.sh`, and the Android unit tests.
- Unit A and the owner's Flip8, 2026-12-27 (VERIFIED): pairing with Tailscale
  on, a capture started and Vision opened from the phone over Wi-Fi, the
  tailnet address learned and `gatewayd` listening for it.
- With Tailscale on, Android refused the app's socket bound to the Wi-Fi
  network. The app then uses a socket from the phone's address on that Wi-Fi,
  after the same route check (rule 51).
- The same day, with the phone off the unit's Wi-Fi: a paired session came in
  over the tailnet, and Vision's picture went through it (VERIFIED).
- **Not run on a unit:** the engine switch of rule 53.

## Decision record

| Date | Decision | By |
| --- | --- | --- |
| 2026-12-27 | Direction given, as above | Product owner |
| 2026-12-27 | The engine switch from the phone (rule 53) asked for | Product owner |
| 2026-12-27 | Proposed, with its implementation | AI engineering partner |
