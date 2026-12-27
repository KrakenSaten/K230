# doors-tailscale: SSH to a unit over a tailnet

An optional package for developers and administrators (ADR-021). It is in no
image and no deploy, and it is off until a unit's owner turns it on. It does
also carries DOORS Companion for paired phones (ADR-019 amendment 4,
proposed): see "Companion" below.

## Build and install

```
platforms/k230/scripts/build_tailscale_pkg.sh      # out/tailscale/doors-tailscale-<version>.tar.gz
```

The unit needs 160 MB free on `/` (Settings > Storage expands the card). Copy
the archive to the unit, then as root:

```
gunzip -c doors-tailscale-1.106.6.tar.gz | tar xf -
sh doors-tailscale-1.106.6/INSTALL.sh
doors-tailscale enable
doors-tailscale login my-unit      # prints a link; approve the unit in a browser
```

After that, `ssh root@<the unit's Tailscale address>` from another machine in
the tailnet, with a key in the unit's `/root/.ssh/authorized_keys`.

| Command | Does |
| --- | --- |
| `doors-tailscale enable` / `disable` | Turns it on or off, now and at every boot |
| `doors-tailscale login [name]` | Joins the tailnet, or joins again after the key has expired |
| `doors-tailscale logout` | Leaves the tailnet |
| `doors-tailscale status` | Peers and addresses |
| `sh /opt/doors-tailscale/REMOVE.sh` | Logs out and removes programs, switch, login and logs |

Installing again upgrades: the switch and the login stay. It works over the
tailnet too; the connection drops while the daemon restarts.

## When it refuses to start

Userspace networking hands inbound connections to `127.0.0.1`, so services
bound to loopback alone become reachable (VERIFIED on Unit A). `S75tailscaled`
therefore first stops the image's telnetd, and `enable` refuses and stays off
when:

- sshd would let root in by password, or its settings cannot be read;
- a TCP listener other than port 22 and `gatewayd`'s own `127.0.0.1:47231`
  accepts loopback connections.

The message names the reason. This is checked at each start, not while it
runs. Turning Tailscale off does not start telnetd; the next boot does.

With no RTC the clock is 1970 until NTP has answered. The daemon waits for it
under the supervisor; the boot does not.

## Companion

Nothing to set up on the unit. While Tailscale is signed in the package keeps
the unit's address in `/run/doors-tailscale/ip4`, and `gatewayd` answers
paired phones there. On the phone:

1. Connect once on the unit's own network, so that the app learns the address
   (Connection > Tailscale address).
2. Install Tailscale on the phone, sign in to the same tailnet and turn it on.

The app then finds the unit from anywhere. The address is known to `gatewayd`
within about 15 seconds of a sign-in. Pairing is still done on the unit's own
network.

## What the tailnet sees

- **Port 22**, `gatewayd`'s **47231** while a phone is paired (TLS, paired keys
  only), and Tailscale's own PeerAPI port. ntpd's UDP 123 is not checked.
- In a tailnet with other people, limit the unit to TCP 22 and 47231 in the tailnet
  policy before it joins.
- sshd logs every tailnet login as `127.0.0.1`.

## Files

| Path | Holds |
| --- | --- |
| `/etc/default/tailscaled` | `TAILSCALED_ENABLE`, per unit; made by `enable` |
| `/var/lib/pocketos/tailscale` (0700) | The login. **The node's private key, not encrypted.** Never copy it into a report |
| `/var/lib/pocketos/log/tailscaled.stdio.log` | The daemon's log, 1 MB and one older file. Addresses and device names, no keys |
| `/opt/doors-tailscale` | Programs, notices, `measure.sh`, `REMOVE.sh` |

A lost unit or card: remove the device in Tailscale's admin console.

## Updates

By hand; self-update is turned off at login. Read
<https://tailscale.com/security-bulletins>, change `VERSION` and `TGZ_SHA256`
in the build script, run `tools/legal/gen_tailscale_notices.sh`, build, install.
Tailscale gives static riscv64 builds best-effort support only.

## Measuring

`/opt/doors-tailscale/measure.sh run [interval] [duration]` writes memory, CPU
and connection state to a CSV (default: each minute for 24 hours);
`measure.sh summary` reads it.

## Tests

`tests/tailscale_test.sh` runs the scripts in a fake root under the real
pos-supervise. `tests/image_contents_test.sh` refuses an image with the switch
or a unit's state.

Unit A, 2026-12-27 (VERIFIED): install, upgrade in place with the login kept,
start with telnetd running, refusal with a listener on `127.0.0.1:18080`,
and restart after SIGKILL. After a reboot it started by itself and stopped
telnetd, and a Windows peer signed in over SSH within two minutes. The daemon
used 32 MB idle.

Not done: `REMOVE.sh` on a logged-in unit, a tailnet rule, access from outside
the home network, a 24-hour run, key expiry. Possible later work: a switch and QR login
in Settings, telnetd removed from the image.
