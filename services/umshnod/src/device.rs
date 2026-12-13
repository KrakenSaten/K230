//! The UMSHNO device this service is: UMSHNO's own ULCP session driver,
//! radio multiplexer, device node and chat store, wired as UMSHNO's host
//! communicator and its LoRa boards wire them, with radiod as the radio and
//! files in the state directory as the storage.
//!
//! Adapted from UMSHNO's `firmware/host-communicator/src/board/mod.rs`
//! (MIT OR Apache-2.0). What is left out, on purpose:
//!
//! - `advert_loop`: no startup beacon and no periodic advert or beacon. On
//!   Doors this node transmits only what a reader asks for (mesh.send,
//!   mesh.advert) and what the protocol owes a sender (acknowledgements,
//!   answers to identity requests), as meshcored does (docs/api/mesh.md).
//! - `admin_responder`: no remote administration over the mesh.
//! - the window, the LAN bearer and the sound.
//!
//! Copyright (c) 2026 PocketOS authors.
//! SPDX-License-Identifier: Apache-2.0

use std::io;
use std::path::{Path, PathBuf};
use std::sync::atomic::AtomicU32;

use embassy_sync::blocking_mutex::raw::CriticalSectionRawMutex;
use tokio::task::LocalSet;
use umsh::tokio_support::TokioFileCounterStore;
use umsh_communicator::task::{self, Inbox};
use umsh_communicator::{
    ChannelCrypto, Clock, CommunicatorNode, FlashMap, FlashMapStore, Quota, Seeds,
    WellKnownChannels,
};
use umsh_crypto::CryptoEngine;
use umsh_crypto::software::{SoftwareAes, SoftwareIdentity, SoftwareSha256};
use umsh_radio_loraphy::{Channels, DeviceControl};
use umsh_ulcp::profiles::{self, PhyProfile};
use umsh_ulcp::stats::StatsLedger;
use umsh_ulcp_admin::local::driver::DriverPort;
use umsh_ulcp_device::{DutyLedger, LanBearerRole, RadioSettings, SNAPSHOT_MAX, SessionConfig};
use umsh_ulcp_runtime::device_node::{self, NodeHooks};
use umsh_ulcp_runtime::driver::{
    self, DeviceLink, DeviceRuntime, InputChannel, SnapshotControl, TransportChannels,
};
use umsh_ulcp_runtime::radio_mux;
use umsh_ulcp_simdev::host::{HostPlatform, StateLock};
use umsh_ulcp_simdev::soft::SoftPlatform as _;
use umsh_ux_communicator::model::ClockSource;

use crate::env::{DoorsEnv, boot_reason};
use crate::flash::{self, FileFlash};

type Mutex = CriticalSectionRawMutex;
type RadioCh = Channels<Mutex, 4, 2>;
type Session = umsh_ulcp_device::Session<SoftwareAes, SoftwareSha256, 8>;

/// The radio itself, which the multiplexer owns and [`crate::phy`] serves.
pub static REAL_CH: RadioCh = RadioCh::new();
/// The session's share of it; the device node's is `NODE_CH`.
static SESSION_CH: RadioCh = RadioCh::new();
static MUX_CLIENTS: [&RadioCh; 2] = [&SESSION_CH, &device_node::NODE_CH];
/// The radio's settings, as the session applies them.
pub static DEVICE_CTL: DeviceControl<Mutex> = DeviceControl::new();
static INPUT_CH: InputChannel<Mutex> = InputChannel::new();
static OUT_CH: TransportChannels<Mutex> = TransportChannels::new();
static DEVICE_LINK: DeviceLink<Mutex> = DeviceLink::new();
static SESSION_GEN: AtomicU32 = AtomicU32::new(0);
static SNAPSHOT_CTL: SnapshotControl<Mutex> = SnapshotControl::new();
/// The device's one traffic ledger and one airtime (duty-cycle) ledger.
pub static STATS: StatsLedger = StatsLedger::new();
pub static DUTY: DutyLedger = DutyLedger::new();
static INBOX: Inbox<Mutex> = Inbox::new();

pub type Port = DriverPort<Mutex>;
pub type Node = CommunicatorNode<Port, FlashMapStore<FileFlash>>;

/// What may be configured from the command line and /etc/default/umshnod.
#[derive(Clone)]
pub struct DeviceConfig {
    pub state_dir: PathBuf,
    /// The vetted profile a first start uses (UMSHNO `profiles::VETTED` id).
    pub profile: &'static PhyProfile,
    pub tx_power_dbm: i8,
    /// What radiod's region guard allows (docs/api/radio.md): the session
    /// refuses anything outside it before radiod is asked.
    pub freq_khz_min: u32,
    pub freq_khz_max: u32,
    pub max_tx_power_dbm: i8,
    /// The name until the node is given one of its own.
    pub default_name: Option<String>,
}

/// The node's clocks: the service's, and the wall clock the session keeps.
pub struct Clocks;

impl Clock for Clocks {
    fn now_ms(&self) -> u64 {
        embassy_time::Instant::now().as_millis()
    }

    fn wall(&self) -> Option<u32> {
        umsh_hal::wall_clock::now()
    }

    fn source(&self) -> Option<(ClockSource, u64)> {
        use umsh_hal::wall_clock::TimeSource;
        let clock = umsh_hal::wall_clock::snapshot();
        let source = match clock.source()? {
            TimeSource::Manual => ClockSource::Manual,
            TimeSource::GnssFix | TimeSource::GnssRtc => ClockSource::Gnss,
            TimeSource::ExternalRtc => ClockSource::Rtc,
        };
        Some((source, clock.set_at()?))
    }
}

pub static CLOCK: Clocks = Clocks;

/// What started.
pub struct Device {
    pub node: &'static Node,
    pub public_key: [u8; 32],
    pub fixed: crate::phy::PhyFixed,
    _lock: StateLock,
}

#[derive(Debug)]
pub enum StartError {
    /// Another umshnod holds this state directory: two would be one node
    /// with two frame counters, and each would see the other as a replay.
    Running,
    Io(io::Error),
}

impl From<io::Error> for StartError {
    fn from(error: io::Error) -> Self {
        Self::Io(error)
    }
}

/// The directory entry a rename just made is durable only once the
/// directory is synced.
pub fn sync_dir(dir: &Path) {
    if let Ok(dir) = std::fs::File::open(dir) {
        let _ = dir.sync_all();
    }
}

fn session_config(config: &DeviceConfig, name: &'static str) -> SessionConfig {
    let profile = config.profile;
    SessionConfig {
        dev_version: concat!("umshnod/", env!("CARGO_PKG_VERSION")),
        dev_model: Some("LILYGO T-Display K230 (Doors)"),
        default_device_name: name,
        mtu: 255,
        tx_preamble_symbols: profile.tx_preamble_symbols,
        sync_word: profile.sync_word,
        min_tx_power_dbm: -9,
        max_tx_power_dbm: config.max_tx_power_dbm,
        freq_khz_min: config.freq_khz_min,
        freq_khz_max: config.freq_khz_max,
        defaults: RadioSettings {
            enabled: true,
            freq_khz: profile.freq_khz,
            bw_hz: profile.bw_hz,
            sf: profile.sf,
            cr_denom: profile.cr_denom,
            tx_power_dbm: config.tx_power_dbm,
        },
        default_duty_limit: profile.duty_limit,
        duty: &DUTY,
        battery_diagnostics: Default::default(),
        battery: None,
        alert: None,
        time: Some(umsh_ulcp_device::TimeConfig),
        gnss: None,
        display_motion_wake: false,
        host_custody: false,
        illuminance: false,
        temperatures: false,
        ble: false,
        ble_pairing: false,
        ble_pin: false,
        uart_links: Default::default(),
        reboot: true,
        dev_identity: true,
        messaging: true,
        stats: Some(&STATS),
        mac_node: true,
        meshcore_forwarder: false,
        lan_bearer: LanBearerRole::None,
        wifi: None,
        ip: None,
        bridge_client: false,
        i2c_buses: &[],
        i2c_devices: &[],
        node_msg: None,
    }
}

/// Starts the device kept in `config.state_dir`, spawning its tasks on
/// `local`. The caller then runs `local` for as long as the service runs.
pub async fn start(config: &DeviceConfig, local: &LocalSet) -> Result<Device, StartError> {
    let dir = &config.state_dir;
    std::fs::create_dir_all(dir)?;
    let lock = StateLock::try_acquire(dir)?.ok_or(StartError::Running)?;
    crate::time::start();
    // The system clock is the device's real-time clock, when it is set: a
    // board with no RTC reads 1970 until NTP answers, and a time before
    // this build is no time at all.
    if let Some(epoch) = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .ok()
        .and_then(|since| u32::try_from(since.as_secs()).ok())
        .filter(|&secs| secs > 1_767_225_600)
    {
        umsh_hal::wall_clock::apply(epoch, umsh_hal::wall_clock::TimeSource::ExternalRtc, true);
    }
    let mut files = HostPlatform::new(dir)?;

    // A device identity always exists: one is made at the first start, from
    // the kernel's random source, and kept at mode 0600. It is never
    // replaced: a file that cannot be read stops the service (below), it is
    // not answered with a new key.
    let identity_path = dir.join("identity.key");
    let secret = match files.load_identity() {
        Some(secret) => secret,
        None if identity_path.exists() => {
            return Err(StartError::Io(io::Error::other(format!(
                "{} exists but is not an identity this build reads; it is left as it is",
                identity_path.display()
            ))));
        }
        None => {
            let secret = files.generate_identity_secret();
            files
                .store_identity(Some(&secret))
                .map_err(|()| io::Error::other("the device identity could not be kept"))?;
            sync_dir(dir);
            crate::log::info(format_args!("first start: a device identity was made"));
            secret
        }
    };
    let (public, _) = driver::device_identity_record(&secret);
    let public_key: [u8; 32] = public;
    let boot_snapshot = files.load_snapshot();
    let seed = files.generate_secret();

    let name: &'static str = Box::leak(
        config
            .default_name
            .clone()
            .unwrap_or_else(|| default_name(&public_key))
            .into_boxed_str(),
    );
    let node = chats(dir, &mut files)?;

    let session: &'static mut Session = Box::leak(Box::new(Session::new(
        session_config(config, name),
        boot_reason(),
        CryptoEngine::new(SoftwareAes, SoftwareSha256),
    )));
    let snapshot: &'static mut [u8; SNAPSHOT_MAX] = Box::leak(Box::new([0; SNAPSHOT_MAX]));
    let defaults = Box::leak(Box::new(ChannelCrypto::software().starting_keys()));
    let kept = node.device_lists(&mut snapshot[..]).ok().flatten();
    session.hold_lists(defaults, kept);

    let counters = dir.join("counters");
    let env = DoorsEnv {
        dir: dir.to_path_buf(),
        files,
        counters: counters.clone(),
        chats: node,
    };
    local.spawn_local(radio_mux::radio_mux(
        &REAL_CH,
        &MUX_CLIENTS,
        &radio_mux::MUX_MODE,
        Some(&STATS),
    ));
    local.spawn_local(async move {
        let boot_snapshot = boot_snapshot;
        driver::run_with_storage(
            session,
            snapshot,
            boot_snapshot.as_deref(),
            Some(public),
            DeviceRuntime {
                input: &INPUT_CH,
                radio: &SESSION_CH,
                ctl: &DEVICE_CTL,
                out: &OUT_CH,
                session_gen: &SESSION_GEN,
                device: Some(&DEVICE_LINK),
                snapshot: &SNAPSHOT_CTL,
            },
            env,
        )
        .await
    });

    // The device node, and its tasks in the order the boards spawn them,
    // less the advert loop and the remote administration (see the top).
    let arena = Box::leak(Box::new(core::mem::MaybeUninit::uninit()));
    let parts = local
        .run_until(device_node::bring_up(
            arena,
            &secret,
            seed,
            // One maximum frame's airtime at the profile the device starts
            // on, until radiod has applied one (crate::phy then reports the
            // modulation in force): UMSHNO's MAC times everything by it.
            crate::lora::max_frame_ms(
                config.profile.sf,
                config.profile.bw_hz,
                config.profile.cr_denom,
                config.profile.tx_preamble_symbols,
            ),
            TokioFileCounterStore::new(counters)?,
            &DUTY,
            NodeHooks::default(),
        ))
        .await;
    std::mem::forget(task::listen(
        &parts.node,
        &INBOX,
        umsh::core::PublicKey(parts.node_key),
        WellKnownChannels::derive(),
    ));
    let mesh = parts.node.clone();
    local.spawn_local(async move {
        task::run(
            node,
            &mesh,
            &INBOX,
            |at| embassy_time::Timer::at(embassy_time::Instant::from_millis(at)),
            crate::events::wake,
        )
        .await
    });
    local.spawn_local(device_node::pump_loop(parts.host, parts.mac, Some(&STATS)));
    local.spawn_local(device_node::identity_blob_loop(
        parts.node.clone(),
        SoftwareIdentity::from_secret_bytes(&secret),
    ));
    local.spawn_local(device_node::dev_sync_loop(
        parts.node.clone(),
        parts.mac,
        parts.node_key,
    ));
    local.spawn_local(device_node::identity_profile_loop(parts.node.clone()));
    // Turns an explicit request (mesh.advert, an Advertisement Request heard
    // on the air) into a signed advertisement. Nothing schedules one.
    local.spawn_local(device_node::beacon_loop(parts.node, NodeHooks::default()));
    // Answers a quiesce: the frame counters flushed and the transmit queue
    // drained, for a reboot or a switch of mesh engine.
    local.spawn_local(device_node::reboot_quiesce_loop(parts.mac));

    let profile = config.profile;
    Ok(Device {
        node,
        public_key,
        fixed: crate::phy::PhyFixed {
            sync_word: profile.sync_word,
            preamble: profile.tx_preamble_symbols,
        },
        _lock: lock,
    })
}

/// A first start's name: `Doors-` and the first four characters of the
/// node's address, so two units are told apart before either is renamed.
fn default_name(public_key: &[u8; 32]) -> String {
    let address = umsh_core::base58::encode(public_key);
    let head: String = address.iter().take(4).map(|&b| char::from(b)).collect();
    format!("Doors-{head}")
}

/// The chat store, in a flash partition that is a file beside the device's
/// other state.
fn chats(dir: &Path, files: &mut HostPlatform) -> io::Result<&'static Node> {
    let flash = FileFlash::open(&dir.join("chats.flash"))?;
    let buffer = Box::leak(vec![0u8; umsh_communicator::FLASH_BUFFER_LEN].into_boxed_slice());
    let store = FlashMapStore::mount(
        FlashMap::new(flash, 0..flash::SIZE as u32, buffer),
        Quota::DEFAULT,
    )
    .map_err(|error| io::Error::other(format!("the chat store did not mount: {error:?}")))?;
    let seed = files.generate_secret();
    let (session_id, jitter_seed) = seed.split_at(8);
    Ok(Box::leak(Box::new(CommunicatorNode::new(
        DriverPort::new(&INPUT_CH, &DEVICE_LINK),
        store,
        ChannelCrypto::software(),
        &std::alloc::System,
        &CLOCK,
        Seeds {
            session_id: u64::from_be_bytes(session_id.try_into().unwrap_or_default()),
            jitter_seed: u64::from_be_bytes(jitter_seed[..8].try_into().unwrap_or_default()),
        },
    ))))
}

/// The vetted profiles radiod's region allows, by `profiles::VETTED` index.
pub fn allowed_profile(config: &DeviceConfig, profile: &PhyProfile) -> bool {
    profile.freq_khz >= config.freq_khz_min && profile.freq_khz <= config.freq_khz_max
}

/// The profile named `id`, if it is vetted.
pub fn profile_by_id(id: &str) -> Option<&'static PhyProfile> {
    profiles::by_id(id)
}
