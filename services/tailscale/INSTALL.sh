#!/bin/sh
# Install or upgrade the doors-tailscale package from this folder. It stays
# off unless the unit had it on; its login and switch survive an upgrade.
#
# Copyright (c) 2026 Doors authors.
# SPDX-License-Identifier: Apache-2.0
set -e
K="$(cd "$(dirname "$0")" && pwd)"
DEST=/opt/doors-tailscale
[ "$(id -u)" = 0 ] || { echo "run as root" >&2; exit 1; }
[ "$(uname -m)" = riscv64 ] || { echo "not a riscv64 machine" >&2; exit 1; }
[ -x /usr/bin/pos-supervise ] || { echo "this is not a Doors unit (no pos-supervise)" >&2; exit 1; }
(cd "$K" && sha256sum -c SHA256SUMS >/dev/null) || { echo "the package's checksums differ; nothing changed" >&2; exit 1; }
free=$(df -k / | awk 'END { print $(NF - 2) }')
[ "$free" -gt 163840 ] || { echo "needs 160 MB free on /, has $((free / 1024)) MB; nothing changed" >&2; exit 1; }

rm -rf "$DEST.new"
mkdir -p "$DEST.new"
cp "$K"/tailscale "$K"/tailscaled "$K"/tailscaled-run "$K"/measure.sh "$K"/REMOVE.sh \
	"$K"/THIRD_PARTY_NOTICES.txt "$K"/VERSION "$DEST.new/"
chown -R 0:0 "$DEST.new"
chmod 0755 "$DEST.new" "$DEST.new"/tailscale "$DEST.new"/tailscaled "$DEST.new"/tailscaled-run "$DEST.new"/*.sh
chmod 0644 "$DEST.new"/THIRD_PARTY_NOTICES.txt "$DEST.new"/VERSION
sync

# From here on a lost connection must not leave it half done: installed over
# the tailnet, the stop below ends that connection.
trap '' HUP PIPE
set +e
if [ -x /etc/init.d/S75tailscaled ]; then /etc/init.d/S75tailscaled stop || exit 1; fi
rm -rf "$DEST.old"
[ -d "$DEST" ] && mv "$DEST" "$DEST.old"
mv "$DEST.new" "$DEST" || exit 1
for f in etc/init.d/S75tailscaled usr/bin/doors-tailscale; do
	cp "$K/${f##*/}" "/$f.new" && chown 0:0 "/$f.new" && chmod 0755 "/$f.new" && mv -f "/$f.new" "/$f" || exit 1
done
rm -rf "$DEST.old"
sync
echo "installed: tailscale $(cat $DEST/VERSION)"
/etc/init.d/S75tailscaled start
