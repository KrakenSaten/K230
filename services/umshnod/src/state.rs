//! What the service knows about itself and its radio, shared by its tasks on
//! the one thread they run on: the service state mesh.status reports and
//! mesh.state announces, the radio relationship, and the counters.
//!
//! The states and their meanings are meshcored's (docs/api/mesh.md,
//! "Service state"), so a client reads both services the same way, plus
//! one of this service's own: `stopping`, after mesh.quiesce.
//!
//! Copyright (c) 2026 PocketOS authors.
//! SPDX-License-Identifier: Apache-2.0

use std::cell::{Cell, RefCell};

use serde_json::{Map, Value, json};

use crate::ipc::Hub;
use crate::time::mono_ms;

/// The service state words (docs/api/mesh.md).
pub mod word {
    pub const STARTING: &str = "starting";
    pub const WAITING_FOR_RADIOD: &str = "waiting_for_radiod";
    pub const WAITING_FOR_LEASE: &str = "waiting_for_lease";
    pub const CONFIGURING: &str = "configuring";
    pub const ONLINE: &str = "online";
    pub const DEGRADED: &str = "degraded";
    pub const ERROR: &str = "error";
    /// mesh.quiesce has been answered: nothing more is transmitted and the
    /// radio lease has been handed back. The service waits to be stopped.
    pub const STOPPING: &str = "stopping";
}

/// The radio as this service sees it.
#[derive(Default, Clone)]
pub struct RadioView {
    pub connected: bool,
    pub lease_held: bool,
    pub lease_owner_id: Option<u64>,
    /// The protocol core can transmit right now.
    pub online: bool,
    /// radiod's own state word; `None` until radiod has said.
    pub radio_state: Option<String>,
    /// The profile radiod applied; `None` until it has been.
    pub profile: Option<Value>,
    /// radiod's region and capabilities (radio.info).
    pub region: Option<String>,
    pub chip: Option<String>,
}

/// This service's own counts of what radiod said: never the protocol
/// library's beliefs.
#[derive(Default, Clone, Copy)]
pub struct Counters {
    pub rx_events: u64,
    pub rx_delivered: u64,
    pub rx_rejected: u64,
    pub rx_dropped: u64,
    /// Frames radiod sent while this engine did not hold the radio.
    pub rx_not_owned: u64,
    pub tx_submitted: u64,
    pub tx_accepted: u64,
    pub tx_refused: u64,
    /// Requests failed at once: the radio could not take them (audit F-2).
    pub tx_unavailable: u64,
    pub tx_ok: u64,
    pub tx_rx_resume_failed: u64,
    pub tx_failed: u64,
    pub tx_unknown: u64,
    pub tx_done_unmatched: u64,
    pub radiod_connects: u64,
    pub radiod_disconnects: u64,
    pub lease_acquired: u64,
    pub lease_refused: u64,
    pub lease_lost: u64,
    pub profile_refused: u64,
}

impl Counters {
    pub fn as_json(&self) -> Value {
        json!({
            "rx_events": self.rx_events,
            "rx_delivered": self.rx_delivered,
            "rx_rejected": self.rx_rejected,
            "rx_dropped": self.rx_dropped,
            "rx_not_owned": self.rx_not_owned,
            "tx_submitted": self.tx_submitted,
            "tx_accepted": self.tx_accepted,
            "tx_refused": self.tx_refused,
            "tx_unavailable": self.tx_unavailable,
            "tx_ok": self.tx_ok,
            "tx_rx_resume_failed": self.tx_rx_resume_failed,
            "tx_failed": self.tx_failed,
            "tx_unknown": self.tx_unknown,
            "tx_done_unmatched": self.tx_done_unmatched,
            "radiod_connects": self.radiod_connects,
            "radiod_disconnects": self.radiod_disconnects,
            "lease_acquired": self.lease_acquired,
            "lease_refused": self.lease_refused,
            "lease_lost": self.lease_lost,
            "profile_refused": self.profile_refused,
        })
    }
}

struct ServiceState {
    word: &'static str,
    reason: String,
    since_mono_ms: i64,
}

pub struct Shared {
    pub hub: Hub,
    pub started_mono_ms: i64,
    /// 16 hex characters naming this run; new on every start.
    pub run_id: String,
    state: RefCell<ServiceState>,
    pub radio: RefCell<RadioView>,
    pub counters: RefCell<Counters>,
    /// mesh.quiesce was answered: no transmit is taken from now on.
    pub quiesced: Cell<bool>,
    /// UMSHNO's chat node has started (it knows the device identity and
    /// holds the device's channels): until then nothing can be sent, and
    /// the service is not `online` whatever the radio says.
    pub node_ready: Cell<bool>,
    pub radiod_socket: String,
}

impl Shared {
    pub fn new(run_id: String, radiod_socket: String) -> Self {
        let now = mono_ms();
        Self {
            hub: Hub::default(),
            started_mono_ms: now,
            run_id,
            state: RefCell::new(ServiceState {
                word: word::STARTING,
                reason: "starting".into(),
                since_mono_ms: now,
            }),
            radio: RefCell::new(RadioView::default()),
            counters: RefCell::new(Counters::default()),
            quiesced: Cell::new(false),
            node_ready: Cell::new(false),
            radiod_socket,
        }
    }

    pub fn state_word(&self) -> &'static str {
        self.state.borrow().word
    }

    /// Moves to `word` for `reason`, announcing it when either changed.
    pub fn set_state(&self, word: &'static str, reason: impl Into<String>) {
        let reason = reason.into();
        let announce = {
            let mut state = self.state.borrow_mut();
            if state.word == word && state.reason == reason {
                false
            } else {
                if state.word != word {
                    state.since_mono_ms = mono_ms();
                }
                state.word = word;
                state.reason = reason.clone();
                true
            }
        };
        if announce && (word != word::ONLINE || self.node_ready.get()) {
            crate::log::info(format_args!("state {word}: {reason}"));
            self.hub.broadcast(
                "mesh.state",
                json!({ "state": word, "reason": reason, "mono_ms": mono_ms() }),
            );
        }
    }

    /// The node has started: announce `online` if the radio already is.
    pub fn node_started(&self) {
        if self.node_ready.replace(true) {
            return;
        }
        let state = self.state.borrow();
        if state.word == word::ONLINE {
            crate::log::info(format_args!("state online: receiving"));
            self.hub.broadcast(
                "mesh.state",
                json!({ "state": word::ONLINE, "reason": state.reason, "mono_ms": mono_ms() }),
            );
        }
    }

    pub fn count(&self, f: impl FnOnce(&mut Counters)) {
        f(&mut self.counters.borrow_mut());
    }

    /// The service state, radio and counters, as mesh.status reports them.
    pub fn status(&self) -> Map<String, Value> {
        let state = self.state.borrow();
        let radio = self.radio.borrow();
        let mut out = Map::new();
        if state.word == word::ONLINE && !self.node_ready.get() {
            out.insert("state".into(), json!(word::STARTING));
            out.insert("reason".into(), json!("the UMSHNO node is starting"));
        } else {
            out.insert("state".into(), json!(state.word));
            out.insert("reason".into(), json!(state.reason));
        }
        out.insert("state_since_mono_ms".into(), json!(state.since_mono_ms));
        out.insert(
            "uptime_s".into(),
            json!((mono_ms() - self.started_mono_ms).max(0) / 1000),
        );
        out.insert("run_id".into(), json!(self.run_id));
        let mut r = Map::new();
        r.insert("connected".into(), json!(radio.connected));
        r.insert("lease_held".into(), json!(radio.lease_held));
        if let Some(id) = radio.lease_owner_id {
            r.insert("lease_owner_id".into(), json!(id));
        }
        r.insert(
            "online".into(),
            json!(radio.online && self.node_ready.get()),
        );
        if let Some(word) = &radio.radio_state {
            r.insert("radio_state".into(), json!(word));
        }
        if let Some(profile) = &radio.profile {
            r.insert("profile".into(), profile.clone());
        }
        if let Some(region) = &radio.region {
            r.insert("region".into(), json!(region));
        }
        out.insert("radio".into(), Value::Object(r));
        out.insert("counters".into(), self.counters.borrow().as_json());
        out.insert("quiesced".into(), json!(self.quiesced.get()));
        out
    }
}
