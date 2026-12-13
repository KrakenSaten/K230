//! umshnod: the UMSHNO mesh protocol service for Doors. See
//! docs/services/UMSHNOD.md and docs/decisions/ADR-020-umshno-engine.md.
//!
//! ```text
//! SX1262 -> radiod -> [radio.*] -> umshnod -> [mesh.*] -> RIFT
//! ```
//!
//! It is meshcored's counterpart for UMSH: a protocol service that owns no
//! radio (every byte goes over radiod's radio.* IPC and radiod's lease),
//! keeps its own identity, counters, contacts, channels and messages in its
//! own state directory, and answers RIFT on its own socket with the same
//! mesh.* method and event names where UMSH means the same thing.
//!
//! One thread runs everything: UMSHNO's device session, radio multiplexer,
//! device node and chat node, the radiod adapter and the socket. Nothing in
//! it blocks; every wait is a future.
//!
//! Only one of umshnod and meshcored runs at a time (the init scripts and
//! sysd's mesh_engine switch see to that), and even if both did, radiod's
//! lease lets one hold the radio.
//!
//! Copyright (c) 2026 PocketOS authors.
//! SPDX-License-Identifier: Apache-2.0

mod api;
mod device;
mod env;
mod events;
mod flash;
mod ipc;
mod log;
mod lora;
mod phy;
mod slots;
mod state;
mod text;
mod time;
mod view;

use std::path::PathBuf;
use std::process::ExitCode;
use std::rc::Rc;
use std::time::Duration;

use tokio::signal::unix::{SignalKind, signal};
use tokio::sync::Notify;

use crate::device::DeviceConfig;
use crate::state::Shared;

/// The UMSHNO revision this build was made from, written by the build
/// script (platforms/k230/scripts/build_umshnod.sh); "unknown" otherwise.
const UMSHNO_REV: &str = match option_env!("UMSHNOD_UMSHNO_REV") {
    Some(rev) => rev,
    None => "unknown",
};

struct Args {
    state_dir: PathBuf,
    socket: PathBuf,
    radiod_socket: PathBuf,
    profile: String,
    tx_power_dbm: i8,
    freq_khz_min: u32,
    freq_khz_max: u32,
    max_tx_power_dbm: i8,
    name: Option<String>,
    verbose: bool,
}

const USAGE: &str = "usage: umshnod [--state-dir DIR] [--socket PATH] [--radiod-socket PATH]
               [--profile ID] [--tx-power-dbm N] [--region-khz MIN:MAX]
               [--max-tx-power-dbm N] [--name NAME] [--verbose]";

fn parse_args() -> Result<Args, String> {
    let runtime = std::env::var_os("POCKETOS_RUNTIME_DIR")
        .filter(|v| !v.is_empty())
        .map(PathBuf::from)
        .unwrap_or_else(|| PathBuf::from("/run/pocketos"));
    let state = std::env::var_os("POCKETOS_STATE_DIR")
        .filter(|v| !v.is_empty())
        .map(PathBuf::from)
        .unwrap_or_else(|| PathBuf::from("/var/lib/pocketos"));
    let mut args = Args {
        state_dir: state.join("umshnod"),
        socket: runtime.join("umshnod.sock"),
        radiod_socket: runtime.join("radiod.sock"),
        // RIFT's T-Deck engine starts on the same band plan (UMSHNO
        // rift_dual::default_profile): UMSH's own default is a North
        // American one that may not be used in Europe.
        profile: "meshcore-eu-narrow".into(),
        // Doors' own start-up power for every radio service (radiod and
        // meshcored both default to 2 dBm); raising it is an owner's act.
        tx_power_dbm: 2,
        // radiod's EU868 region guard (docs/api/radio.md).
        freq_khz_min: 863_000,
        freq_khz_max: 870_000,
        max_tx_power_dbm: 14,
        name: None,
        verbose: false,
    };
    let mut it = std::env::args().skip(1);
    while let Some(arg) = it.next() {
        let mut value = |name: &str| it.next().ok_or_else(|| format!("{name} needs a value"));
        match arg.as_str() {
            "--state-dir" => args.state_dir = value("--state-dir")?.into(),
            "--socket" => args.socket = value("--socket")?.into(),
            "--radiod-socket" => args.radiod_socket = value("--radiod-socket")?.into(),
            "--profile" => args.profile = value("--profile")?,
            "--tx-power-dbm" => {
                args.tx_power_dbm = value("--tx-power-dbm")?
                    .parse()
                    .map_err(|_| "--tx-power-dbm is a whole number of dBm".to_string())?;
            }
            "--max-tx-power-dbm" => {
                args.max_tx_power_dbm = value("--max-tx-power-dbm")?
                    .parse()
                    .map_err(|_| "--max-tx-power-dbm is a whole number of dBm".to_string())?;
            }
            "--region-khz" => {
                let v = value("--region-khz")?;
                let (min, max) = v
                    .split_once(':')
                    .and_then(|(a, b)| Some((a.parse().ok()?, b.parse().ok()?)))
                    .filter(|(a, b): &(u32, u32)| a < b)
                    .ok_or_else(|| "--region-khz is MIN:MAX in kHz".to_string())?;
                args.freq_khz_min = min;
                args.freq_khz_max = max;
            }
            "--name" => args.name = Some(value("--name")?),
            "--verbose" | "-v" => args.verbose = true,
            "--help" | "-h" => return Err(String::new()),
            other => return Err(format!("unknown argument {other}")),
        }
    }
    if !(-9..=22).contains(&args.tx_power_dbm) || args.tx_power_dbm > args.max_tx_power_dbm {
        return Err(format!(
            "--tx-power-dbm {} is outside -9..{}",
            args.tx_power_dbm, args.max_tx_power_dbm
        ));
    }
    if let Some(name) = &args.name
        && let Some(why) = text::refuse_name(name, view::NAME_NAME_MAX)
    {
        return Err(format!("--name: {why}"));
    }
    Ok(args)
}

fn run_id() -> String {
    let mut bytes = [0u8; 8];
    // SAFETY: a valid buffer of that length.
    let n = unsafe { libc::getrandom(bytes.as_mut_ptr().cast(), bytes.len(), 0) };
    if n != bytes.len() as isize {
        bytes = (time::mono_ms() as u64 ^ u64::from(std::process::id())).to_be_bytes();
    }
    phy::hex(&bytes)
}

fn main() -> ExitCode {
    let args = match parse_args() {
        Ok(args) => args,
        Err(message) => {
            if !message.is_empty() {
                eprintln!("umshnod: {message}");
            }
            eprintln!("{USAGE}");
            return ExitCode::from(2);
        }
    };
    // Everything this service writes is its own: identity, counters,
    // contacts, messages. Nothing else on the unit reads it.
    // SAFETY: umask has no failure mode.
    unsafe { libc::umask(0o077) };
    if args.verbose {
        umsh_ulcp_runtime::log::set_debug_log(log::umsh);
    }
    let Some(profile) = device::profile_by_id(&args.profile) else {
        eprintln!(
            "umshnod: --profile {} is not a vetted UMSHNO profile",
            args.profile
        );
        return ExitCode::from(2);
    };
    let config = DeviceConfig {
        state_dir: args.state_dir.clone(),
        profile,
        tx_power_dbm: args.tx_power_dbm,
        freq_khz_min: args.freq_khz_min,
        freq_khz_max: args.freq_khz_max,
        max_tx_power_dbm: args.max_tx_power_dbm,
        default_name: args.name.clone(),
    };
    if !device::allowed_profile(&config, profile) {
        eprintln!(
            "umshnod: --profile {} ({} kHz) is outside the region {}-{} kHz",
            profile.id, profile.freq_khz, config.freq_khz_min, config.freq_khz_max
        );
        return ExitCode::from(2);
    }
    if let Err(error) = std::fs::create_dir_all(&args.state_dir).and_then(|()| {
        use std::os::unix::fs::PermissionsExt as _;
        std::fs::set_permissions(&args.state_dir, std::fs::Permissions::from_mode(0o700))
    }) {
        eprintln!("umshnod: {}: {error}", args.state_dir.display());
        return ExitCode::from(1);
    }
    let runtime = match tokio::runtime::Builder::new_current_thread()
        .enable_all()
        .build()
    {
        Ok(runtime) => runtime,
        Err(error) => {
            eprintln!("umshnod: no runtime: {error}");
            return ExitCode::from(1);
        }
    };
    let local = tokio::task::LocalSet::new();
    let started = runtime.block_on(device::start(&config, &local));
    let device = match started {
        Ok(device) => device,
        Err(device::StartError::Running) => {
            eprintln!(
                "umshnod: another umshnod holds {}; a second would be one node with two \
                 frame counters",
                args.state_dir.display()
            );
            return ExitCode::from(1);
        }
        Err(device::StartError::Io(error)) => {
            eprintln!("umshnod: could not start: {error}");
            return ExitCode::from(1);
        }
    };
    log::info(format_args!(
        "started: UMSHNO {UMSHNO_REV}, profile {}, state {}, socket {}",
        profile.id,
        args.state_dir.display(),
        args.socket.display()
    ));
    let shared = Rc::new(Shared::new(
        run_id(),
        args.radiod_socket.display().to_string(),
    ));
    let settings = Rc::new(events::SettingsWatch::default());
    let radio_wake = Rc::new(Notify::new());
    let slots = Rc::new(std::cell::RefCell::new(slots::SlotMap::load(
        &args.state_dir,
    )));
    let ctx = Rc::new(api::Ctx::new(
        device.node,
        shared.clone(),
        settings.clone(),
        device.public_key,
        config,
        radio_wake.clone(),
        UMSHNO_REV,
        slots.clone(),
    ));

    runtime.block_on(local.run_until(async move {
        tokio::task::spawn_local(events::run(device.node, shared.clone(), settings, slots));
        let radiod = phy::Radiod {
            socket: args.radiod_socket.display().to_string(),
            shared: shared.clone(),
            fixed: device.fixed,
            wake: radio_wake,
        };
        let radio = tokio::task::spawn_local(radiod.run());
        let socket = args.socket.clone();
        let server = tokio::task::spawn_local(api::serve_owned(socket, ctx.clone()));
        let (Ok(mut term), Ok(mut int)) = (
            signal(SignalKind::terminate()),
            signal(SignalKind::interrupt()),
        ) else {
            log::error(format_args!("signals could not be set up"));
            return ExitCode::from(1);
        };
        tokio::select! {
            _ = term.recv() => {}
            _ = int.recv() => {}
            outcome = server => {
                log::error(format_args!("the mesh socket failed: {outcome:?}"));
                return ExitCode::from(1);
            }
        }
        // A stop: nothing more transmitted, the counters saved and the
        // lease handed back, each bounded, as mesh.quiesce does.
        log::info(format_args!("stopping"));
        let quiesced = api::handle(&ctx, "mesh.quiesce", &serde_json::json!({})).await;
        let persisted = quiesced
            .as_ref()
            .ok()
            .and_then(|v| v.get("counters_persisted"))
            .and_then(serde_json::Value::as_bool)
            .unwrap_or(shared.quiesced.get());
        device::DEVICE_CTL.shutdown();
        let _ = tokio::time::timeout(Duration::from_secs(3), radio).await;
        let _ = std::fs::remove_file(&args.socket);
        if persisted {
            log::info(format_args!("stopped: counters saved"));
            ExitCode::SUCCESS
        } else {
            log::error(format_args!(
                "stopped: the frame counters were NOT confirmed saved; the next start \
                 skips ahead by its reservation, as after a power cut"
            ));
            ExitCode::from(3)
        }
    }))
}
