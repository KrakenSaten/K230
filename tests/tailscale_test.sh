#!/bin/bash
# The doors-tailscale package (ADR-021): S75tailscaled, tailscaled-run and
# doors-tailscale in a fake root with the real pos-supervise. The daemon, the
# CLI, sshd, netstat, telnetd's init script and the clock are stand-ins.
#
# As in initscript_test.sh, the scripts are copied with their absolute paths
# rewritten, and the rewrite itself is checked.
#
# Copyright (c) 2026 Doors authors.
# SPDX-License-Identifier: Apache-2.0
set -u
cd "$(dirname "$0")/.." || exit 1
SRC=services/tailscale
failed=0
check() { if [ "$2" = 1 ]; then echo "ok   $1"; else echo "FAIL $1"; failed=$((failed + 1)); fi; }
t() { if "$@"; then echo 1; else echo 0; fi; }
has() { case "$1" in *"$2"*) return 0 ;; esac; return 1; }

ROOT=$(mktemp -d)
S75="$ROOT/etc/init.d/S75tailscaled"
cleanup() {
    [ -x "$S75" ] && "$S75" stop >/dev/null 2>&1
    [ -s "$ROOT/telnetd.real" ] && kill "$(cat "$ROOT/telnetd.real")" 2>/dev/null
    rm -rf "$ROOT"
}
trap cleanup EXIT
mkdir -p "$ROOT"/{bin,etc/init.d,etc/default,usr/bin,usr/sbin,var/run,var/lib/pocketos,run/pocketos,opt/doors-tailscale}

rewrite() { # <source> <destination>
    sed -E "/^#!/!s#(^|[[:space:]=\"'])/(etc|usr|var|run|opt)/#\1$ROOT/\2/#g" "$1" > "$2"
    chmod 0755 "$2"
}
rewrite "$SRC/S75tailscaled" "$S75"
rewrite "$SRC/tailscaled-run" "$ROOT/opt/doors-tailscale/tailscaled-run"
rewrite "$SRC/doors-tailscale" "$ROOT/usr/bin/doors-tailscale"
CTL="$ROOT/usr/bin/doors-tailscale"
leaked=$(grep -hvE '^[[:space:]]*(#|echo)' "$S75" "$ROOT/opt/doors-tailscale/tailscaled-run" "$CTL" |
    grep -E '(^|[^A-Za-z0-9_/.-])/(etc|usr|var|run|opt)/' | grep -v "$ROOT")
check "path rewrite left no system path behind" "$(t [ -z "$leaked" ])"
[ -n "$leaked" ] && echo "$leaked"
cp tools/supervise/pos-supervise "$ROOT/usr/bin/pos-supervise"; chmod 0755 "$ROOT/usr/bin/pos-supervise"
export POCKETOS_RUNTIME_DIR="$ROOT/run/pocketos" PATH="$ROOT/bin:$PATH"

# ---- stand-ins ----------------------------------------------------------------
cat > "$ROOT/opt/doors-tailscale/tailscaled" <<EOS
#!/bin/sh
echo "\$*" > "$ROOT/daemon.args"
echo "\$HOME \$TS_LOGS_DIR" > "$ROOT/daemon.env"
echo \$\$ > "$ROOT/daemon.pid"
trap 'exit 0' TERM
while :; do sleep 0.1; done
EOS
cat > "$ROOT/opt/doors-tailscale/tailscale" <<EOS
#!/bin/sh
echo "\$*" >> "$ROOT/cli.args"
case "\$*" in *"ip -4") [ -s "$ROOT/tailnet.ip" ] && cat "$ROOT/tailnet.ip" || exit 1 ;; esac
EOS
cat > "$ROOT/usr/sbin/sshd" <<EOS
#!/bin/sh
cat "$ROOT/sshd.answer" 2>/dev/null
EOS
cat > "$ROOT/bin/netstat" <<EOS
#!/bin/sh
echo "Active Internet connections (only servers)"
echo "Proto Recv-Q Send-Q Local Address           Foreign Address         State"
cat "$ROOT/listeners"
[ -s "$ROOT/var/run/telnetd.pid" ] && echo "tcp        0      0 127.0.0.1:23            0.0.0.0:*               LISTEN"
exit 0
EOS
cat > "$ROOT/etc/init.d/S50telnet" <<EOS
#!/bin/sh
[ "\$1" = stop ] && kill "\$(cat "$ROOT/var/run/telnetd.pid")" && rm -f "$ROOT/var/run/telnetd.pid"
EOS
REAL_DATE=$(command -v date)
cat > "$ROOT/bin/date" <<EOS
#!/bin/sh
[ "\$1" = +%Y ] && [ -s "$ROOT/year" ] && { cat "$ROOT/year"; exit 0; }
exec $REAL_DATE "\$@"
EOS
chmod 0755 "$ROOT"/opt/doors-tailscale/* "$ROOT/usr/sbin/sshd" "$ROOT"/bin/* "$ROOT/etc/init.d/S50telnet"
good_unit() {
    echo "permitrootlogin without-password" > "$ROOT/sshd.answer"
    {
        echo "tcp        0      0 192.168.1.20:47231      0.0.0.0:*               LISTEN"
        echo "tcp        0      0 0.0.0.0:22              0.0.0.0:*               LISTEN"
        echo "tcp        0      0 :::22                   :::*                    LISTEN"
    } > "$ROOT/listeners"
    echo 2026 > "$ROOT/year"
    rm -f "$ROOT/daemon.args" "$ROOT/daemon.pid"
}
wait_for() { n=0; while [ ! -s "$1" ] && [ $n -lt 80 ]; do sleep 0.1; n=$((n + 1)); done; [ -s "$1" ]; }
daemon_up() { wait_for "$ROOT/daemon.pid" && kill -0 "$(cat "$ROOT/daemon.pid")" 2>/dev/null; }
SWITCH="$ROOT/etc/default/tailscaled"

# ---- off by default -------------------------------------------------------------
good_unit
out=$("$S75" start 2>&1); rc=$?
check "off by default: says so, exits 0, starts nothing" \
    "$(t [ "$rc" = 0 -a "$(t has "$out" "disabled (set TAILSCALED_ENABLE=1")" = 1 -a ! -e "$ROOT/daemon.args" ])"
sleep 100 & echo $! > "$ROOT/var/run/telnetd.pid"; cp "$ROOT/var/run/telnetd.pid" "$ROOT/telnetd.real"
"$S75" start >/dev/null 2>&1
check "off: telnetd is left alone" "$(t [ -s "$ROOT/var/run/telnetd.pid" ])"

# ---- on -------------------------------------------------------------------------
echo "# kept" > "$SWITCH"
out=$("$CTL" enable 2>&1); rc=$?
check "enable starts it and keeps the file's other lines" \
    "$(t [ "$rc" = 0 -a "$(t has "$out" OK)" = 1 -a "$(cat "$SWITCH")" = "$(printf '# kept\nTAILSCALED_ENABLE=1')" ])"
check "telnetd is stopped before the start" "$(t [ ! -e "$ROOT/var/run/telnetd.pid" ])"
check "the daemon runs" "$(t daemon_up)"
args=$(cat "$ROOT/daemon.args" 2>/dev/null)
check "userspace networking, own state and socket, no log upload" \
    "$(t [ "$args" = "--tun=userspace-networking --statedir=$ROOT/var/lib/pocketos/tailscale --socket=$ROOT/run/doors-tailscale/tailscaled.sock --no-logs-no-support" ])"
check "everything it keeps goes into its state folder" \
    "$(t [ "$(cat "$ROOT/daemon.env")" = "$ROOT/var/lib/pocketos/tailscale $ROOT/var/lib/pocketos/tailscale" ])"
check "the state folder is 0700" "$(t [ "$(stat -c %a "$ROOT/var/lib/pocketos/tailscale")" = 700 ])"
check "the log is readable by root alone" \
    "$(t [ "$(stat -c %a "$ROOT/var/lib/pocketos/log/tailscaled.stdio.log")" = 600 ])"
check "the pid on record is the daemon's own" \
    "$(t [ "$(cat "$ROOT/run/pocketos/tailscaled.pid")" = "$(cat "$ROOT/daemon.pid")" ])"
check "a second start changes nothing" "$(t has "$("$S75" start 2>&1)" "already running")"
first=$(cat "$ROOT/daemon.pid"); rm "$ROOT/daemon.pid"
kill -KILL "$first"
check "the supervisor starts it again after a crash" "$(t daemon_up)"
first=$(cat "$ROOT/daemon.pid"); rm "$ROOT/daemon.pid"
"$S75" restart >/dev/null 2>&1
check "restart gives a new daemon and ends the old" \
    "$(t [ "$(t daemon_up)" = 1 -a "$(cat "$ROOT/daemon.pid")" != "$first" -a ! -d "/proc/$first" ])"
last=$(cat "$ROOT/daemon.pid"); sup=$(cat "$ROOT/var/run/tailscaled-supervise.pid")
out=$("$CTL" disable 2>&1); rc=$?
check "disable stops daemon and supervisor and turns the switch off" \
    "$(t [ "$rc" = 0 -a "$(t has "$out" OK)" = 1 -a ! -d "/proc/$last" -a ! -d "/proc/$sup" -a "$(grep -c '^TAILSCALED_ENABLE=0$' "$SWITCH")" = 1 ])"
check "stop when stopped is safe" "$(t has "$("$S75" stop 2>&1)" "not running")"

# ---- the address for Companion (ADR-019 amendment 4) ------------------------------
IP4="$ROOT/run/doors-tailscale/ip4"
good_unit; echo 100.101.102.103 > "$ROOT/tailnet.ip"
mkdir -p "$ROOT/run/doors-tailscale"; echo 100.64.0.9 > "$IP4"
echo "tcp        0      0 127.0.0.1:47231         0.0.0.0:*               LISTEN" >> "$ROOT/listeners"
out=$("$CTL" enable 2>&1); rc=$?
check "gatewayd's own loopback listener does not stop it" "$(t [ "$rc" = 0 ])"
daemon_up
check "an address left from before is gone at the start" "$(t [ "$(cat "$IP4" 2>/dev/null)" != 100.64.0.9 ])"
n=0; while [ ! -s "$IP4" ] && [ $n -lt 150 ]; do sleep 0.1; n=$((n + 1)); done
check "signed in: the unit's address is written for gatewayd" "$(t [ "$(cat "$IP4" 2>/dev/null)" = 100.101.102.103 ])"
check "and only root may write it" "$(t [ "$(stat -c %a "$IP4" 2>/dev/null)" = 600 ])"
"$CTL" logout >/dev/null 2>&1
check "logout takes it away" "$(t [ ! -e "$IP4" ])"
echo 100.101.102.103 > "$IP4"
"$CTL" disable >/dev/null 2>&1
check "and so does disable" "$(t [ ! -e "$IP4" ])"
rm -f "$ROOT/tailnet.ip"

# ---- refusals -------------------------------------------------------------------
refused() { # <label> <text expected>
    out=$("$CTL" enable 2>&1); rc=$?
    sleep 0.3
    check "$1" "$(t [ "$rc" != 0 -a "$(t has "$out" "REFUSED")" = 1 -a "$(t has "$out" "$2")" = 1 -a ! -e "$ROOT/daemon.args" ])"
    check "  and the switch is off again" "$(t grep -q '^TAILSCALED_ENABLE=0$' "$SWITCH")"
}
good_unit; echo "permitrootlogin yes" > "$ROOT/sshd.answer"
refused "refused while root can log in by password" "sshd lets root in by password"
good_unit; : > "$ROOT/sshd.answer"
refused "refused when sshd's settings cannot be read" "cannot be ruled out"
for l in 127.0.0.1:8080 0.0.0.0:8080 :::8080 ::1:8080 ::ffff:127.0.0.1:8080; do
    good_unit; echo "tcp        0      0 $l          0.0.0.0:*               LISTEN" >> "$ROOT/listeners"
    refused "refused with a listener on $l, named" "$l"
done
good_unit; echo "TAILSCALED_ENABLE=1" > "$SWITCH"; mv "$ROOT/opt/doors-tailscale/tailscaled-run" "$ROOT/run.away"
out=$("$S75" start 2>&1); rc=$?
check "enabled but not installed: fails and says so" "$(t [ "$rc" != 0 -a "$(t has "$out" "not installed")" = 1 ])"
mv "$ROOT/run.away" "$ROOT/opt/doors-tailscale/tailscaled-run"

# ---- the clock ------------------------------------------------------------------
good_unit; echo 1970 > "$ROOT/year"
t0=$SECONDS; "$S75" start >/dev/null 2>&1; took=$((SECONDS - t0))
sleep 1
check "a clock in 1970 does not hold up the boot, and nothing runs yet" "$(t [ "$took" -le 3 -a ! -e "$ROOT/daemon.args" ])"
echo 2026 > "$ROOT/year"
check "it starts once the clock is set" "$(t daemon_up)"
"$S75" stop >/dev/null 2>&1
good_unit; echo 1970 > "$ROOT/year"; "$S75" start >/dev/null 2>&1; sleep 0.5
check "it can be stopped while it waits for the clock" "$(t has "$("$S75" stop 2>&1)" "OK")"

# ---- the command line --------------------------------------------------------------
good_unit; rm -f "$ROOT/cli.args"
mkdir -p "$ROOT/run/doors-tailscale"
python3 -c 'import socket,sys; socket.socket(socket.AF_UNIX).bind(sys.argv[1])' "$ROOT/run/doors-tailscale/tailscaled.sock"
"$CTL" login my-unit >/dev/null 2>&1
check "login fixes the settings and turns self-update off" \
    "$(t [ "$(grep -c -- 'up --hostname=my-unit --accept-dns=false --accept-routes=false --ssh=false$' "$ROOT/cli.args")" = 1 -a "$(grep -c -- 'set --auto-update=false$' "$ROOT/cli.args")" = 1 ])"

# ---- what must stay out ------------------------------------------------------------
check "no route, exit node, Tailscale SSH or auth key is ever asked for" \
    "$(t [ -z "$(cat $SRC/S75tailscaled $SRC/tailscaled-run $SRC/doors-tailscale $SRC/INSTALL.sh | grep -iE 'advertise|exit-node|--ssh(=true|[^=])|accept-(routes|dns)(=true|[^=])|auth-?key')" ])"
check "the archive is pinned by version and sha256, and checked" \
    "$(t [ "$(grep -cE '^(VERSION=[0-9.]+|TGZ_SHA256=[0-9a-f]{64})$' platforms/k230/scripts/build_tailscale_pkg.sh)" = 2 -a "$(grep -c 'sha256sum -c -' platforms/k230/scripts/build_tailscale_pkg.sh)" = 1 ])"
ver=$(sed -n 's/^VERSION=//p' platforms/k230/scripts/build_tailscale_pkg.sh)
check "the notices are for that version" "$(t grep -q "^tailscale.com@v$ver (LICENSE)" $SRC/THIRD_PARTY_NOTICES.txt)"
check "no deploy carries it" "$(t [ -z "$(grep -il tailscale platforms/k230/scripts/deploy.sh platforms/k230/scripts/deploy_unit.sh)" ])"

if [ "$failed" -ne 0 ]; then echo "tailscale_test: $failed FAILED"; exit 1; fi
echo "tailscale_test: all passed"
