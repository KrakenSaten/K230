# system.* API v0 (sysd)

Status: draft, api_version 0. Transport: pocketipc, socket `sysd.sock`.

Started on the device by `/etc/init.d/S50sysd` under `pos-supervise`, ahead of
`S60radiod`.

`sysd` serves the facts an operating system is expected to know about itself:
identity, uptime, load, memory, temperature, storage, the network interfaces,
the power supply and the health of the supervised services. It reads `/proc`,
`/sys`, `/etc`, the PocketOS runtime directory and (for `system.logs` and
`system.crashes`) the log directory. The one device node it opens is a USB
drive's partition, read-only, to identify its filesystem (Storage, below).
The facts themselves come from `core/pocketsys`, which is unit-tested against
a fake root so the absence of every optional source is a tested case.

Everything sysd *reports* is read-only. The things it can *do* are
`system.reboot` and `system.poweroff`, which it does not do itself but asks
init to do, the USB drive's mount and `storage.eject`, which it does itself
and is the only owner of, and `storage.expand`, which grows the root
filesystem over the rest of the microSD card when the owner asks (Storage,
below). Service restart through the
API is still a later addition.

Rule for every field: a board that lacks the source gets JSON `null` (or an
empty array). Nothing is estimated, and no sentinel stands in for an absence:
a kernel without `MemAvailable` reports `null` for it, not `-1`. Every
documented key is always present, so a client distinguishes `null` from a
value and never has to distinguish a missing key as well. Clients must ignore
unknown fields (docs/api/pocketipc.md, Versioning).

## Methods

### system.info

Identity that does not change while the system runs.

| Field | Type | Source | K230 evidence |
| --- | --- | --- | --- |
| api_version | int | 0. Added by `sysd` (`SYSD_API_VERSION`), not by `core/pocketsys`: the number versions the served API, and the collector does not serve one. `system.status` carries no `api_version`; `system.info` is the method that answers it (docs/api/pocketipc.md, Versioning) | |
| version | string | compiled into sysd (`POCKETOS_VERSION`) | |
| build | string | compiled into sysd (`POCKETOS_BUILD_ID`) | |
| release_file | string or null | first line of the release file, what the card carries: `/etc/doors-release`, or `/etc/pocketos-release` when the card has only that (flashed before Doors). An image writes one file and makes `/etc/pocketos-release` a symlink to it (ADR-005 Phase 2). Can differ from `version` after a single-binary bench deployment (v0.0.6 M7 bench) | VERIFIED (under the old name) |
| release_build | string or null | the `BUILD_ID=` line of the same release file, the build the card was flashed from; both fields always come from one file, never one from each. Line 1 of that file stays the bare version so that every first-line reader keeps working; the build identity is a `key=value` line below it, written by the Makefile `install` target from the same `BUILD_ID`/`git rev-parse` chain that is compiled into the binaries. A card flashed before v0.0.7 has no such line and reports `null`. Compare with `build` to see whether the running binary came from the flashed image | |
| model | string or null | `/proc/device-tree/model` | VERIFIED ("Canaan CanMV-K230 with RM69A10 OLED") |
| kernel, machine, hostname | string | `uname` | VERIFIED (6.6.36 riscv64) |
| cpus | int or null | online CPUs | VERIFIED (1 hart visible) |
| vendor_sdk | string or null | the `sdk:` line of `/etc/version/release_version` | VERIFIED |
| os | string or null | `PRETTY_NAME` of `/etc/os-release` | VERIFIED (Buildroot 2025.02.1) |

### system.status

The live view. sysd samples `/proc/stat` once a second for `cpu_percent`.

| Field | Type | Source | K230 evidence |
| --- | --- | --- | --- |
| uptime_s | int or null | `/proc/uptime` | VERIFIED |
| load | [1, 5, 15 min] or null | `/proc/loadavg` | VERIFIED |
| cpu_percent | number or null | busy share of the last one-second interval of `/proc/stat`; null until two samples exist | VERIFIED source, share unmeasured against the bench method |
| memory | {total_kb, available_kb, free_kb} or null | `/proc/meminfo`. Null as a whole without `MemTotal`; a key the kernel does not carry (`MemAvailable` is absent before Linux 3.14) is null on its own. 512 MB of MemTotal is CMA reserved by the vendor DTS | VERIFIED |
| temperature_c | number or null | `/sys/class/thermal/thermal_zone0/temp` / 1000 | VERIFIED (`canaan_thermal_zone`, 48 to 54 C) |
| clock_set | bool | wall clock is after 2025-01-01. There is no RTC; the clock starts at 1970 every boot until NTP syncs, so a timestamp before then is not a time | VERIFIED (1970 until Ethernet, bench 2026-09-07) |
| storage | [{mount, total_bytes, avail_bytes}] | `statvfs` on each of `/`, `/boot`, `/data` that `/proc/mounts` lists; `avail_bytes` is what a writer can use. At most one row per mount point, whatever `/proc/mounts` does: an initramfs leaves `rootfs /` ahead of `/dev/root /`, and a bind or remount adds another line for the same place | VERIFIED layout (574 MB root, `/boot`; no `/data` yet) |
| network | [{name, operstate, carrier, mac, ipv4, rx_bytes, tx_bytes, wifi_driver?}] | `wifi_driver` (protocol 8 of PacketShark, 2026-11-30) is present only for a Wi-Fi interface (one with `phy80211`): its driver's name, the last part of `device/driver`, e.g. `rtl8189fs`, `rtw_8822bu`. | `/sys/class/net` without `lo`, sorted; `carrier` is null while the interface is down (the kernel reports EINVAL), `ipv4` null without an address; `rx_bytes` and `tx_bytes` are the interface's `statistics/rx_bytes` and `statistics/tx_bytes` (counted since the driver loaded, not since boot of sysd), null when absent or not a plain decimal. A rate is the client's to take from two answers (System's network page, the debug overlay; DS §52) | VERIFIED (eth0 up with DHCP, wlan0/wlan1 down); counters present on every interface of unit B 2026-10-02 |
| power | {source, external_online, battery, supplies: [{name, type, online?}]} | `/sys/class/power_supply`, then the shell's battery report. `source` is `external`, `battery` or `unknown`: `external` with no battery, or with an external supply online; `battery` when every external supply says offline, or none is listed and the battery says `discharging`; `unknown` otherwise. The external supplies are the Mains/USB supplies listed, plus the keyboard base's charger when the report carries it (online when its REG0B shows VBUS or power good). `external_online` is true when one reports online, false when all report offline, null when none reports. `battery` is null with neither a Battery supply nor a battery report (or with a report saying there is no keyboard base). Otherwise it is {name, present, capacity_percent, status, voltage_v, current_a, reading, age_s, gauge}. **From a Battery supply:** `capacity_percent` is the driver's own `capacity` (0-100; anything else is null, never clamped, and never computed from a voltage), `voltage_v` comes from `voltage_now`, `current_a` and `age_s` are null, `reading` is `ok` and `gauge` is null. **From the report** (`<runtime>/battery-report`, written by the shell from the keyboard base's BQ27220 and BQ25896, core/battery_report.h): `capacity_percent` is always null, because the gauge's percentage is not validated for the fitted pack (BATTERY_PROBE.md §7). `present` comes from BatteryStatus()[BATTPRES]. `status` is `charging`/`full` from REG0B's CHRG_STAT, `discharging` from BatteryStatus()[DSG], or `not_charging` when power is good and neither applies. `current_a` is signed (negative is current out of the battery). `reading` is `ok`, `stale` (older than 150 s by the monotonic clock, or stamped in the future), `no-answer` (the base answers, the gauge does not) or `stopped` (the shell stopped reading to protect the keyboard). Unless `reading` is `ok`, every value is null: an old reading is never passed on as current. `age_s` is the reading's age, or null when it is stamped in the future. `gauge` is {validated: false, soc_percent, full_charge_capacity_mah, design_capacity_mah}, the gauge's own figures for diagnostics only, or null | Supply path: VERIFIED empty on unit A (no kernel driver binds the base's BQ27220/BQ25896); host-tested (tests/pocketsys_test.c). Report path: host-tested (tests/pocketsys_test.c, tests/battery_report_test.c); VERIFIED through sysd on unit A 2026-10-10 (BATTERY_PROBE.md §9.4) |
| bluetooth | {controllers: [name]} | the `hciN` entries of `/sys/class/bluetooth` (connections, `hciN:M`, are left out). Presence only: whether a controller is powered is an HCI ioctl, and no Doors service owns Bluetooth | VERIFIED none on unit A (no HCI device; RTL8189FTV has no Bluetooth; kernel RFKILL unset) |
| services | [{name, pid, running, crashloop, last_exit_code, restarts}] | one entry per `<name>.state` file pos-supervise writes in the runtime directory, sorted by name. All six keys are always present; `null` means the supervisor did not know, never a sentinel. `restarts` is the count **within the current 60-second restart window**, not lifetime restarts — see below. `running` requires that the supervisor had a live child at its last update, that `kill(pid, 0)` still finds it, **and** that the process holding that pid is the one the supervisor started — see below. See the source and stability notes | VERIFIED on unit A |

### services: where it comes from

`pos-supervise` writes `$POCKETOS_RUNTIME_DIR/<name>.state`, a `key=value`
file, at every transition of a service it watches: supervisor start, child
start, child exit, restart with backoff, crash loop, and its own shutdown.
Writes go to a temp file in the same directory and are renamed over the real
one, so a reader sees the whole previous state or the whole new one and never
a half-written file. The format is specified in the header of
`tools/supervise/pos-supervise`, which is its only writer;
`services/sysd/sysd_services.c` is its only reader, and a file whose
`state_version` is not 1 is reported as a service whose state is unknown
rather than guessed at.

The file lives in a tmpfs, so everything in it is boot-scoped: restart counts
and exit codes start again from nothing at each boot, and nothing here
pretends to be history. A service that has been stopped keeps its entry, with
`running` false, until the next boot; before v0.0.7 block 2b it vanished from
the array instead, which could not tell "stopped" from "never existed".

This is also why `core/pocketsys` does not produce this field. It reads
`/proc`, `/sys` and `/etc`; the supervisor's files are a platform detail two
layers above it, and sysd joins the two in the response the same way it adds
`api_version`.

`<name>.pid` and `<name>.crashloop` are still written by the supervisor. The
init scripts need the pid file to stop the daemon rather than only the
supervisor, and the bring-up checklist still names the crash-loop marker; both
are compatibility, neither is read by `system.*` any more, and the state file
is authoritative. The pid file exists only while that exact child is alive: it
is removed the moment the child exits, so it never names a pid the kernel may
since have handed to something else.

Two more things the state file records that are worth knowing when reading an
entry. `last_exit_code` is the last exit the supervisor *observed*, which
survives a restart — a service reporting `running: true` alongside
`last_exit_code: 7` is running now and exited 7 the time before, not failing.
And `supervisor_pid`, which the API does not expose, is write-time provenance:
it names whichever supervisor wrote that file, including one that has since
exited, and is not a liveness handle.

### services: what `restarts` counts

`restarts` is how many times the supervisor has restarted the service **in the
current 60-second window**, not since boot and not for the lifetime of the
service. The supervisor resets it whenever a child has run for a full 60
seconds or the window has elapsed, because its purpose is crash-loop
detection: the sixth restart inside one minute is what makes it give up. A
service that has restarted fifty times over an hour, none of them close
together, correctly reports `restarts: 0`. Render it as "restarts in the last
minute", never as a lifetime total; PocketOS does not keep one.

### services: what `running` does and does not prove

`running` is true only when all three of these hold:

1. the supervisor recorded a live child (`running=1` in its state file),
2. `kill(child_pid, 0)` still finds a process by that number (EPERM counts),
3. and that process is **the same one** the supervisor started.

The third is the interesting one, because the first two are not enough. A
supervisor SIGKILLed while its child was alive leaves a file still claiming
`running=1`; if the child then dies and the kernel hands its pid to something
else, the first two conditions are both satisfied by a stranger. So the
supervisor's `started_uptime_s` is compared with field 22 of
`/proc/<child_pid>/stat`, the boot-relative tick count at which the process
now holding that pid actually started. The supervisor reads the clock
immediately before forking and stores whole seconds, so the kernel's value can
be equal or a little later, never earlier; a difference outside 0 to 5 seconds
means the pid changed hands.

Anything undecidable answers false. A pid with no `/proc` entry, a stat line
that does not parse, a state file with no recorded start time: none of them
report a service as healthy, because that is the claim needing evidence.

`running: true` therefore means "the supervisor started this process and it is
still that process", which is what a reader wants it to mean.

Covered by `tests/sysd_services_test.c` for a matching pair, a live pid whose
start time disagrees, a pid the kernel does not have, and a state file with no
start time recorded, and end to end in `tests/sysd_test.sh` against a service a
real `pos-supervise` is watching. The start-time comparison itself has not yet
run on a device: the field was VERIFIED on unit A before it existed, and the
next bench deployment carries it.

### services: a service that was stopped on purpose

Stopping a service through its init script leaves the entry in place, with:

```json
{"name":"radiod","pid":null,"running":false,"crashloop":false,"last_exit_code":null,"restarts":0}
```

`last_exit_code` is `null` here, not a number, and that is a decision rather
than a limitation. The init script stops the supervisor with SIGTERM; POSIX
says a trapped signal makes `wait` return *before* the child has gone, so the
first status available is the interrupted `wait` (128 + 15) and not the
child's. The supervisor then drains — it waits again until the child has
actually left — and the child's real result **does** become obtainable at that
point. It is deliberately not recorded: an operator asked for the service to
stop, and reporting the exit status of a service that did as it was told
presents a successful stop as a failure. `null` keeps its one meaning
throughout this API: nobody is claiming anything.

The consequence for a client is that "stopped on purpose" and "supervisor
started, no child yet" look the same. Both are genuinely "not running, with no
exit status observed"; distinguishing intent would need a field this API does
not have yet. VERIFIED on unit A (docs/hardware/V0.0.7_BLOCK2B_SMOKE.md).

### services: intentionally unstable within v0.0.7

`services` still answers "what the supervisor has written down since this
boot", not "what should be running": a service the supervisor has never been
asked to watch is absent from the array rather than reported as down, because
nothing on the system holds a list of services that ought to exist. The state
file made the rest of the field explicit rather than inferred, and that is as
far as v0.0.7 takes it.

The boot-scoped part is not an accident of the implementation, it is what
makes the field safe: the runtime directory is on a tmpfs, so no state, pid
or counter can outlive the boot that produced it. VERIFIED on unit A: `/run`
is `tmpfs rw,nosuid,nodev,relatime,mode=755`, and a planted `ghost.pid`
(reported `running: false` while it existed) was gone after a reboot
(docs/hardware/V0.0.7_BLOCK2A_SMOKE.md). A board that puts the runtime
directory on persistent storage breaks this field.

The six keys and their meanings are expected to hold from here. What may
still move within v0.0.7 without an `api_version` bump is what the array
contains — which services appear and when they leave it — as the System
Status screen shows this field for the first time and says what it needs. The
rest of `system.info` and `system.status` follows the normal rule
(docs/api/pocketipc.md, Versioning).

### system.logs

What the device has logged, for diagnosing it without a shell: the System
app's Diagnostics page and `doors call sysd system.logs`. Read-only, from the
log directory (`$POCKETOS_LOG_DIR`, `/var/lib/pocketos/log`) and nothing else.

Params (all optional): `level` (`all`, the default, includes debug; `info`;
`warn`; `error` - the least severe level returned), `limit` (1 to 100,
default 50), `source` (one log's name, e.g. `radiod` or `supervise-radiod`;
name characters only).

Result: `available` (the directory could be read), `entries` (newest first,
each {ts, source, level, message}), `returned`, `skipped` (lines in neither
format), `sources` (the logs read), `scanned_bytes`, `older_not_scanned`.

- Sources: every `<name>.log` pocketlog file (`2026-09-04T13:20:01.123Z radiod
  WARN  text`) and every `supervise-<name>.log` (pos-supervise: an exit is a
  `warn`, a crash loop an `error`, a stop `info`; its time gets `.000`). The
  `*.stdio.log` captures are not read.
- Bounded whatever the card holds: at most 16 logs, the last 32 KiB of each
  (the rotated `.1` fills the rest of that budget when the current file is
  shorter), the newest `limit` matches kept while reading, each message cut to
  240 bytes on a UTF-8 boundary with control characters as spaces and invalid
  bytes as `?`. `older_not_scanned` says there was more.
- Ordered by timestamp. There is no RTC: lines written before NTP set the
  clock carry 1970 times and sort below everything written after (see
  `clock_set`).
- Errors: 2 for a bad parameter.

### system.crashes

Params: none. Result: `available`, `total` (every well-formed
`crash-<process>-<unixtime>-<pid>.txt` in the log directory), `reports` (the
newest ten, each {file, process, pid, time, signal, signal_name, version,
build, frames}): read from the first 2 KiB of each report written by
`pocketlog_install_crash_handler`, `frames` the first three backtrace lines.
A field the report does not carry is null. Errors: 2 when params are given.

### system.reboot

Restart the machine. Takes no parameters. Replies, then acts. VERIFIED on
unit A (docs/hardware/V0.0.7_BLOCK2C_SMOKE.md).

```
$ pos call sysd system.reboot
{ "action": "reboot" }
```

### system.poweroff

Power the machine off. Takes no parameters. Replies, then acts. VERIFIED on
unit A (docs/hardware/V0.0.7_BLOCK2C_SMOKE.md).

On this hardware it is **not remotely recoverable**: after a power-off the
board needs USB power disconnected for about 30 seconds before it will start
again, which is a property of the K230 power path and not of PocketOS. A client
offering this action should say so; it is not the peer of `system.reboot`.

```
$ pos call sysd system.poweroff
{ "action": "poweroff" }
```

Both are the same contract, and it is worth reading once.

**They go through init.** sysd runs `/sbin/reboot` or `/sbin/poweroff`, which
on this image are BusyBox applets that signal init. init runs `rcK`, which
stops `S90doors-shell`, `S60radiod` and `S50sysd` in reverse order, then
syncs and remounts the root filesystem read-only. sysd never calls `reboot(2)`
itself: that would skip all of it — the shell would never release the panel,
nothing would be flushed, and the SD card would be cut off mid-write.

**The reply comes first, and means accepted, not done.** The response is
written to the socket before the action is so much as recorded, and the action
runs from sysd's main loop 200 ms later — the same budget the transport gives
a write to reach its peer (`POCKETIPC_SEND_TIMEOUT_MS`). A client therefore
always sees its answer before the machine goes. What it does not get is a
report of the outcome: after `{"action":"reboot"}` there is no connection left
to answer on. If the command fails, sysd logs an error and keeps serving; the
client will notice by the machine still being there.

**One at a time.** A second power request while one is pending is refused with
code 5 (`POCKETIPC_ERR_BUSY`) and a message naming what is already pending,
whichever order the two arrive in. The first request wins; the second changes
nothing. Both are also refused with code 5 while a storage expansion or a
radio setup runs, with a message naming it: either one stopped part way would
leave the unit neither as it was nor as asked.

**Nothing acts on a request that was not understood or not delivered.**
Unlike `system.info` and `system.status`, which ignore extra parameters, these
two take *no* parameters and reject any with code 2 — a method that stops the
machine does not act on a request it does not fully understand. An unknown
method is code 1 as always. And if the reply could not be written — a client
that asked and immediately disconnected — the action is dropped: nobody was
told the machine was about to go, so it does not go.

**A stop request outranks a pending action.** If sysd is asked to shut down
inside the 200 ms window, the action is dropped rather than carried out on the
way past.

**Confirmation is not this API's job.** "Are you sure?" belongs to whatever UI
a person is touching. The API does what it is told, once.

### Storage: the USB drive

sysd is the one owner of the USB drive. Nothing else mounts, unmounts or
ejects it: Files reads `storage.status` and asks for `storage.eject`
(`services/sysd/sysd_storage.c`, `docs/apps/FILES.md`).

**Scope (v1).** One drive: the first USB disk on `/sys/block` (`sd*` whose
sysfs path runs through `/usb`) that has a medium. Its first partition, or
the whole disk when it has no partition table. **FAT12, FAT16 and FAT32
only.** exFAT and NTFS are recognised by their boot sector so the owner can be
told why the drive was not mounted; they are never mounted (the kernel has
neither: `CONFIG_EXFAT_FS` and `CONFIG_NTFS3_FS` are not set, VERIFIED in the
SDK's kernel `.config`). No hubs of several drives, no second partition.

**Detection.** sysd listens on the kernel's uevent netlink socket (the stream
BusyBox `mdev -d` reads; any number of processes may) and, on a block event,
looks at `/sys/block` and `/proc/mounts` afresh. Nothing is taken from the
event itself. It also looks at start (a drive plugged in before boot sent its
events before anyone listened) and on every `storage.status`. The vendor's
`/etc/mdev.conf` is not changed; devtmpfs creates `/dev/sdX` itself.

**Mount.** At `/media/usb`, which sysd makes before mounting and removes after
unmounting, so that nothing saved "to the drive" while none is mounted can
land on the root filesystem. `mount(2)` with type `vfat`, flags `nosuid`,
`nodev`, `noexec`, `noatime`, and data
`utf8,shortname=mixed,flush,fmask=0133,dmask=0022,errors=remount-ro`: UTF-8
names, short names kept as written, writes pushed out early (`flush`), files
0644 and folders 0755, and the filesystem made read-only on an error rather
than written on. The kernel's default FAT `iocharset` is `iso8859-1`, which is
a module on this image (`nls_iso8859_1.ko`, present and loaded on unit B).

**Already mounted.** A drive already mounted at `/media/usb` (an earlier sysd)
is kept as it is. `/media/usb` taken by anything else, or the drive mounted
somewhere else, is the `error` state and is left alone. A drive unmounted
from outside sysd (a terminal) is taken as ejected and is not mounted again.

**Pulled out without Eject.** The stale mount is unmounted plainly. If a file
is still open on it the kernel refuses with `EBUSY`, and then, and only then,
the mount is detached (`MNT_DETACH`): the device is gone, so there is nothing
left to flush, and a mount with no device behind it must stop handing out
files. That is the one lazy unmount sysd ever does.

**After an eject, or a failure,** the same device (`sdX1` and its
major:minor) is left alone until it is removed: Safe to remove stays true, and
a drive that could not be mounted is not retried on every look. That memory
is sysd's own and is not kept across a restart: a sysd started while an
ejected drive is still plugged in mounts it again (seen on unit B when sysd
was redeployed).

### storage.status

Takes no parameters (ignores any). Looks at the drive first.

```
$ pos call sysd storage.status
{ "usb": { "state": "mounted", "present": true, "device": "/dev/sda1",
           "filesystem": "FAT32", "label": "SANDISK", "mount_path": "/media/usb",
           "total_bytes": 61505273856, "free_bytes": 56908316672,
           "safe_to_remove": false, "error": null } }
```

| Field | Meaning |
| --- | --- |
| `state` | `absent`, `mounted`, `ejecting`, `ejected` (safe to remove), `unsupported` (not FAT), `error` |
| `present` | a USB drive is there (every state but `absent`) |
| `device` | the partition sysd chose, or null |
| `filesystem` | `FAT12`, `FAT16`, `FAT32`, `exFAT`, `NTFS`, or `unknown`; null when absent |
| `label` | the volume label (the root directory's label entry, else the boot sector's), printable ASCII with anything else as `?`; null when none |
| `mount_path` | `/media/usb` while mounted, else null |
| `total_bytes`, `free_bytes` | `statvfs` of the mount, free as an unprivileged writer sees it; null unless mounted |
| `safe_to_remove` | true only in `ejected` |
| `error` | why the drive is not mounted (`error`), or why the last eject failed (back in `mounted`); else null |

### storage.eject

Takes no parameters and refuses any (code 2). Replies at once with
`{"state": "ejecting"}`: the eject runs in a child process so sysd keeps
answering while the drive flushes. The child calls `syncfs` on the mount and
`sync`, then a plain `umount(2)`. `storage.status` then says `ejected` (and
`safe_to_remove: true`), or `mounted` again with `error` set: a drive with a
file open on it is reported as in use and **stays mounted**; there is no lazy
unmount of a drive that is still plugged in.

Refused with code 3 (`POCKETIPC_ERR_POLICY`) when nothing is mounted, code 5
(`POCKETIPC_ERR_BUSY`) while an eject runs, and code 4 when the child could
not be started.

The drive stays mounted when sysd stops or restarts (the next sysd keeps the
mount); shutdown's `umount -a -r` unmounts it.

### Storage: the microSD card

The image's root filesystem is about 600 MiB, so most of a 16 or 64 GB card is
never used. VERIFIED on unit B (2026-10-03): an MBR (`msdos`) card of
30535680 sectors; p1 `boot` at sector 61440, 163840 sectors; p2 the root at
sector 262144, 1228800 sectors (600 MiB), ext4 with 4 KiB blocks and 37
reserved GDT blocks (room to grow online far past 64 GB); parted 3.6,
partprobe and resize2fs 1.47.2 on the image.

**Nothing grows it on its own: there is no first-boot resize.** The owner asks
(System > OVERVIEW > Expand storage, confirmed), and sysd does it
(`services/sysd/sysd_expand.c`) in a child process, with the tools' output in
`storage-expand.log` in the log directory:

1. `parted ---pretend-input-tty <disk> resizepart <n> 100%`, answering its
   question about the in-use root partition; `parted -s` if that fails;
2. `sync`, `partprobe <disk>`;
3. if the kernel now sees the larger partition, `resize2fs <partition>`
   online. If it does not, a marker `storage-expand.pending` is written to the
   state directory and `reboot_required` is reported; the next sysd, at
   start, finds the marker and a grown partition and runs `resize2fs` itself.
   That is the only thing sysd starts without being asked, and only to finish
   what the owner asked for before the restart. A marker with nothing to
   finish is removed.

VERIFIED on unit B (2026-10-03, build 393cdb1, 16 GB card): Expand grew p2
from 1228800 to 30273536 sectors and the root filesystem from 153600 to
3784192 4 KiB blocks in about 1.6 s. The kernel took the new size at once, so
no restart was needed; parted rejected the leading "Fix" as an invalid token
and took "Yes". After a reboot the card read back the same, the filesystem
was clean, and sysd started nothing. The restart path (marker, finish at the
next start) is covered by `tests/sysd_expand_test.c` only.

The procedure is the vendor launcher's
(`vendor/T-Display-K230/k230_launcher/k230_phone_ui/src/k230_storage_expand.sh`,
DOCUMENTED); Doors does not run that script, because its finishing step lives
in the vendor launcher's start-up, which is disabled on Doors, and its
licence is not stated. sysd reimplements the steps.

Only the image's layout is changed: root named `root=/dev/mmcblk<N>p<M>` on
the kernel command line, a plain MBR (no GPT, no extended partition), no
partition after the root, the MBR's entry agreeing with the kernel's start,
and an ext4 superblock. Anything else is `unsupported`, with the reason.
`system.reboot` and `system.poweroff` are refused (code 5) while an expansion
runs.

`storage.status` carries the card as `internal`:

```
"internal": { "state": "available", "device": "/dev/mmcblk1p2",
              "disk_bytes": 15634268160, "partition_bytes": 629145600,
              "filesystem_bytes": 629145600, "unused_bytes": 14871953408,
              "can_expand": true, "reason": null, "error": null, "done": false }
```

| `state` | Meaning |
| --- | --- |
| `available` | at least 256 MiB unused after the root partition: Expand |
| `finish` | the partition is grown and the filesystem is more than 64 MiB smaller: Expand runs `resize2fs` only |
| `running` | the job is running |
| `reboot_required` | the card's table is grown, the kernel still has the old size: restart |
| `not_needed` | the root filesystem already uses the card |
| `unsupported` | not the layout above; `reason` says why |

`error` is why the last job failed (parted, the partition not growing,
resize2fs), until the next one; `done` is true once a job has finished the
expansion.

### storage.expand

Takes no parameters and refuses any (code 2). Replies at once with
`{"state": "running"}`; `storage.status` then follows the job. Refused with
code 3 when there is nothing to expand (`not_needed`, `reboot_required`,
`unsupported`, with the reason), code 5 while a job runs, code 4 when the job
could not be started.

### Radio setup (0.3.5)

A freshly flashed card runs radiod on the mock backend and meshcored
disabled; both are per-unit choices in `/etc/default` (S60radiod,
S65meshcored). `radio_setup.*` makes them for RIFT from the UI: Controls'
LoRa radio tile asks one question, which is also the antenna question, and
sysd does the work (`services/sysd/sysd_radio.h`). The work runs in a child;
the init scripts' output goes to `radio-setup.log` in the log directory.

In order: `RADIOD_BACKEND=sx1262` into `/etc/default/radiod` (other lines
kept), `S60radiod restart`, radiod must answer `radio.info` on `sx1262`
within 15 s, `radio.set_enabled` on (the answer to the antenna question),
`MESHCORED_ENABLE=1` into `/etc/default/meshcored`, `S65meshcored restart`,
meshcored must answer `mesh.status` within 15 s. Files are replaced
atomically. **Any failure puts both files back as they were, and radiod's
stored on/off choice (`radio.conf`, docs/api/radio.md) with them, and restarts
both services on them**: the unit is either set up or unchanged. The radio
being switched on is part of what is undone: radiod is stopped, the three
files are put back (a file that did not exist is removed again), and radiod is
started on them, so the owner's earlier "off", or no stored choice at all, is
what it starts with. A `radio.conf` that exists but cannot be read stops the
setup before anything changes. `system.reboot` and `system.poweroff` are
refused (code 5) while a setup runs; it ends within about a minute,
restoring included.

"The previous settings are back" is said only when the restore is known to
have worked: radiod stopped, every file was written back or removed again,
radiod started and answered `radio.info`, and meshcored restarted (and
answered `mesh.status` when its restored file enables it). Anything else ends
the error with "the previous settings could not all be put back:" and what
did not. A radiod that did not stop is not started again, because S60radiod
would only report it as already running, still on the setup's choice.

#### radio_setup.status

No parameters. Returns:

```json
{"state": "idle", "needed": true, "backend": "mock", "meshcored_enabled": false}
```

`state`: `idle`, `running`, `done` (the last setup finished) or `failed`,
with `error` saying which step failed and that the previous settings are
back, that nothing was changed, or that the previous settings could not all
be put back and what did not. `needed`: the files do not say `sx1262`
and `MESHCORED_ENABLE=1`. `backend` is what `/etc/default/radiod` says
(`mock` when it says nothing), not what radiod runs.

#### radio_setup.start

Params `{"antenna_confirmed": true}`, the owner's answer to the antenna
question; without it the call is refused (code 3). Replies at once with
`{"state": "running"}`. Refused with code 3 when the unit is already set up,
code 5 while a setup runs, code 4 when it could not start.

### Mesh engine (ADR-020)

Which mesh protocol service runs for RIFT: MeshCore (`meshcored`) or UMSHNO
(`umshnod`, docs/services/UMSHNOD.md). The choice is one line in
`$POCKETOS_STATE_DIR/mesh/engine.conf`, `engine=meshcore` or `engine=umshno`
(absent: MeshCore, as every unit ran before); S65meshcored and S66umshnod each
start their daemon only when it is the engine chosen, so a boot starts one.
UMSHNO chosen on a unit without umshnod counts as MeshCore: S65meshcored
starts MeshCore, `mesh_engine.status` says `meshcore`, and sysd rewrites the
file to `engine=meshcore` when it starts.
`services/sysd/sysd_mesh.h` holds the job; its log is `mesh-engine.log` in the
log directory.

A switch, in a child, in order: the engine asked for is installed (and for
MeshCore, `MESHCORED_ENABLE=1`, which the radio setup makes); **leaving
UMSHNO, umshnod's `mesh.quiesce` - nothing more transmitted, its frame
counters on disk, the radio lease handed back - and counters not confirmed
saved stop the switch with UMSHNO resumed and nothing changed**; engine.conf
written atomically; the old engine's script `stop`; the new one's `start`;
the new service must answer `mesh.status` within 20 s holding radiod's lease
(or reporting radiod absent) - one still waiting for the lease, or in
`error`, has failed. **Any failure after the quiesce stops the new engine,
puts engine.conf back and starts the old engine again, proven the same way.**
No reboot. `system.reboot`, `system.poweroff` and `radio_setup.start` are
refused (code 5) while a switch runs, and a switch while the radio setup
runs. The radio setup starts and proves whichever engine is chosen.

#### mesh_engine.status

No parameters. Returns:

```json
{"engine": "umshno", "service": "umshnod", "available": {"meshcore": true, "umshno": true},
 "meshcore_installed": true, "meshcore_enabled": true, "state": "idle"}
```

`available.meshcore`: meshcored is installed and enabled on the unit;
`available.umshno`: umshnod is installed. `state`: `idle`, `running`, `done`
or `failed`; with any but `idle`, `from` and `to`; with `failed`, `error`
(which step, in words, and whether the previous engine is back) and
`restored`: true only when the job's own report says the engine it started
from is running (nothing was changed, or the rollback proved it back). A job
that ended any other way (killed, an exit it never uses) gives `restored:
false` and an error saying which engine runs is not known.

#### mesh_engine.switch

Params `{"engine": "meshcore" | "umshno"}`. Replies at once with the status
(`state: "running"`). Refused with code 3 for the engine already in force, one
not installed, or MeshCore not enabled; code 5 while a switch or the radio
setup runs; code 2 without an engine; code 4 when the job could not start.

### Companion (ADR-019 amendment 2)

gatewayd, the Companion gateway, is in every image and off unless a unit says
otherwise in `/etc/default/gatewayd` (`GATEWAYD_ENABLE`, ADR-019 rule 1). Its
rule 9b allows it only on a unit whose root account has a password. Settings >
Companion switches it and sets that password through these three methods, so
neither needs a shell (`services/sysd/sysd_companion.h`). The control is
narrow: one service whose init script and binary are compiled into sysd, a
boolean, or one password; a request names no path, command or other service,
and the scripts run from a fixed argv, with no shell. The work runs in a child,
as the radio setup's does; the scripts' output goes to `companion.log` in the
log directory. `system.reboot` and `system.poweroff` are refused (code 5) while
a change runs.

**SSH first.** Before it sets a password or switches the gateway on, sysd
makes root's SSH login key-only. Every `PermitRootLogin` in
`/etc/ssh/sshd_config` must be `prohibit-password`, `without-password`,
`forced-commands-only` or `no`, with one before the first `Match`. If not,
the unsafe lines become `prohibit-password`, or one is added at the top when
there is none. The result is checked with `sshd -t -f` when sshd is installed;
the original is kept once as `sshd_config.doors-orig`; the new file replaces
the old by rename. Then, whether or not the file changed, a running sshd (found
by `/var/run/sshd.pid` or by name in `/proc`) is reloaded (`S50sshd reload`), and
a reload that fails ends the change: a file hardened by an earlier run whose
reload failed is not proof that the running server reads it. A file sysd cannot
judge as sshd reads it (an `Include` line, a quoted keyword, a line with no
keyword before its `=`, a NUL byte, or unreadable) is refused. Any failure ends
the change before the password or the switch is touched. Neither sshd nor its
configuration: nothing to harden. A change that has not finished in 90 s is
stopped (`timed_out`).

#### companion.status

No parameters. Returns:

```json
{"installed": true, "enabled": false, "running": false, "password_set": false, "ssh": "open",
 "state": "idle", "action": "password", "error": "ssh_failed", "message": "..."}
```

`installed`: `/usr/sbin/gatewayd` and `/etc/init.d/S70gatewayd` are both
there and executable. `enabled`: `GATEWAYD_ENABLE=1`. `running`: the daemon
`pos-supervise` records in `/run/pocketos/gatewayd.pid` is alive.
`password_set`: root has a password hash, by gatewayd's own rule (sysd compiles
`services/gatewayd/gw_gate.c`). `ssh`: `hardened`, `open`, `unknown` or
`absent` (neither sshd nor its configuration), as above. `state`: `idle`, `running`, `done` or `failed`, for the
running or last change, which `action` names (`enable`, `disable`, `password`,
or `recover`: sysd switching off an activation that did not finish, below).
`error` and `message` are there when it failed.

#### companion.set_enabled

Params `{"enabled": true|false}` and nothing else (code 2 otherwise). Replies at
once with `{"state": "running"}`; `companion.status` follows the change.

- `true` is refused with code 3 when gatewayd is not installed
  (`not_installed`), when root has no password (`password_required`), or when
  SSH cannot be judged (`ssh_unknown`). Otherwise SSH is hardened if it has to
  be, `GATEWAYD_ENABLE=1` is written with the file's other lines kept (the file
  is created if there is none), `S70gatewayd start` runs, and gatewayd must
  answer `gateway.status` within 10 s. If it does not, the file is put back
  as it was - or set to 0 if it said 1: a failed start never leaves the switch
  on - and `S70gatewayd stop` runs (`start_failed`, `no_answer`). sysd edits
  only a file of blank lines, comments and `NAME=value` lines
  (`S70gatewayd` sources it); any other is left to the hand that wrote it
  (`defaults_unsupported`).
- `false` is always accepted. `GATEWAYD_ENABLE=0` is written **before**
  `S70gatewayd stop`, so a stop that fails (`stop_failed`) still leaves a unit
  that does not start the gateway at its next boot.

**An activation that does not finish leaves the gateway off** (the owner's
condition of 2026-11-25). Before `GATEWAYD_ENABLE=1` is written, the activation
is recorded in `$POCKETOS_STATE_DIR/companion/activating` (mode 0600: the boot's
`boot_id` and the change's process group), and the record is removed only once
gatewayd answered, or the switch is back at 0. The change runs in its own
process group and dies with sysd (`PR_SET_PDEATHSIG`). When it ends any other
way (its 90 s limit, killed, a rollback that could not be written), and when
sysd starts and finds a record (sysd killed or restarted half way, the unit
restarted or lost power): the record's process group is ended if it is of this
boot, `GATEWAYD_ENABLE=0` is written at once, and a change with `action`
`recover` runs `S70gatewayd stop` and reports `activation_interrupted`. The
record goes once 0 is written; a record whose 0 cannot be written stays, and is
tried again at sysd's next start. `S70gatewayd start` starts nothing while a
record names another boot, or a process group that is gone, so a boot after a
power cut does not start the gateway, whether sysd or the init script runs
first. Switching it on again is a new activation.

The gateway's own state (`$POCKETOS_STATE_DIR/gatewayd`: the unit's key and
the paired phones) is never touched: off and on again, it is the same unit to
every phone.

#### companion.set_password

Params `{"password": "..."}` and nothing else: 8 to 64 printable ASCII
characters (code 2, `invalid_password`, otherwise). Refused with code 3 when SSH
cannot be judged (`ssh_unknown`), or when root's `/etc/passwd` field is not
`x`: the password is not kept in `/etc/shadow` (`password_layout`). Otherwise
it replies `{"state": "running"}` and the change runs in a child. SSH is
hardened first. The password is then hashed with libxcrypt as SHA-512 crypt
(`$6$`, a 16-character salt from `getrandom`). Root's field in `/etc/shadow`
is replaced under `lckpwdf()`: temp file, fsync, rename, directory fsync, mode
0600, every other line and field kept. Last, gatewayd's own gate must read it
back as set (`password_failed` otherwise). The password is never logged.
pocketipc wipes the request's bytes; sysd wipes its copy when the child is
started; the child hashes it first and wipes it before it hardens SSH. No
current password is asked for: whoever has the unit's unlocked
screen is root already (Terminal).

Errors carry `"<word>: <sentence>"`, the word for a program (Settings turns it
into its own words) and the sentence for a person at `doors call`:
`not_installed`, `password_required`, `ssh_unknown`, `ssh_failed`,
`write_failed`, `defaults_unsupported`, `start_failed`, `no_answer`,
`stop_failed`, `busy`, `timed_out`, `invalid_password`, `password_layout`,
`password_failed`, `activation_interrupted`. A change that runs
reports the same words in `companion.status`.

### Trust model

There is no authorization layer in v0, and the socket permissions are the
whole of it. `sysd.sock` is mode 0660 in a runtime directory that is 0770, and
every PocketOS process on this image runs as root. **Anything that can open
the sysd socket is already root-equivalent on this machine** and could have
run `/sbin/reboot` for itself; `system.reboot` gives it no capability it did
not have. That is why these methods carry no token, no caller check and no
confirmation.

This is a statement about the image as it is, not a claim that it is the end
state. The moment PocketOS runs a service as anything other than root, or
exposes pocketipc beyond the local filesystem, this stops being sufficient and
the methods that change the machine will need a real answer.

## Errors

| Code | Meaning |
| --- | --- |
| 1 | `POCKETIPC_ERR_UNKNOWN_METHOD`: no such method |
| 2 | `POCKETIPC_ERR_INVALID_PARAMS`: the request carried no `method`, or one that is not a string, or parameters on `system.reboot` / `system.poweroff` / `system.crashes` / `storage.eject`, which take none, or a bad `system.logs` parameter; `companion.set_enabled` or `companion.set_password` with anything but its one member, or a password outside the rules |
| 3 | `POCKETIPC_ERR_POLICY`: `storage.eject` with no USB drive mounted; `radio_setup.start` without `antenna_confirmed`, or on a unit already set up; `companion.set_enabled {enabled: true}` without gatewayd or a password, or with SSH that cannot be judged; `companion.set_password` with SSH that cannot be judged or a passwd layout it does not write |
| 4 | `POCKETIPC_ERR_BACKEND`: the eject could not be started |
| 5 | `POCKETIPC_ERR_BUSY`: a power action is already pending, or an eject, a storage expansion, a radio setup or a Companion change is running |

`system.info` and `system.status` take no parameters and ignore any that are
sent. `system.reboot` and `system.poweroff` take none and refuse any, because
they act on the machine.

A frame that is not valid JSON, or a request that is not a JSON object, is a
protocol violation rather than an error response: the connection is closed and
the service stays up (`tests/sysd_test.sh`).

## Clients

- `pos system status` prints `system.status`.
- `pos call <service> <method> [key=value ...]` calls any pocketipc method
  (`pos call sysd system.info`); numbers, `true` and `false` are typed, the
  rest are strings. A developer tool: it invokes methods without knowing what
  they are, so a service's own parameter checks are the only guard.
- `pos system info` deliberately does not go through sysd. It reads `/proc`,
  `/sys` and the release file itself so that it still answers when sysd is
  not running, which is exactly when someone is looking. The two therefore
  report the same facts from two callers of one reader
  (`pocketos_release_read()` in `core/pocketpaths.c`); `system.info` is the
  contract, `pos system info` is the offline path.
- The shell consumes `system.status` through `shell_ipc_call_timeout` with
  the UI deadline, like `radio.status` (a later release).

## Test hooks

The fake root is a build option, not an environment switch. An object
compiled with `-DPOCKETSYS_TEST_HOOKS=1` prefixes `$POCKETSYS_ROOT` to every
absolute path `core/pocketsys` reads, so `tests/pocketsys_test.c` runs
against a fake `/proc`, `/sys` and `/etc`. Only that test object is compiled
with it (Makefile, `tests/pocketsys_hooks.o`). **`sysd` is not, and cannot be
redirected by its environment**: a service whose whole job is to report what
the machine is must not be able to report something else because someone set
a variable. `tests/sysd_test.sh` starts a `sysd` with `POCKETSYS_ROOT` set
and checks that it ignores it.

What the fake root does not cover, in the test build either: `uname()`,
`sysconf()`, `time()` and the `SIOCGIFADDR` ioctl behind `ipv4` all answer
for the running kernel, and `statvfs` reports the host filesystem behind the
faked path. So `kernel`, `machine`, `hostname`, `cpus`, `clock_set` and
`ipv4` are host facts under the harness, and their failure branches are not
covered by it. `network[].ipv4` is null for an interface the running kernel
does not have, which is what the test asserts on.

`POCKETOS_RUNTIME_DIR` (pocketpaths.h) places the supervisor files. It is a
production override, not a test hook, and stays one.

## Not in v0

Service restart through the API, events (a status subscription), per-process
CPU, network configuration of any kind, and any authorization beyond the
socket permissions (see Trust model). Reboot, power-off and the supervisor
state file arrived in v0.0.7 and are documented above.
