# PacketShark: where it stands

**2026-12-16, master `d7ed628b`.** Written when RECORDER was closed out. It
gathers what the other pages say; where they differ, they are right and this is
old. No new phase has been started.

**Later the same day Unit A ran most of parts A and B** (synthetic traffic, and
the owner's LAN): results and what is left are in
[PACKETSHARK_ACCEPTANCE.md](../../hardware/PACKETSHARK_ACCEPTANCE.md) §10. Where
this page says "not run" or that no figure is the K230's, that section is right.

**2026-12-17: the independent audit's remediation** is on a branch, pull
request #239, not merged: [AUDIT_REMEDIATION.md](AUDIT_REMEDIATION.md). It
corrects H2, H3, H4, M1 to M4, M6 to M18 and M20, defers H1 (the owner's
decision) and M5, M19, and was not run on a unit. PacketShark's suites now run
on GitHub for every pull request that touches it (`.github/workflows/
packetshark.yml`), so §4's second list, point 2, is no longer true once it is
merged.

## 1. In short

- **Everything planned through RECORDER is on master**: the capture, the
  inspector, MARK and its evidence, AIR, the session record, reopening, PORT,
  FLOW, EVIDENCE OUT and RECORDER. Protocol 14, record schema 5.
- **Everything through R5 has run on a unit. PORT, FLOW, EVIDENCE OUT and
  RECORDER have not.** They are tested on the build host only, and no figure
  of theirs is the K230's.
- **All their hardware work waits for the owner**, in one plan:
  [../../hardware/PACKETSHARK_ACCEPTANCE.md](../../hardware/PACKETSHARK_ACCEPTANCE.md).
- The released product is Doors 0.6.0, with PacketShark through R5 (protocol
  10). What came after is in no release.

## 2. Phase by phase

| Phase | On master | Decided by the owner | Build host | On a unit |
| --- | --- | --- | --- | --- |
| M0 to M12.1 | since #141 (0.5.0 and 0.6.0) | ADR-016, DS §59 | tested | Unit A and Unit B (PACKETSHARK.md §9) |
| N1.0 MARK, N1.1 and N1.2 WHEN | #188, #196 (0.6.0) | accepted | tested | MARK on Unit A; WHEN not |
| AIR, R1 to R5 | #198 to #206 (0.6.0) | amendments 4, 5, 6 | tested | Unit B; 2.4 GHz reception at 62 % is not explained |
| PORT | #229 | amendment 7, DS §59.14 | tested | **not run** (H-PORT) |
| FLOW | #231 | DS §59.15 | tested | **not run** |
| MIRROR (a mirror port) | designed, not built | amendment 8 as direction; **not authorized** on hardware | nothing to test | **not run** (H-PROMISC, H-SPAN) |
| EVIDENCE OUT | #233 | amendment 9, DS §59.16, SHOWN as the list itself | tested; tcpdump reads its files | **not run**; Wireshark not tried |
| RECORDER | #234 | amendment 10 with four clarifications, DS §59.17 | tested; an hour of wall clock | **not run** |

## 3. What RECORDER was accepted as

- 8 hours, 1 GB and KEEP THE NEWEST as the first choices; on for one START
  only; HEADERS only. FULL and AIR recordings are outside the scope.
- It goes on when the owner puts the screen out with PacketShark in front, and
  the first thing said when the screen wakes is that it runs. Leaving
  PacketShark ends it. An ordinary capture keeps the screen on.
- A companion cannot start, hold or stop one.
- `ftruncate` only in the helper that opens a recording and in the writer,
  only on the journal and part files of that recording, only shorter.
- Provisional until a unit is measured: **36 MiB** for a recording in all
  (an ordinary capture keeps 32), and the card's **64 MiB** reserve.

## 4. Limits worth knowing

**For anyone who uses it**
1. **The card has to be expanded before a long recording.** The image's root
   is about 600 MB, with 80 to 160 MB free on the units so far. System >
   OVERVIEW > Expand storage does it, once. Before that setup offers the
   smallest storage or none.
2. **An interface sees its own port.** Broadcast, multicast and the unit's own
   traffic; other devices' unicast only behind a mirror port, which is not
   offered.
3. **`LOST 0` is what was counted.** Frames the Ethernet chip, the USB
   adapter, the air or a switch dropped are not seen by anything PacketShark
   can read (R2_VANTAGE_TRUST.md).
4. **There is no background capture.** Home, or opening another app, ends a
   capture and a recording.
5. **What is saved can be read over SSH** by anyone who can log in as root.
6. A recording keeps headers. Payload is not in it and cannot be found later.
7. The busiest flows of a recording are the eight busiest of each minute; a
   quieter one is in the packets that are kept, not in the history.
8. A finding decided late (a SYN nobody answered) is in a recording's history
   and not on the packet in the file; opening the stretch finds it again.
9. A sideways turn during a capture asks first, and ends it if the answer is
   yes.

**For whoever works on it**
1. Not one performance figure of PORT, FLOW, EVIDENCE OUT or RECORDER is the
   K230's. The processor there took 5 to 8 times the host's time for decode and
   store.
2. The one automatic check its pull requests had (`host`, RotorTerror's)
   builds the shell, PacketShark's app in it, and runs another app's tests.
   **PacketShark's own suites run only where somebody runs them**: `make packetshark-test`, `make packetshark-san-test`,
   `tests/packetshark_shell_test.sh` and the shell tests named in each page.
3. Two checks depend on the host's speed: a PACKETS poll under 4 ms at 8,000
   packets a second, and the save that is killed midway.
4. The shell and `pos-capture` have to come from the same build.

## 5. What is kept

| What | Where |
| --- | --- |
| Development images, built and checked, **never flashed** | `packetshark-port-3af45385`, `packetshark-flow-6e539b5a`, `packetshark-evidence-4f5e2858`, `packetshark-recorder-fa96a7eb` on the build machine; each can be built again from its tag `hw/…` |
| Screenshots | the branches `pr-assets/packetshark-port`, `-flow`, `-evidence`, `-recorder` |
| Research | `research/packetshark-neural-lab` |

The RECORDER image is older than RECORDER as it was accepted: it lacks the
power key's refusal and the confined `ftruncate`. The acceptance run needs a
new image of master.

## 6. What comes next

In this order. Each needs the owner's word first.

1. **Wireshark on the host's files** (H-WSK-1). No unit; only Wireshark on a
   PC. It settles the one open question of interoperability.
2. **A development image of master**, built and checked, not flashed. Then the
   plan has something to run.
3. **Parts B and C of the plan**: ordinary use, a night's recording, and
   recordings interrupted on purpose. One unit, a spare card, the keyboard
   base, the owner's network. It settles RECORDER, FLOW and EVIDENCE OUT, the
   36 MiB and the 64 MiB.
4. **Part D**: the managed switch and the isolated link. It settles PORT and
   where loss starts.
5. **A release with PORT to RECORDER in it**, once 3 and 4 have passed.
6. Then one of these, the owner's choice, none started:
   - **MIRROR**: needs part E and an approval of its own;
   - **AIR W2**, Wi-Fi's health: needs H-AIR-1 to H-AIR-3 first;
   - **CHECK and INSIGHT**: small tests the system makes itself, and verdicts
     from WHEN; needs an ADR and evidence from the field.

A small one that can come whenever: run `packetshark-test` on GitHub for pull
requests that touch PacketShark (4, second list, 2).
