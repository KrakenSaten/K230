# A capture held against an earlier one

PacketShark can keep a capture as a place's **reference** and show later what differs from it
(ADR-016 [amendment 14](../../decisions/decisions\ADR-016-amendment-14-reference.md)). It shows what was observed, never why, and never that
something is a fault.

Status: tested on the build host, and on Unit A on 2026-12-26: two captures of 5 min on eth0, kept, compared, saved,
reopened and compared on the screen ([results](../../hardware/PACKETSHARK_ACCEPTANCE.md)).

## Use

1. Capture for **five minutes or more** while the network works as you want it to, and STOP. A saved capture
   can be opened from CAPTURES instead.
2. **COMPARE…** in the summary, type the place's name, **KEEP AS REFERENCE**. A place has one: another replaces it
   after a question.
3. Later, at the same place: capture, STOP, **COMPARE…**, and the place. Those with this capture's gateway come first,
   marked `SAME GATEWAY`.

Use the same interface and capture filter, and about the same length. References are deleted in CAPTURES.

## What the rows say

| Row | `DIFFERS` when | `CAN'T TELL` when |
| --- | --- | --- |
| DNS answer time | the medians differ by half and by 20 ms or more, and a rank test at 1 % agrees | under 5 answers in one, or unanswered questions could hide it |
| DNS answered, DNS failures | the shares differ in a test at 1 % | under 5 in one, or lost frames could be the difference |
| DHCP servers | a new one answered, or one is gone although a device asked them all | none was seen in one capture, or nobody asked |
| Gateway | another address, or another MAC | not learned in one of them |
| Devices | a MAC is new, or not seen now | the only ones missing are from a capture less than half as long |

DNS and devices are `CAN'T TELL` when one capture was wired and the other Wi-Fi, or the filters differ. A
small but certain difference in DNS time reads `SAME`, and says that there is one.

**Random MAC addresses** (phones, mostly) are counted and never listed: the same phone may return with another.

On the host, 4 x 1000 simulated pairs of captures of the same network were called different in DNS in at most
1.6 %; five times slower answers were found in all of 800.

## What is kept

`reference-<PLACE>.json` in the captures folder, readable by root and the capture identity alone, 64 KiB at most: when
and how long, losses, filter, link; DNS counts and a histogram of answer times; DHCP servers and gateway; at most
128 devices with MAC, IPv4 address and role. No DNS name, host name, packet, port, SSID or flow. It is a list of
devices at a named place, and stays when the capture is deleted.

A capture saved before protocol 19 does not say which gateway the device had: opened again, its gateway row is
`CAN'T TELL` unless a DHCP answer named the router.

Only the confined helper reads or writes one. The shell sees its name, size and date.
