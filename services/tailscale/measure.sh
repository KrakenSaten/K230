#!/bin/sh
# measure.sh run [interval s, default 60] [duration s, default 86400]
# measure.sh summary [csv]
# One CSV line per sample. No names, addresses or keys are recorded.
# Unattended for 24 h:  setsid ./measure.sh run >/dev/null 2>&1 </dev/null &
#
# Copyright (c) 2026 Doors authors.
# SPDX-License-Identifier: Apache-2.0
SOCK=/run/doors-tailscale/tailscaled.sock
PIDFILE=/run/pocketos/tailscaled.pid
CSV=${CSV:-/var/lib/pocketos/log/tailscaled-measure.csv}
umask 077

sample() {
	_p=""; _rss=0; _hwm=0; _cpu=0; _state=down; _direct=0; _relay=0
	[ -s "$PIDFILE" ] && _p=$(cat "$PIDFILE")
	if [ -n "$_p" ] && [ -r "/proc/$_p/status" ]; then
		_rss=$(awk '/^VmRSS:/ {print $2}' "/proc/$_p/status")
		_hwm=$(awk '/^VmHWM:/ {print $2}' "/proc/$_p/status")
		_cpu=$(awk '{sub(/^.*\) /, ""); print $12 + $13}' "/proc/$_p/stat")
		_j=$(curl -s -m 5 --unix-socket "$SOCK" http://local-tailscaled.sock/localapi/v0/status | tr -d ' \t\n')
		_state=$(echo "$_j" | sed -n 's/.*"BackendState":"\([A-Za-z]*\)".*/\1/p')
		# Active peers, by path: a CurAddr is direct, none is DERP.
		_paths=$(echo "$_j" | sed 's/"PublicKey"/\n&/g' | grep '"Active":true')
		_direct=$(echo "$_paths" | grep -c '"CurAddr":"[^"]')
		_relay=$(echo "$_paths" | grep -c '"CurAddr":""')
	fi
	_mem=$(awk '/^MemAvailable:/ {print $2}' /proc/meminfo)
	_st=$(awk '/^cpu / {t = 0; for (i = 2; i <= 9; i++) t += $i; print t "," $5 + $6}' /proc/stat)
	_t=$(cat /sys/class/thermal/thermal_zone0/temp 2>/dev/null)
	_w=$(cat /sys/class/net/wlan0/operstate 2>/dev/null)
	echo "$(date +%s),${_p:-0},$_rss,$_hwm,$_cpu,$_mem,$_st,${_t:-0},$_w,${_state:-unknown},$_direct,$_relay"
}

case "$1" in
run)
	_i=${2:-60}; _end=$(($(cut -d. -f1 /proc/uptime) + ${3:-86400}))
	[ -f "$CSV" ] || echo "epoch,pid,rss_kb,hwm_kb,cpu_ticks,memavailable_kb,total_ticks,idle_ticks,temp,wlan0,state,active_direct,active_relay" > "$CSV"
	sample >> "$CSV"
	while [ "$(cut -d. -f1 /proc/uptime)" -lt "$_end" ]; do sleep "$_i"; sample >> "$CSV"; done ;;
summary)
	awk -F, 'NR > 1 {
		n++; if (n == 1) { t0 = $1; tot0 = $7; idle0 = $8; rmin = $3; amin = $6 }
		if (n > 1 && $2 == lp && $2 != 0) { dc += $5 - lc; dt += $7 - lt }
		if (n > 1 && $2 != lp) restarts++
		if ($3 < rmin) rmin = $3; if ($3 > rmax) rmax = $3; rs += $3; if ($4 > h) h = $4
		if ($6 < amin) amin = $6; as += $6; if ($9 > tm) tm = $9; if ($11 != "Running") nr++
		lp = $2; lc = $5; lt = $7; idle1 = $8; t1 = $1
	} END {
		if (!n) exit 1
		printf "samples %d over %d s; pid changes %d; samples not Running %d\n", n, t1 - t0, restarts, nr
		printf "tailscaled RSS kB min/avg/max %d/%d/%d, HWM %d\n", rmin, rs / n, rmax, h
		if (dt) printf "tailscaled CPU %.2f %%\n", 100 * dc / dt
		if (lt > tot0) printf "system CPU busy %.2f %%\n", 100 - 100 * (idle1 - idle0) / (lt - tot0)
		printf "MemAvailable kB min/avg %d/%d; max temp %s\n", amin, as / n, tm
	}' "${2:-$CSV}" ;;
*) echo "Usage: $0 run [interval] [duration] | summary [csv]"; exit 1 ;;
esac
