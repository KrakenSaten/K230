# ADR-016 amendment 15: a capture started from a phone

Status: **Proposed**, on the product owner's direction of 2026-12-27 to remove
what makes a person be at the unit to start PacketShark.
Date: 2026-12-27
Deciders: product owner (final), AI engineering partner (author)
Depends on: ADR-019 amendment 4 (`remote_start`).

Amends rule 1 and rule 1a, and clarification 6 of amendment 1 ("Remote START
always requires a physical tap on K230"), for a phone that holds
`remote_start` and `capture_control`. For every other phone they stand.

101. `capture.start {iface, limit_s}` starts a capture with nobody at the
     unit. It can ask for what a start request can and no more: an interface
     setup offers, never AIR; 5, 15 or 60 minutes; HEADERS. Never FULL, no
     limit, MIRROR, RECORDER, or a capture that stays when the app is left.
102. The unit says who started it, by the name it gave the phone, and its
     screen stays on while it runs.
103. It takes the place of a **stopped** capture that a phone started, whose
     packets are then gone. It is refused over any capture a person at the unit
     began, running or stopped, and under an open sheet.
104. While a capture runs behind another screen (amendment 11) `capture.status`
     may say so to a phone with `capture_view`: that it does, and its state.
     No figure.

Unchanged: rule 11 (no packet, address, name or file leaves the unit), and
SAVE and DISCARD, which stay on the unit.

| Date | Decision | By |
| --- | --- | --- |
| 2026-12-27 | Direction given | Product owner |
| 2026-12-27 | Proposed, with its implementation | AI engineering partner |
