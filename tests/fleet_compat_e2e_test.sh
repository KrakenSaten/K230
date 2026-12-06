#!/bin/bash
# Copyright (c) 2026 Doors authors. SPDX-License-Identifier: Apache-2.0
# Fleet 2.0 against another build of Fleet over the local network, end to end:
# see tests/fleet_compat_e2e.py. Not part of make test - it needs peerd
# (libsodium), a second tree built at another commit, and a few minutes.
#
#   OTHER_PLAYER=<master tree>/tests/fleet_lan_player \
#   FLEET_APP_TEST=<host build>/fleet_app_test \
#       bash tests/fleet_compat_e2e_test.sh
#
# No hardware, and nothing here reaches any network outside itself.
set -u
cd "$(dirname "$0")/.." || exit 1
PEERD=${PEERD:-services/peerd/peerd}
OTHER_PLAYER=${OTHER_PLAYER:?set OTHER_PLAYER to fleet_lan_player built from the other tree}
FLEET_APP_TEST=${FLEET_APP_TEST:?set FLEET_APP_TEST to the fleet_app_test of this tree}
for bin in "$PEERD" "$OTHER_PLAYER" "$FLEET_APP_TEST"; do
    [ -x "$bin" ] || { echo "FAIL $bin is not built"; exit 1; }
done
NS="unshare -Urnm --pid --fork --kill-child --mount-proc"
$NS true 2>/dev/null || { echo "FAIL this host does not allow unprivileged user namespaces"; exit 1; }
TMP=$(mktemp -d) || exit 1
$NS python3 tests/fleet_compat_e2e.py "$PEERD" "$OTHER_PLAYER" "$FLEET_APP_TEST" "$TMP"
rc=$?
if [ -n "${FLEET_COMPAT_KEEP:-}" ]; then mkdir -p "$FLEET_COMPAT_KEEP" && cp -r "$TMP"/. "$FLEET_COMPAT_KEEP"/; fi
rm -rf "$TMP"
exit $rc
