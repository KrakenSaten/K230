# ADR-006 amendment 2: Vision opened from a phone

Status: **Proposed**, on the product owner's direction of 2026-12-27 to remove
what makes a person be at the unit to start Vision.
Date: 2026-12-27
Deciders: product owner (final), AI engineering partner (author)
Depends on: ADR-019 amendment 4 (`remote_start`).

Amendment 1 did not allow "opening Vision or the camera from a phone". A phone
that holds `remote_start` and `vision` now may:

1. `vision.open` opens Vision on the unit, through the lock too, and with it
   the camera. The helper stays the camera's only owner, and the screen has to
   be there: nothing captures behind another app or a dark panel.
2. A STOP tapped on the unit still holds. Opening Vision from a phone does not
   undo it; a person there does.
3. `vision.close` closes a Vision a phone opened and nobody has touched since.
   One opened, or used, at the unit is closed there.
4. Such a Vision closes by itself when no phone has asked anything of it for
   60 seconds, so that the camera does not run on for nobody.

Unchanged: the mark with the phone's name, one viewer, no picture of FACE,
RECOGNIZE or READ, nothing stored.

| Date | Decision | By |
| --- | --- | --- |
| 2026-12-27 | Direction given | Product owner |
| 2026-12-27 | Proposed, with its implementation | AI engineering partner |
