# PacketShark visual refresh: a proposal for the wide shape

Status: **partly built.** The owner chose section 1 (the top row's targets)
and LIVE in the wide shape for 0.7.0 on 2026-12-25. Both are built and
described in DS §59.18, proposed there until the owner has tried them on a
unit; where they differ from the pictures, §59.18 is what is built. The other
screens, and LIVE tall, are mockups only and come after 0.7.0. The pictures
are HTML mockups rendered at the panel's size (1232x568 wide, 568x1232 tall)
with staged figures and documentation addresses; no device data. The typeface
in the pictures stands in for the shell's own.

The proposal has three aims:

1. take information off the screens that does not help at a glance;
2. add motion and marks that show the capture's own data, and nothing else;
3. make the controls along the display's edges easier to hit.

The wide shape comes first, as the owner asked (2026-12-20). LIVE is also
drawn tall, to show the same ideas there.

## 1. Touch targets along the edges

![The wide top row today and as proposed: the dead corners, the 4 px reach, and the proposed row whose targets run to the glass](touch-targets-landscape.png)

The panel is 568x1232 px on 65x145 mm (docs/hardware/T-DISPLAY-K230.md), so
8.7 px a millimetre.

| | Today | Proposed |
| --- | --- | --- |
| Top row height | 72 px (8.2 mm), `PSK_TOP_H` | 92 px drawn (10.5 mm) |
| Reach below the row | 4 px, `PSK_TOP_SIDE` | 12 px, where every page already has padding |
| Narrowest tab | 64 px (7.3 mm), `POCKETUI_TOUCH_MIN` | 84 px; the row has room for 92 px once FILTER leaves it |
| Top corners | outside every target (the row is inset by the corner) | BACK owns the left corner and the last button the right one, to the glass; the slabs are still drawn clear of the rounding |
| Targets in the row on LIVE | nine (back, five tabs, MARK, FILTER, HOLD, STOP) | eight: FILTER moves to PACKETS, where it takes MARK's place |
| Feedback | on release | on press, and it shows below the row, past the finger |

The row's labels are 20 px bold (the owner's change to the first mockup).
Sheets put their buttons along the bottom edge, 112 px high to the glass,
the safe choice filled.

How it could be built: `psk_back_reach_place()` already gives the wide back
slab a target larger than its drawing. The same pattern, made general in
pocketui, would serve every control that lies along an edge. A child's
`lv_obj_set_ext_click_area()` alone is not enough where the parent does not
cover the point.

## 2. The screens

| Screen | Taken off or moved | Data shown by form |
| --- | --- | --- |
| LIVE | The PROTOCOLS panel (eight rows, two figures each) becomes one strip and the four largest classes. SESSION becomes one line under the rate. Signals with no count are not drawn (`3 SIGNALS QUIET`). `TAP TO LIST`, `THROUGHPUT`, `-60 S / NOW` and the sentence about leaving go. | The newest column glows with the rate. A diamond over a second: a finding fell in it. A hatched column: frames were lost or the capture was on HOLD. A row flashes once when its count rises. |
| PACKETS and INSPECT | The column heads and the gap column; the hex bytes are a tap away. | A new row flashes in. The rail runs to the right edge of the glass. |
| FLOWS | Four conversations and `ALL`. | Dots move along each line: the line's width is its share of bytes, the dots' speed its rate. |
| NETWORK | The paragraph on what it rests on becomes one line that opens it. DIAGNOSIS joins FINDINGS. The second BACK goes. | Devices as bars by their share of bytes sent. |
| PORT | One port id and four tiles. | Each tile says ADVERTISED, SEEN or INFERRED, in a colour. |
| A mark's evidence | Only the counts that changed; `ALL COUNTS` for the rest. | Before and after as mirrored bars around the mark. |
| Setup | The privacy paragraph and the `NO CAPTURE YET` box. | START CAPTURE fills the right corner. Options are 64 px buttons, not sub-menus. |
| Stopped | DURATION (it is in the row) and RECORD (it belongs to SAVE's sheet). | The whole capture as a dimmed graph with its marks. |
| CAPTURES | OPEN and DELETE on each row: the row opens the file's sheet, as EVIDENCE OUT already has it. | A bar a file for its size. |

The trust wording is not touched: `NO LOSS COUNTED`, the limits, and what a
window could not see stay one tap away, as today (R3, ADR-016).

![LIVE, wide](live-landscape.png)
![PACKETS and INSPECT, wide](packets-inspect-landscape.png)
![FLOWS, wide](flows-landscape.png)
![NETWORK, wide](network-landscape.png)
![PORT, wide](port-landscape.png)
![A mark's evidence, wide](mark-evidence-landscape.png)
![Setup, wide](setup-landscape.png)
![Stopped, wide](stopped-landscape.png)
![CAPTURES, wide](captures-landscape.png)
![A confirmation sheet, wide](confirm-sheet-landscape.png)
![LIVE, tall](live-portrait.png)

## 3. Open questions

- **Cost.** PacketShark draws no animation today. Each effect repaints a
  small area, but none has been measured on the C908. A following list's
  full repaint is already 28 ms on Unit B (docs/apps/PACKETSHARK.md §9.4).
- **FLOWS' moving dots** need a rate for each drawn conversation. Whether
  the map has it today was not checked. ASSUMED.
- **The stopped graph** suggests dragging through the whole capture. That
  does not exist; the graph holds the last 60 seconds.
- **The 12 px reach below the top row** (answered: the pages' padding grew
  with it, DS §59.18) must lie over no control a page
  shows at its top; LIVE's least top padding in the wide shape is 8 px
  today, so the pages' padding would have to grow with it.
- **The tall shape** is drawn for LIVE only.
- Every wording here is a draft for the owner; DS §59 and ADR-016 decide.
