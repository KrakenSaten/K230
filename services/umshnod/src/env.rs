//! What UMSHNO's device session needs of the board it runs on: where the
//! saved settings and the device identity are kept, the device lists in the
//! chat store, the wall clock, and what a reboot or a factory reset does.
//!
//! Adapted from UMSHNO's `firmware/host-communicator/src/board/env.rs`
//! (MIT OR Apache-2.0). On Doors there is no LAN bearer (the radio is
//! radiod), and the service is the device: a reboot runs the executable
//! again in place, and the supervisor sees the same process.
//!
//! Copyright (c) 2026 PocketOS authors.
//! SPDX-License-Identifier: Apache-2.0

use std::path::PathBuf;

use umsh_journal_store::proto::StoredIdentity;
use umsh_ulcp::Status;
use umsh_ulcp_device::IdentityForm;
use umsh_ulcp_runtime::device_node;
use umsh_ulcp_runtime::driver::{self, DevDomainSnapshot, LanBearerSettings, PublishEvent};
use umsh_ulcp_simdev::host::HostPlatform;
use umsh_ulcp_simdev::soft::SoftPlatform as _;

use crate::device::Node;

/// Set in the environment of a process a reboot started, so that it boots
/// as a software reset rather than a power-on.
pub const REBOOTED: &str = "UMSHNOD_REBOOTED";

pub struct DoorsEnv {
    pub dir: PathBuf,
    pub files: HostPlatform,
    pub counters: PathBuf,
    pub chats: &'static Node,
}

impl DoorsEnv {
    fn restart(&self) -> ! {
        use std::os::unix::process::CommandExt as _;
        let error = std::process::Command::new(std::env::current_exe().unwrap_or_default())
            .args(std::env::args_os().skip(1))
            .env(REBOOTED, "1")
            .exec();
        crate::log::error(format_args!("restarting: {error}"));
        std::process::exit(1)
    }
}

impl driver::DeviceEnv for DoorsEnv {
    async fn persist_snapshot(&mut self, bytes: &[u8]) -> Result<(), ()> {
        let kept = self.files.store_snapshot(Some(bytes));
        crate::device::sync_dir(&self.dir);
        kept
    }

    async fn clear_snapshot(&mut self) -> Result<(), ()> {
        self.files.store_snapshot(None)
    }

    async fn persist_identity(&mut self, bytes: &[u8]) -> Result<(), ()> {
        let kept = match driver::stored_device_identity(Some(bytes)) {
            StoredIdentity::Keys { secret, .. } => self.files.store_identity(Some(&secret)),
            _ => Err(()),
        };
        crate::device::sync_dir(&self.dir);
        kept
    }

    async fn clear_identity(&mut self) -> Result<(), ()> {
        self.files.store_identity(None)
    }

    async fn clear_counters(&mut self) {
        let _ = std::fs::remove_dir_all(&self.counters);
    }

    async fn persist_lists(&mut self, record: Option<&[u8]>) -> Result<(), ()> {
        self.chats.keep_device_lists(record).map_err(|_| ())
    }

    fn fill_secret(&mut self, secret: &mut [u8; 32]) -> Result<(), ()> {
        *secret = self.files.generate_secret();
        Ok(())
    }

    async fn read_time(&mut self) -> Option<u32> {
        umsh_hal::wall_clock::now()
    }

    async fn apply_time(&mut self, epoch: Option<u32>) {
        match epoch {
            Some(seconds) => {
                umsh_hal::wall_clock::set_manual(seconds);
            }
            None => umsh_hal::wall_clock::clear(),
        }
    }

    async fn publish_event(&mut self) -> PublishEvent {
        // No LAN bearer: nothing to publish, ever.
        std::future::pending().await
    }

    async fn sign_identity(&mut self, out: &mut [u8], form: IdentityForm) -> Option<usize> {
        device_node::sign_identity_blob(out, form).await
    }

    async fn apply_pairing_pin(&mut self, _pin: Option<u32>) -> bool {
        false
    }

    fn apply_lan_bearer(&mut self, _settings: LanBearerSettings<'_>) {}

    async fn factory_reset(&mut self) -> ! {
        // Nothing in this service asks for one: no remote administration
        // runs here, and the mesh API has no factory reset. Should the
        // session ask anyway, the device's state is left as it is: a reset
        // nobody here chose must not erase an identity.
        crate::log::error(format_args!(
            "a factory reset was asked for and refused; restarting with the state kept"
        ));
        device_node::quiesce_for_reboot().await;
        self.restart()
    }

    async fn reboot(&mut self) -> ! {
        device_node::quiesce_for_reboot().await;
        crate::log::info(format_args!("reboot: restarting in place"));
        self.restart()
    }

    fn set_advertising_allowed(&mut self, _allowed: bool) {}

    async fn publish_device_name(&mut self, name: &str) {
        device_node::set_device_name(name.as_bytes());
    }

    fn publish_dev_domain(&mut self, snapshot: DevDomainSnapshot) {
        umsh_hal::wall_clock::set_tz_rule(snapshot.tz_rule);
        umsh_hal::wall_clock::set_hour24(snapshot.time_24h);
        device_node::publish_snapshot(snapshot);
    }

    fn trace(&mut self, args: core::fmt::Arguments<'_>) {
        umsh_ulcp_runtime::log::debug_log(args);
    }
}

/// How the process came to be running.
pub fn boot_reason() -> Status {
    if std::env::var_os(REBOOTED).is_some() {
        Status::RESET_SOFTWARE
    } else {
        Status::RESET_POWER_ON
    }
}
