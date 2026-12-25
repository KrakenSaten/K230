# ADR-016 amendment 13: a capture sent live to Wireshark over SSH

Status: **Accepted** by the product owner on 2026-12-25, FULL included. It changes
**rule 11** (no packet leaves the unit) and **rule 1a** (what a request may ask for),
for one way out only: an SSH session a person already has with the unit.

## Why

A fault is often read on a PC. Today that takes STOP, SAVE and a file copy. Someone who
can sign in over SSH can already read every saved capture (rule 16), so sending
the same bytes while they are captured shows them nothing new. It saves the round trip.

```
ssh root@unit doors capture live --iface eth0 | wireshark -k -i -
```

## What was found

| Finding | Evidence |
| --- | --- |
| The system call filter already allows it: `write` to anything but the capture socket. **No call is added** | `capture_priv.c` `build_filter()` |
| A named pipe opened non-blocking never holds the writer: with a reader that stops it gives EAGAIN after its buffer, with one that is gone EPIPE, and it does not open without a reader | Tested on the build host |
| **`NOT MY SSH` does not cover IPv6** when the unit has an IPv4 address: it leaves out `tcp port 22 and host <IPv4>`. A live capture over SSH on IPv6 would capture itself, and grow | `ppc_cfilter_expr()`, `self_ipv4()` |
| The gateway forwards only the methods in its own table, so a new method is not reachable for a companion | `gw_policy.c` |
| Root signs in over SSH with a key only | ADR-019 amendment 2, `apply_to_sdk.sh` |
| Windows PowerShell 5.1 changes binary data in a pipe between two programs | DOCUMENTED; to be tested with the guide |

## Options

| | Way | Judged |
| --- | --- | --- |
| A | **The helper writes to a named pipe that `doors capture live` made and reads (proposed)** | The bytes never pass the shell. No new privilege, port or service |
| B | The shell passes the packets on | Puts hostile bytes in `doors-shell`: against rule 18 |
| C | The command starts a `pos-capture` of its own | A capture with no screen, mark or tap: against rules 1 and 13 |
| D | Wireshark's `sshdump` with `tcpdump` on the unit | As C, and with no HEADERS |

## How it goes

1. `doors capture live` makes a pipe in the runtime folder, 0600, with a random name, and
   asks the shell with the new method `capture.request_live`.
2. PacketShark opens with a sheet: who asks (the PC's address), interface, time limit, HEADERS
   or FULL, and `Every packet is sent to that computer while it runs`. START takes
   a tap on the unit. 60 s without one is a refusal.
3. The helper opens the pipe **before** it drops its privileges, and checks that it is a pipe
   of root's with mode 0600 and no link. The command then removes its name.
4. The helper stores packets as always, and writes each as pcapng to the pipe through a queue.
5. The command copies the pipe to standard output. All other text goes to standard error.

## The changed and added rules

- **Rule 11, amended.** Packets may leave the unit in one way: through a pipe to
  a command run in an SSH session, for a capture whose START on the unit said so. The app
  and the helper still have no network code. Nothing is sent to a companion.
- **92. Every live capture is a tap on the unit.** Rule 1a's sheet, settling time, 60 s
  and refusals apply. A capture that is running is never joined: a live one is a START of its own.
- **93. HEADERS unless FULL is asked for and tapped (the owner's choice).** `--full`
  may ask for it. The sheet then names passwords in clear text.
- **94. It never captures itself.** The command reads its own connection from
  `SSH_CONNECTION`, and the helper leaves out exactly that: both addresses and both ports, IPv4
  or IPv6, each checked as an address before it is used. Other SSH traffic is seen.
  Without a readable connection all of port 22 is left out, and that is said.
  `NOT MY SSH` is corrected for IPv6 at the same time.
- **95. A slow receiver costs its own packets only.** The queue is 4 MiB, fixed. When it is full,
  packets are left out of the stream, not of the capture. The first packet after a
  gap carries a comment with how many. LIVE shows `SENT` and `NOT SENT`, and the
  command says both at the end. The capture is never held back.
- **96. One end ends the other.** When the reader goes (Wireshark closed, SSH lost),
  the capture stops, and its packets stay in memory on the unit. STOP, the
  limit, the cable out or a crash closes the pipe, and Wireshark sees the end.
- **97. It shows.** `SENDING` stands beside the state on every page, and in the mark over
  other screens. HOLD sends nothing, and says so in the stream.
- **98. What is sent is what SAVE would write**: the same HEADERS rule, the same section
  comments, no name that a packet gave in a comment.

## Not in it

MIRROR, AIR and RECORDER; joining a running capture; more than one receiver; a Wireshark
plugin; and any port, service or key of our own.

## Limits

- SSH encrypts on the unit's one core. How much traffic it keeps up with is **not
  measured**. HEADERS sends far less than FULL.
- On a Wi-Fi capture of the same link, the stream's own frames are left out by rule 94, but they
  still use the air.
- Findings are not marked in the stream: some are decided seconds later.

## Evidence required

**On the host:** the stream read whole by an independent pcapng reader; a reader that is slow, stops
or goes; every count adds up (seen = sent + not sent + held + shed); a pipe that is a
link, a file, another user's or 0644 is refused; no feedback on a real SSH session over IPv4
and IPv6; the shell and the gateway never see a packet; the filter's negative tests; fuzzing
of the request's fields.

**On the unit:** the highest rate without loss for HEADERS and FULL, on Ethernet and Wi-Fi;
an hour; SSH broken; Wireshark on Windows and Linux after the guide.

The guide covers Linux, macOS, and Windows with `cmd.exe`, where the pipe is binary.

## What the owner decided

1. Packets may leave the unit this way (rule 11): **yes**.
2. FULL may be asked for from the PC, with the tap on the unit (rule 93): **yes**. The
   sheet says what it means, and the same person can already save FULL and copy it.

## Decision record

| Date | Decision | By |
| --- | --- | --- |
| 2026-12-25 | Proposed | AI engineering partner |
| 2026-12-25 | **Accepted**: packets may leave the unit this one way, and FULL may be asked for (rule 93) | Product owner |
