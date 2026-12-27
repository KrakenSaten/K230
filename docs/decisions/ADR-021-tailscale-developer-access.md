# ADR-021: Tailscale as an optional package for developer SSH

Status: **Accepted** by the product owner on 2026-12-27, as written. At that
point nothing was implemented beyond a test kit, since replaced by the package
(`services/tailscale`, `docs/services/TAILSCALE.md`).
Changed by ADR-019 amendment 4 (proposed): Companion may use the tailnet too,
through `gatewayd`'s own loopback listener, which rule 5's check lets through.
Date: 2026-12-27
Deciders: product owner (final), AI engineering partner (author)

## Context

The owner wants SSH to a Doors unit from another machine in a tailnet, for
development and administration, off by default. It must not replace the DOORS
Relay or change Companion.

A side-by-side kit (official static build 1.106.6, userspace networking) ran
on Unit A with Doors 0.7.0 on 2026-12-27.

**VERIFIED on Unit A:**

| Subject | Result |
| --- | --- |
| SSH and scp from a Windows peer | Work; a 38 MB file came back with the same sha256. 5.6 MB/s from the unit, 5.2 MB/s to it, with the CPU at 89 to 100 %. Plain SSH on the LAN, from another PC: 10.6 and 9.4 MB/s |
| Memory of `tailscaled` | 32 MB RSS connected and idle, 47.6 MB peak during scp |
| CPU of `tailscaled`, idle | 0.13 % over 41 s |
| Recovery | Running 0.3 s after a clean restart, 1.2 s after SIGKILL; back 3.4 s after Wi-Fi returned from a 60 s loss. No new login |
| Exposure | A service bound to `127.0.0.1` alone **was reachable from the tailnet**. `gatewayd` (47231, bound to the Wi-Fi address) was not. Tailscale's own PeerAPI port was |
| Identity in sshd's log | Every tailnet login appears as `127.0.0.1` |
| Defaults | Automatic update was on, from the tailnet's setting; the kit now turns it off |
| Kernel | `CONFIG_TUN`, `IP_MULTIPLE_TABLES` and `NF_TABLES` unset; modules allowed, no `MODVERSIONS` |

**VERIFIED on the build host:** the sizes below, and that the kernel's own
`tun.c` builds as an external module for 6.6.36 (95 kB, matching vermagic).
The module has not been loaded on a unit.

**Not tested:** access from outside the home network, a relayed (DERP)
connection's speed, a tailnet access rule, hours of continuous running, key
expiry, logout.

## Relation to ADR-019 amendment 3

Amendment 3 stands. It chose the Relay for **Companion's** remote access and
turned down a mesh VPN because that gives an IP path to every service of a
unit with no firewall. The test confirms that objection. This ADR accepts
that cost for a different purpose and audience: a developer who already holds
a root SSH key and switches it on by hand. Companion does not use it:
`gatewayd` keeps its address and source rules, and the app keeps refusing
100.64.0.0/10.

## Decision (proposed)

### 1. Userspace networking, not TUN

| | Userspace (chosen) | TUN |
| --- | --- | --- |
| Kernel | nothing | `tun.ko` built from the image's kernel tree, as `doors-rtw88` does; rebuilt with each kernel. A changed kernel image is not needed |
| Loopback services | exposed | not exposed |
| Source address in sshd | lost | kept (ASSUMED) |
| Policy routing | not used | absent; Tailscale's source says it then runs "without policy routing" (DOCUMENTED, not run) |
| Evidence | tested on Unit A | module built only |

TUN is the better network model, and the module looks cheap. It is not chosen
now because it changes the unit's routing on a kernel without policy routing,
which nobody has tried. Revisit it if the source address matters or rule 5
proves too weak.

### 2. The official binary, pinned

| Build of 1.106.6, riscv64 | Size | gzip |
| --- | --- | --- |
| Official `tailscale` + `tailscaled` | 69.5 MB | 38.6 MB (the archive) |
| Our build, both, stripped | 45.9 MB | 18.7 MB |
| Our build, one combined binary, `--extra-small` plus netstack and ipnbus | 15.7 MB | 6.5 MB |

The small build also leaves out PeerAPI, log upload and self-update. It starts
on the build host; it has not run on a unit, and its memory use there is not
known. It would add a Go toolchain step and a feature list of our own to
recheck on every update. Tailscale published 19 security bulletins in 2026
(DOCUMENTED; not all concern Linux), so updates must stay cheap: a new version
and hash. Unit A has 13 GB free after `storage.expand`. The official binary is
chosen; the small build is the fallback if space or PeerAPI becomes a problem.

### 3. A separate package, not in the image

70 MB does not belong in a 600 MB root partition for a feature few units use.
The package is installed by hand on an expanded card and removed by its own
script. It is gone after a card is flashed, and so is its state.

### 4. Off by default

`TAILSCALED_ENABLE=0`. The unit's own choice is in `/etc/default/tailscaled`,
which no image, package or deploy ships. The daemon runs under
`pos-supervise`, waits for a valid clock without holding up the boot, and is
stopped cleanly.

### 5. What must hold before it starts

- sshd does not let root in by password (`sshd -T`); otherwise it refuses and
  says why.
- telnetd is stopped. It listens on loopback and accepts root's password. An
  enabled unit stops it itself; it does not come back while Tailscale runs.
- No other TCP listener than port 22 accepts loopback connections; otherwise
  it refuses and names them.

This is checked at start only. A loopback service started later is exposed.
That is accepted: no Doors service listens on loopback, and only root can
start one.

### 6. Fixed settings

`--accept-dns=false`, no accepted or advertised routes, no exit node, no
Tailscale SSH, no automatic update, `--no-logs-no-support`. Login is in a
browser; no auth key is ever used.

### 7. The tailnet's own rule is recommended, not required

The owner connected Unit A without one, as the tailnet's only user. In a
tailnet with other people, a rule limiting the unit to TCP 22 should be in
place first. It should also close PeerAPI (ASSUMED), which the official binary
always opens, and it covers UDP, which rule 5 does not check (the image's ntpd
listens on UDP 123).

## Threats

| Threat | Answer |
| --- | --- |
| Another tailnet device is compromised | It reaches port 22 and PeerAPI. sshd still needs the root key |
| The tailnet account or Tailscale's coordination service is compromised | A hostile node could be added and reach the same ports; the SSH key remains the barrier |
| The unit is compromised | It can reach what the tailnet lets it reach. Remove it in the admin console |
| The card is stolen | The state holds the node key in plain text (0600 in a 0700 folder; the unit has no TPM). Remove the device in the admin console |
| Repeated failed logins | sshd's per-source penalty sees one source, `127.0.0.1`, so one peer can lock out every tailnet login for a while (ASSUMED from its configuration). LAN and console are unaffected |
| A wrong or altered download | Version and sha256 are pinned; the build stops on a difference |

## Operation

- **Updates:** by hand, one change of version and hash, after reading the
  bulletins. Riscv64 static builds have best-effort support only.
- **Key expiry:** 180 days by default (DOCUMENTED); the unit then needs a new
  browser login, started over the LAN or the console. Expiry stays on. A
  tagged device has it off by default, a reason not to tag without need.
- **Revocation:** remove the device in the admin console. On the unit, the
  package's removal logs out and deletes the state.
- **State:** `/var/lib/pocketos/tailscale`, 0700. It survives a deploy and is
  never in an image, a log or a support bundle; the image checks refuse it.
- **Telemetry:** log upload is off. The coordination service still sees the
  account, device name, addresses and connection times.
- **Licence:** Tailscale is BSD-3-Clause with a separate patent grant. Its
  archive holds no licence text, so the package must add Tailscale's, and
  those of the Go modules it lists (Apache-2.0, BSD, ISC and MIT).

## Consequences

After acceptance: the package, init script, checks and tests, a
`docs/services` page and the licence files. A 24-hour run of the finished
package on a unit comes before it is recommended for use; the script is in the
package. An idle unit gives up about 32 MB of RAM, and large copies can take
all of the CPU while they run.

Left for later, each with its own decision: a switch in Settings, QR login,
Companion over Tailscale, and removing telnetd from the image altogether.

## Decision record

| Date | Decision | By |
| --- | --- | --- |
| 2026-12-27 | Test kit on Unit A; connected without a tailnet rule or tag; the 24-hour run moved to the finished package | Product owner |
| 2026-12-27 | Proposed | AI engineering partner |
| 2026-12-27 | **Accepted as written**; implementation of the package started | Product owner |
