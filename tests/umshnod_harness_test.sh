#!/bin/bash
# Two whole umshnod processes over a mock air: see tests/umshnod_harness.py.
#
# umshnod is a Rust service built on its own (services/umshnod, ADR-020); this
# test needs a host build of it:
#
#   cargo build --manifest-path services/umshnod/Cargo.toml
#
# and is skipped, saying so, when there is none and UMSHNOD is not given.
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
set -u

UMSHNOD=${UMSHNOD:-services/umshnod/target/debug/umshnod}
if [ ! -x "$UMSHNOD" ]; then
    echo "SKIP umshnod is not built ($UMSHNOD); cargo build --manifest-path services/umshnod/Cargo.toml"
    exit 0
fi
TMP=$(mktemp -d)
cleanup() {
    pkill -f "$TMP" 2>/dev/null
    rm -rf "$TMP"
}
trap cleanup EXIT
python3 "$(dirname "$0")/umshnod_harness.py" "$(readlink -f "$UMSHNOD")" "$TMP"
