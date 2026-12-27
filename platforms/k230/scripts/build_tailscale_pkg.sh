#!/usr/bin/env bash
# Build the doors-tailscale package (ADR-021, docs/services/TAILSCALE.md): the
# official static Tailscale for riscv64, pinned, with Doors' init script. It
# is installed by hand on a unit and is never part of an image.
#
#   platforms/k230/scripts/build_tailscale_pkg.sh [OUT_DIR]
#
# Writes OUT_DIR/doors-tailscale-<version>.tar.gz and its .sha256 (default
# out/tailscale). To update: change VERSION and TGZ_SHA256 (the hash is at the
# archive's URL with .sha256 appended), run tools/legal/gen_tailscale_notices.sh
# and read https://tailscale.com/security-bulletins first.
#
# Copyright (c) 2026 Doors authors.
# SPDX-License-Identifier: Apache-2.0
set -euo pipefail

VERSION=1.106.6
TGZ_SHA256=7412ded7d6a69540fd677395d421c843413c5d1d498005ff07a6608c2057e61a

REPO=$(cd "$(dirname "$0")/../../.." && pwd)
SRC="$REPO/services/tailscale"
OUT="${1:-$REPO/out/tailscale}"
TGZ="tailscale_${VERSION}_riscv64.tgz"
PKG="doors-tailscale-$VERSION"

grep -q "^Tailscale v$VERSION " "$SRC/THIRD_PARTY_NOTICES.txt" ||
	{ echo "the notices are not for $VERSION: run tools/legal/gen_tailscale_notices.sh" >&2; exit 1; }

mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
[ -f "$OUT/$TGZ" ] || { curl -sSfL -o "$OUT/$TGZ.part" "https://pkgs.tailscale.com/stable/$TGZ" && mv "$OUT/$TGZ.part" "$OUT/$TGZ"; }
echo "$TGZ_SHA256  $OUT/$TGZ" | sha256sum -c - ||
	{ echo "$TGZ is not the pinned archive" >&2; exit 1; }

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
mkdir "$TMP/$PKG"
tar -xzf "$OUT/$TGZ" -C "$TMP/$PKG" --strip-components=1 "${TGZ%.tgz}/tailscale" "${TGZ%.tgz}/tailscaled"
cp "$SRC"/{S75tailscaled,tailscaled-run,doors-tailscale,measure.sh,INSTALL.sh,REMOVE.sh,THIRD_PARTY_NOTICES.txt} "$TMP/$PKG/"
echo "$VERSION" > "$TMP/$PKG/VERSION"
(cd "$TMP/$PKG" && sha256sum -- * | sed 's/ \*/  /' > "$TMP/SUMS" && mv "$TMP/SUMS" SHA256SUMS)
# One mode for all: INSTALL.sh is run with sh and sets the modes that matter.
tar -C "$TMP" --sort=name --owner=0 --group=0 --numeric-owner --mode=0755 \
	--mtime='2026-01-01 00:00Z' -cf - "$PKG" | gzip -n -9 > "$OUT/$PKG.tar.gz"
(cd "$OUT" && sha256sum "$PKG.tar.gz" | sed 's/ \*/  /' > "$PKG.tar.gz.sha256" && cat "$PKG.tar.gz.sha256" && ls -l "$PKG.tar.gz")
