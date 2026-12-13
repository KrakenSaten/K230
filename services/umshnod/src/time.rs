//! The time driver behind `embassy-time`, which UMSHNO's device node keeps
//! its timers on: ticks counted from the process start on the monotonic
//! clock, and one thread that sleeps until the earliest timer anyone waits
//! on and wakes it.
//!
//! Adapted from UMSHNO's `firmware/host-communicator/src/board/time.rs`
//! (MIT OR Apache-2.0). It lives in the binary, as there, rather than
//! through `embassy-time/std`: that feature would hand a driver to every
//! crate built with this one.
//!
//! Copyright (c) 2026 PocketOS authors.
//! SPDX-License-Identifier: Apache-2.0

use std::sync::{Condvar, Mutex, OnceLock};
use std::task::Waker;
use std::time::{Duration, Instant};

use embassy_time_driver::{Driver, TICK_HZ};
use embassy_time_queue_utils::queue_generic::ConstGenericQueue;

/// More timers than the node ever has armed at once.
const TIMERS: usize = 128;

struct HostTime {
    queue: Mutex<ConstGenericQueue<TIMERS>>,
    alarm: Condvar,
    sleeper: OnceLock<()>,
}

embassy_time_driver::time_driver_impl!(static DRIVER: HostTime = HostTime {
    queue: Mutex::new(ConstGenericQueue::new()),
    alarm: Condvar::new(),
    sleeper: OnceLock::new(),
});

/// When the clock started: the service's start.
fn origin() -> Instant {
    static ORIGIN: OnceLock<Instant> = OnceLock::new();
    *ORIGIN.get_or_init(Instant::now)
}

fn ticks(since: Duration) -> u64 {
    (since.as_nanos() * u128::from(TICK_HZ) / 1_000_000_000) as u64
}

fn duration(ticks: u64) -> Duration {
    Duration::from_nanos((u128::from(ticks) * 1_000_000_000 / u128::from(TICK_HZ)) as u64)
}

impl HostTime {
    fn sleep(&'static self) {
        let mut queue = self.queue.lock().unwrap_or_else(|e| e.into_inner());
        loop {
            let now = self.now();
            let next = queue.next_expiration(now);
            queue = if next == u64::MAX {
                self.alarm.wait(queue).unwrap_or_else(|e| e.into_inner())
            } else {
                self.alarm
                    .wait_timeout(queue, duration(next.saturating_sub(now)))
                    .unwrap_or_else(|e| e.into_inner())
                    .0
            };
        }
    }
}

impl Driver for HostTime {
    fn now(&self) -> u64 {
        ticks(origin().elapsed())
    }

    fn schedule_wake(&self, at: u64, waker: &Waker) {
        DRIVER.sleeper.get_or_init(|| {
            std::thread::Builder::new()
                .name("embassy-time".into())
                .spawn(|| DRIVER.sleep())
                .expect("the time driver's thread");
        });
        if self
            .queue
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .schedule_wake(at, waker)
        {
            self.alarm.notify_one();
        }
    }
}

/// Starts the clock now.
pub fn start() {
    origin();
}

/// Milliseconds on `CLOCK_MONOTONIC`, the clock radiod stamps `mono_ms`
/// with and the one every `*_mono_ms` field of the mesh API is on.
pub fn mono_ms() -> i64 {
    let mut ts = libc::timespec {
        tv_sec: 0,
        tv_nsec: 0,
    };
    // SAFETY: a valid clock id and a valid out pointer.
    unsafe { libc::clock_gettime(libc::CLOCK_MONOTONIC, &mut ts) };
    ts.tv_sec * 1000 + ts.tv_nsec / 1_000_000
}
