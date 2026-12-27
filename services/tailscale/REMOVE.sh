#!/bin/sh
# Log out, stop, and remove everything the doors-tailscale package and the
# daemon put on the unit: programs, switch, login state and logs.
#
# Copyright (c) 2026 Doors authors.
# SPDX-License-Identifier: Apache-2.0
trap '' HUP PIPE
STATE=/var/lib/pocketos/tailscale
if [ -s "$STATE/tailscaled.state" ]; then
	/usr/bin/doors-tailscale logout 2>/dev/null ||
		echo "WARNING: not logged out; delete this device in Tailscale's admin console" >&2
fi
/etc/init.d/S75tailscaled stop || exit 1
rm -rf "$STATE" /run/doors-tailscale /opt/doors-tailscale
rm -f /etc/default/tailscaled /etc/init.d/S75tailscaled /usr/bin/doors-tailscale \
	/var/lib/pocketos/log/tailscaled.stdio.log /var/lib/pocketos/log/tailscaled.stdio.log.1 \
	/var/lib/pocketos/log/tailscaled-measure.csv /var/lib/pocketos/log/supervise-tailscaled.log \
	/run/pocketos/tailscaled.state /run/pocketos/tailscaled.crashloop
sync
echo "doors-tailscale removed. telnetd comes back at the next boot; sshd's settings and keys are unchanged."
