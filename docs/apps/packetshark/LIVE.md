# A capture live in Wireshark, over SSH

PacketShark can send a capture to Wireshark on a computer while it runs (ADR-016
[amendment 13](../../decisions/ADR-016-amendment-13-live.md)). It is started from the
computer, over the SSH access that is already there, and **answered with a tap on the unit
every time**. There is no new port, service or key.

Status: tested on the build host, and on Unit A from Windows with tshark 4.6.10 (2026-12-26). HEADERS kept up with
90 Mbit/s of large frames, FULL with 25 and not with 50, over a computer's Wi-Fi. Not tried: Wireshark's own window, and Linux.

## What you need

- Doors with `doors capture live` (protocol 16), PacketShark not already capturing.
- An SSH key the unit accepts (root signs in by key only).
- Wireshark on the computer.

Try the key first, so that no question about it lands in the stream: `ssh root@UNIT true`.

## Linux and macOS

```
ssh root@UNIT doors capture live --iface eth0 | wireshark -k -i -
```

On macOS Wireshark is `/Applications/Wireshark.app/Contents/MacOS/Wireshark`. To a file
instead: `... > capture.pcapng`. In a terminal: `... | tshark -i -`.

## Windows

**Use the Command Prompt (`cmd.exe`), not Windows PowerShell.** PowerShell 5.1 changes binary data
between two programs (tested: 300,000 bytes came out as 302,298), and Wireshark then says that the file is
damaged. `cmd.exe` passed the same bytes unchanged.

```
ssh root@UNIT doors capture live --iface eth0 | "C:\Program Files\Wireshark\Wireshark.exe" -k -i -
```

From PowerShell: `cmd /c 'ssh root@UNIT doors capture live | "C:\Program Files\Wireshark\Wireshark.exe" -k -i -'`.

## Choices

| Option | Default | |
| --- | --- | --- |
| `--iface` | `eth0` | what PacketShark's setup offers: Ethernet with a link, or Wi-Fi that is joined |
| `--minutes` | 60 | 5, 15 or 60 |
| `--full` | off | whole packets, so passwords in clear text too. The sheet on the unit says so |

The capture filter is the one on PacketShark's setup, EVERYTHING unless you chose another.

## On the unit

A sheet says which computer asks, for what and how long. START works after 1.5 seconds; nothing
for 60 seconds is a refusal. While it runs the state reads `SENDING` on every page, and so does the mark
if you turn on *Keep running when I leave*.

## How it ends

- Close Wireshark, press Ctrl-C or lose the SSH session: the capture stops. Its packets stay on
  the unit until you save or discard them.
- STOP on the unit, the time limit or the cable out: Wireshark's capture ends with the
  capture's own statistics.

## What is missing is said

- **`NOT SENT`** on LIVE: the receiver, or SSH, was slower than the traffic for longer than 4 MiB lasts.
  They are missing in Wireshark only; the unit has them as long as its buffer does.
- In Wireshark the packet after a gap has a comment with how many are missing and why. Find them with the
  display filter `frame.comment contains "not in this stream"`.
- HOLD sends nothing meanwhile; the next packet says how many passed.
- Losses before the capture (the NIC, a radio) are not counted, as in every capture.

**Its own connection is left out**, exactly: both addresses and both ports, over IPv4 or IPv6. Another
SSH session is seen. If the command cannot tell which connection it runs over, all of TCP
port 22 is left out, and it says so.

HEADERS is what SAVE keeps: headers, and payload only for DNS, DHCP, ARP, ICMP and NTP. Wireshark
marks the packets as cut short, and that is as it should be.

## Not possible

Joining a capture that already runs; two receivers; MIRROR, AIR or RECORDER at the same time.

## If it does not work

| What it says | Why |
| --- | --- |
| `a capture is on the unit; it is never joined` | save or discard it, and go back to setup |
| `that interface is not offered` | no link, not joined, or another name |
| `the unit is locked or showing an alarm` | unlock it first |
| `nobody answered on the unit`, `refused on the unit` | the sheet |
| Wireshark: not a capture file, or damaged | PowerShell, or something in `.bashrc` on the unit that prints |

## How it is made

The command makes a named pipe in the runtime folder, 0600 with a random name, and asks the shell
(`capture.request_live`, [shell.md](../../api/shell.md)). After the tap the capture helper opens the pipe while
it still may, checks that it is that command's own, drops its privileges, and writes pcapng to it without
ever waiting. **`doors-shell` carries the pipe's name and no byte of a packet.** The helper's system call
filter is unchanged: it may write to anything but the capture socket.

| Part | Where |
| --- | --- |
| The command | `tools/pos/pos_live.c` |
| The queue, a gap's words, the filter for its own connection | `core/pocketpcap/ppc_live.[ch]` |
| The pipe | `tools/capture/pos_capture.c` |
| The request, the sheet, the words | `apps/packetshark/` |
| Tests | `tests/ppc_live_test.c`, `tests/pos_capture_live_test.py` (real interfaces as root), `tests/capture_live_shell_test.sh`, the `live` part of the app test |
