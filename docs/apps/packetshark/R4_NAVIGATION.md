# PacketShark R4: findings and navigation

R4 makes PacketShark read as one instrument rather than a set of separate diagnostic screens. It changes three things:

- **Tabs:** LIVE, NETWORK and PACKETS.
- **Findings:** every finding sits in one list, and each finding states its evidence, its limits and its uncertainty.
- **Back:** it returns where you came from, as you left it.

What R4 does not change:

- **No new detector.** Every finding shown already existed.
- **No change to the helper, the line protocol (9), SAVE or the session record.**
- **No change to the privacy rules of ADR-016.**

Host-tested only. No unit was touched.

## 1. What was wrong (baseline, master `12d907b2`)

| Problem | Where |
| --- | --- |
| **Findings were scattered over five places.** None of them was complete or said what its finding rested on. | <ul><li>LIVE's SIGNALS (six counts, M7)</li><li>LIVE's DNS and TCP lines (M11.1)</li><li>the network overview's FINDINGS (events and diagnosis warnings, not the per-packet counts)</li><li>the summary's FINDINGS line (text only)</li><li>the diagnosis sheets</li></ul> |
| **The network overview was hidden.** It was a "second face" of LIVE, reached only from one line on LIVE. Its BACK button and the LIVE tab both led back to LIVE, so the overview had no place of its own. For AIR the same page was NEARBY. | `net_view`, `psk_net_show` |
| **INSPECT was a tab of its own in the tall shape**, disabled until a packet had been opened. The wide shape had no INSPECT tab. | `PSK_TAB_INSPECT` |
| **Back lost its context.** Following a finding replaced the person's list filter. Back from its packets went to LIVE, or to the overview with its sheet closed and its scroll reset to the top (`psk_net_show` scrolled to 0). Nothing remembered where the way to the packets was taken from. | `psk_diag_go`, `psk_show_signal`, the back handler |
| **A device's row only listed its packets.** What the capture had observed of that device (the findings naming it) was a search away. | `on_host` |
| **The summary after STOP was read-only.** Its SEEN, FINDINGS and MARKS lines led nowhere. | R1.1 |

## 2. Navigation (decision; accepted by the owner 2026-12-02)

**Three tabs: LIVE, NETWORK and PACKETS, in that order on the screen.**

- **LIVE:**
  - what the capture is doing: state, TRAFFIC, PROTOCOLS, SESSION;
  - SIGNALS and the DNS and TCP lines, kept as live monitors;
  - MARK, and a mark's evidence, which stays a face of LIVE because it is a moment of the capture;
  - after STOP, the session summary.
- **NETWORK:** what the capture learnt of the network.
  - The figures, then **every finding in one list**, then the DHCP, ARP, DNS and TCP diagnosis, then the devices.
  - For AIR, the same tab is NEARBY: access points, stations by pseudonym, channels, and no finding (amendment 4, rule 29).
  - LIVE's NETWORK (or NEARBY) line leads to it.
  - Without a capture, it says where its contents come from.
- **PACKETS:**
  - **Tall shape:** the list, and INSPECT as its second page, with PACKETS' tab lit for both. Back from INSPECT returns to the list, where it was.
  - **Wide shape:** the list with the inspector beside it, as before.
  - INSPECT keeps its tab object for the test seams, never shown.
  - The last inspected packet is the list's outlined row, a tap (or Enter) away.

**Other choices considered:**

- **A fourth tab (FINDINGS).** Rejected: findings are statements about the network, and they belong beside the devices and diagnosis they name.
- **Keeping the overview as a face of LIVE.** Rejected: it is the problem above.

**Keys:**

- `1`, `2` and `3` follow the tabs' order on the screen (LIVE, NETWORK, PACKETS); `2` was PACKETS and `3` was INSPECT before R4.
- Tab steps LIVE → NETWORK → PACKETS → (INSPECT, tall, once a packet has been opened) → LIVE.
- Enter on PACKETS opens the selected packet.

**The wide top row:**

- **The change.** It holds the back slab, three tabs, the state and the buttons. The tabs are as wide as their words (at least `POCKETUI_TOUCH_MIN`, 8 px padding), so the state's line keeps the room the owner's 2026-11-25 decision gave it once a capture has stopped.
- **Checked on the simulator,** both landscape panels, every text size: it is not cut.
- **Not checked on Unit A.**

## 3. The findings overview (design)

`psk_findings_all()` (`apps/packetshark/psk_net.c`, pure C, `tests/psk_net_test.c`) builds one list from what the app already holds:

| Source | Entries | A tap opens |
| --- | --- | --- |
| The helper's DHCP and ARP events (M12.1) | warnings first, notes last | the event's sheet: what was observed, what it may mean, the packet that showed it (OPEN), the packets around it (LIST) |
| The DNS and TCP diagnosis (M11.1) | its lines that are worth a look | that diagnosis's sheet |
| The per-packet findings (M7, LIVE's SIGNALS) | one per kind with a count | the list of those packets |

Each entry keeps five things apart. On the row they are three lines:

| Part | Example | Rule |
| --- | --- | --- |
| Observation and severity | `! CHECK · TWO MACS CLAIM ONE ADDRESS`, `NOTE · 7 RESETS` | severity in words (`! CHECK`, `NOTE`) and the `status_warn` tone, never colour alone (DS §59.2) |
| Evidence | `192.0.2.77 · PACKET #812 · 3 TIMES · LAST AT 00:42`; `7 PACKETS, LISTED IN PACKETS` | <ul><li>**The packet is in the buffer:** its number.</li><li>**It has left the buffer:** `ITS PACKET HAS LEFT THE BUFFER`, never a number.</li><li>**A count:** says that `OLDER ONES MAY HAVE LEFT THE BUFFER` once the buffer has turned.</li></ul> |
| Limits | `FROM ONE INTERFACE · 12 FRAMES LOST · SOME FRAMES PASSED UNJUDGED`; `DNS OVER UDP, FROM ONE INTERFACE`; `PER PACKET, FROM ONE INTERFACE` | what the capture could not see; frames lost and frames only counted or held are a limit of every entry |
| Uncertainty | `WORTH A LOOK, NOT PROOF OF A FAULT`; `A RESET CAN BE AN ORDINARY CLOSE`; `AN ANSWER BY ANOTHER PATH IS NOT SEEN HERE` | what else the same observation can be |

**Empty, incomplete and AIR:**

- **Under the list,** `psk_findings_state()` says the following, as it applies:
  - "Reading what the capture has seen."
  - "Nothing to report from what this interface could see." It adds that a finding listed is worth a look, not proof of a fault.
  - Which analyses did not run.
  - That frames counted only or held were not judged.
  - For AIR, that what is listed are facts about access points, none judged (ADR-016 amendment 17; AIR drew no findings before it).
- **The page shows at most eight rows,** then `AND n MORE`.
- **Nothing is invented.** A finding has no evidence the helper did not name. An expired packet is never offered as one.
- **LIVE's SIGNALS and diagnosis lines stay** as live monitors. The summary's FINDINGS line leads to the list.

**A device's observations.**

- **The sheet.** A device on NETWORK opens a sheet (`PSK_DIAG_DEVICE`, `psk_net_device_lines()`):
  - its two lines;
  - every event naming its MAC or IPv4 address, each opening the packet that showed it while the buffer holds it;
  - `ITS PACKETS` when its address is known.
- **When nothing names it,** the sheet says so, adding that only what passed this interface was seen.
- **When it has left the device table,** the sheet says so.

## 4. The way back (decision)

**What it remembers.** A way to packets is a finding, a diagnosis line, a device's line, an AIR row or a SIGNALS cell. Taking one records where it was taken from (`struct psk_origin`):

- the tab;
- the diagnosis sheet open then, with its event or device;
- the page's and the sheet's scroll;
- the list as the person had it: classes, host, port, pinned, findings, diagnosis, sort, follow, the row held at the top, and the outlined row.

**How Back uses it:**

- **From PACKETS,** or from INSPECT when the way opened the packet itself, Back restores all of it.
- **From a packet opened in that list,** Back goes to the list first.

**What it does not do.** One level, never a stack:

- A tab tapped by the person forgets it, and so does a new capture.
- Another way replaces it.
- It never moves the person anywhere they did not go.
- A mark's evidence keeps its own way back (LIVE shows it again), unchanged.

**Why it matters.** The list's filter is the person's own. A finding that filters it for its own packets gives it back on the way back, which ends the "unexpected reset of filters".

## 5. The summary's lines (R1.1)

**Which lines lead on.** After STOP, a summary line that leads somewhere takes a tap and shows a chevron:

| Line | Leads to |
| --- | --- |
| SEEN | NETWORK |
| FINDINGS | NETWORK, scrolled to its findings |
| MARKS | the newest mark's evidence, when a mark is held |
| RECORD | the saved captures, once written |

DURATION, COVERAGE and LIMITS lead nowhere.

**Touch size.** Each line is padded to at least 40 px, with 3 px of extra tap area (the lines are 6 px apart).

## 6. Saved captures: reopening them is a separate milestone

**What exists.** The helper can already replay a pcap (`--source file:`, the replay path the tests use). The app could spawn it on a saved file.

**Why not in R4.** It does not fit safely here:

- **ADR-016 rule 10 and PACKETSHARK.md §4.** The app lists and deletes saved captures and **never opens them**. Opening a FULL capture or a FULL AIR capture (named networks) is a new privacy decision for an amendment.
- **Confinement.** The helper would read a file in the captures folder as the capture identity, through the folder's descriptor, under a seccomp profile that today reads no file but its log. That path has not been designed or reviewed.
- **Missing context.** A replay has no losses, marks or direction of its own (§10). Its findings would differ from the live capture's without the session record (R1) beside them. Reading that record back is a new consumer of schema version 2.

**Proposal: milestone R5, "Reopen".**

1. An ADR-016 amendment for opening saved captures: which files, what is shown of FULL ones, and what the record adds.
2. The helper reading through the folder's descriptor, confined.
3. The record read back for losses, marks and limits.
4. A RECORD line in the summary that names the capture as reopened.

## 7. Performance and memory

| Change | Cost |
| --- | --- |
| **New objects** | 8 findings rows (was 6), each with a third label: +2 rows, +10 labels. Seven summary rows gain a chevron and a handler. No new timer. |
| **Repaint frequency** | No change. NETWORK paints only while it shows, as the overview did. Its lists are asked for once a second while it shows, by the same `net_poll` rule. |
| **List build** | `psk_findings_all()` writes at most 8 entries (about 360 bytes each) into the app's own array, and scans the model's at most 32 events, at most 2 × `PSK_DIAG_LINES` diagnosis lines and 6 counters, once per paint. Nothing is allocated. |
| **Way back** | `struct psk_origin` is about 120 bytes in `struct psk_app`, written only when a way is taken. |
| **Measured, host simulator** | The overview's worst poll at 2,000 pps stays under the 4 ms bound checked by `packetshark_app_test` (§9.22). |

**Not measured on a unit.** The K230 costs are not measured; the overview's own cost was measured on Unit B in M12.1 (§9.9).

## 8. Tests

| Suite | R4 checks |
| --- | --- |
| `tests/psk_net_test.c` (`test_overview`) | <ul><li>the list's order;</li><li>every entry's four parts;</li><li>severity words;</li><li>event, diagnosis and per-packet entries;</li><li>evidence gone;</li><li>losses and unjudged frames as limits;</li><li>empty, not analysed and incomplete lists;</li><li>AIR;</li><li>cut to the rows asked for;</li><li>a device's observations: named, the packet gone, none, no longer listed, cut.</li></ul> |
| `tests/packetshark_app_test.c` (`r4`, portrait and landscape) | <ul><li>NETWORK before a capture;</li><li>every finding row's three lines;</li><li>a per-packet finding to its packets, a packet, Back to the list, Back to NETWORK at its scroll with the person's TCP filter back;</li><li>a tab tapped forgets the way back;</li><li>the summary's lines and their targets: FINDINGS to NETWORK at its findings, MARKS to the evidence, RECORD only once written;</li><li>NEW CAPTURE forgets the way back.</li></ul> |
| `tests/packetshark_app_test.c` (existing, updated) | <ul><li>M12.1: NETWORK as a tab with its tab lit.</li><li>A finding's packet: Back to its sheet, then Back to NETWORK as it was left. Its list: a packet, Back to the list, Back to the sheet with the filter back.</li><li>A device: its sheet, its packets, Back to the sheet.</li><li>AIR: Nearby on NETWORK, its findings saying AIR draws none, a station's packets and Back to Nearby.</li><li>The keys in the tabs' order.</li><li>The tall and wide shapes with three tabs.</li><li>The mockup's tab boxes.</li><li>Every text size on NETWORK, PACKETS, INSPECT and the evidence, both panels.</li></ul> |

**Results, 2026-12-02 (build host, WSL Ubuntu 22.04, GCC 11.4):**

| Run | Result |
| --- | --- |
| `make packetshark-test` | 1,589 checks, 0 failed (`psk_net_test` 93) |
| `make packetshark-san-test` (ASan, UBSan) | passes, no report |
| `packetshark_app_test` (portrait and landscape) | 819 checks, 0 failed, 60 of them R4's |
| K230 cross-build (rm69a10 SDK sysroot) | `pos-capture` and the shell build |

## 9. What needs the hardware

**Done 2026-12-02:** the owner's finger test on Unit B passed (items 1, 2 and 4; PACKETSHARK.md §9.23). Item 3, the cost on the C908, was not measured.

On Unit A or Unit B, with the owner's fingers, both shapes, text size Large:

1. **The three tabs' targets,** above all the wide shape's narrower ones. Two things to watch:
   - the top row with MARK and the count after STOP, where the state's line must stay whole;
   - the back slab's reach (H6).
2. **A finding → its packets → INSPECT → Back → Back,** landing on NETWORK where it was. The summary's lines as targets.
3. **The cost on the C908:** NETWORK at 2,000 pps synthetic and on a real interface, against M12.1's figures (§9.9).
4. **AIR:** NEARBY on the NETWORK tab and a station's packets and back.
