//! The service's log: one line per event on standard error, which the init
//! script keeps in /var/lib/pocketos/log/umshnod.stdio.log, as meshcored's
//! supervisor log is kept. UMSHNO's own debug lines (`debug_log`) come
//! through the same sink only with --verbose: they are chatty, and one of
//! them per received frame is not what a handheld's log is for.
//!
//! Nothing secret is ever written here: no private key, channel key,
//! counter value or message text. Message text is the user's; the log is
//! not where it belongs.
//!
//! Copyright (c) 2026 PocketOS authors.
//! SPDX-License-Identifier: Apache-2.0

use std::fmt::Arguments;
use std::io::Write as _;

fn line(level: &str, args: Arguments) {
    let mut ts = libc::timespec {
        tv_sec: 0,
        tv_nsec: 0,
    };
    // SAFETY: a valid clock id and out pointer.
    unsafe { libc::clock_gettime(libc::CLOCK_MONOTONIC, &mut ts) };
    let mut err = std::io::stderr().lock();
    let _ = writeln!(
        err,
        "[{:>6}.{:03}] umshnod {level}: {args}",
        ts.tv_sec,
        ts.tv_nsec / 1_000_000
    );
}

pub fn info(args: Arguments) {
    line("info", args);
}

pub fn warn(args: Arguments) {
    line("WARN", args);
}

pub fn error(args: Arguments) {
    line("ERROR", args);
}

/// UMSHNO's debug sink, installed with --verbose.
pub fn umsh(args: Arguments) {
    line("umsh", args);
}
