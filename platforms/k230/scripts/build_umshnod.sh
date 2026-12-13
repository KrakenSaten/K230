#!/usr/bin/env bash
# Cross-build umshnod, the UMSHNO mesh engine (ADR-020), for the T-Display
# K230: riscv64gc-unknown-linux-gnu, linked with the pinned Xuantie toolchain
# against its glibc, from the UMSHNO revision services/umshnod/Cargo.toml pins
# and the dependency versions Cargo.lock records (--locked).
#
#   platforms/k230/scripts/build_umshnod.sh [OUT_DIR]
#
# Prints, and writes beside the binary in OUT_DIR (default out/umshnod):
#   umshnod             the stripped binary
#   umshnod.sha256      its hash
#   BUILD_INFO.txt      the source commit, UMSHNO revision, rustc and cargo
#                       versions, target and the glibc symbol versions it needs
#
# Then build an image that carries it with
#   POCKETOS_UMSHNOD_BIN=OUT_DIR/umshnod platforms/k230/scripts/apply_to_sdk.sh
# or put it on a unit for a bench run (docs/services/UMSHNOD.md, "On a unit").
#
# Needs: rustup's stable toolchain with the riscv64gc-unknown-linux-gnu target
# (`rustup target add riscv64gc-unknown-linux-gnu`), the Xuantie toolchain at
# XUANTIE_DIR (docs/BUILD_ENVIRONMENT.md), git, and network access to fetch the
# pinned crates on a first build. Run from WSL, in the Linux filesystem for
# speed. The Rust toolchain is the build host's: ADR-020 records the version
# used for each artefact rather than pinning one, and says why.
#
# Copyright (c) 2026 PocketOS authors.
# SPDX-License-Identifier: Apache-2.0
set -euo pipefail

REPO_DIR=$(cd "$(dirname "$0")/../../.." && pwd)
CRATE="${REPO_DIR}/services/umshnod"
OUT="${1:-${REPO_DIR}/out/umshnod}"
TARGET=riscv64gc-unknown-linux-gnu
XUANTIE_DIR=${XUANTIE_DIR:-/opt/toolchain/Xuantie-900-gcc-linux-6.6.0-glibc-x86_64-V3.0.2}
LINKER="${XUANTIE_DIR}/bin/riscv64-unknown-linux-gnu-gcc"
READELF="${XUANTIE_DIR}/bin/riscv64-unknown-linux-gnu-readelf"
OBJDUMP="${XUANTIE_DIR}/bin/riscv64-unknown-linux-gnu-objdump"
CARGO=${CARGO:-cargo}

[ -x "${LINKER}" ] || { echo "ERROR: no Xuantie linker at ${LINKER} (set XUANTIE_DIR)" >&2; exit 1; }
command -v "${CARGO}" >/dev/null || { echo "ERROR: cargo not found" >&2; exit 1; }
rustup target list --installed 2>/dev/null | grep -qx "${TARGET}" ||
    { echo "ERROR: rustup target ${TARGET} is not installed" >&2; exit 1; }

UMSHNO_REV=$(sed -n 's/.*github.com\/KrakenSaten\/UMSHNO", rev = "\([0-9a-f]*\)".*/\1/p' "${CRATE}/Cargo.toml" | sort -u)
[ "$(printf '%s\n' "${UMSHNO_REV}" | wc -l)" = 1 ] && [ -n "${UMSHNO_REV}" ] ||
    { echo "ERROR: Cargo.toml must pin every UMSHNO crate to one revision" >&2; exit 1; }
SRC_COMMIT=$(git -C "${REPO_DIR}" rev-parse HEAD 2>/dev/null || echo unknown)
if [ -n "$(git -C "${REPO_DIR}" status --porcelain -- services/umshnod 2>/dev/null)" ]; then
    SRC_COMMIT="${SRC_COMMIT}-dirty"
fi

mkdir -p "${OUT}"
export CARGO_TARGET_RISCV64GC_UNKNOWN_LINUX_GNU_LINKER="${LINKER}"
export UMSHNOD_UMSHNO_REV="${UMSHNO_REV}"
export UMSHNOD_BUILD="${SRC_COMMIT}"
"${CARGO}" build --manifest-path "${CRATE}/Cargo.toml" --release --locked --target "${TARGET}" \
    --target-dir "${CARGO_TARGET_DIR:-${OUT}/target}"
BIN="${CARGO_TARGET_DIR:-${OUT}/target}/${TARGET}/release/umshnod"
install -m 0755 "${BIN}" "${OUT}/umshnod"
(cd "${OUT}" && sha256sum umshnod > umshnod.sha256)

machine=$("${READELF}" -h "${OUT}/umshnod" | sed -n 's/^ *Machine: *//p')
flags=$("${READELF}" -h "${OUT}/umshnod" | sed -n 's/^ *Flags: *//p')
glibc=$("${OBJDUMP}" -T "${OUT}/umshnod" | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)
needed=$("${READELF}" -d "${OUT}/umshnod" | sed -n 's/.*Shared library: \[\(.*\)\]/\1/p' | tr '\n' ' ')
{
    echo "umshnod=$(sed -n 's/^version = "\(.*\)"/\1/p' "${CRATE}/Cargo.toml" | head -1)"
    echo "source_commit=${SRC_COMMIT}"
    echo "umshno_rev=${UMSHNO_REV}"
    echo "rustc=$(rustc --version)"
    echo "cargo=$("${CARGO}" --version)"
    echo "target=${TARGET}"
    echo "linker=${LINKER}"
    echo "machine=${machine}"
    echo "abi_flags=${flags}"
    echo "glibc_max=${glibc}"
    echo "needed=${needed}"
    echo "bytes=$(stat -c %s "${OUT}/umshnod")"
    echo "sha256=$(cut -d' ' -f1 "${OUT}/umshnod.sha256")"
    echo "built_utc=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
} > "${OUT}/BUILD_INFO.txt"
cat "${OUT}/BUILD_INFO.txt"
