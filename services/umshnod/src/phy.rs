//! The device's radio is radiod: UMSHNO's radio multiplexer hands this task
//! frames to send and takes the frames it receives, exactly as a LoRa
//! board's `device_runner` serves a chip, and this task carries them over
//! radiod's generic radio.* IPC (docs/api/radio.md). Nothing here opens
//! SPI, drives a GPIO or links a radio library: radiod owns the SX1262.
//!
//! The relationship with radiod is meshcored's (docs/api/mesh.md, "Service
//! state"): connect with a doubling backoff, take the lease and never take
//! it from anyone, apply the profile, subscribe, and be `online` only while
//! radiod reports the radio receiving. One transmit at a time, as radiod
//! allows: a frame goes out with radio.send_async and its outcome is the
//! one radio.tx_done carrying its tx_id, or unknown at a deadline.
//!
//! UMSHNO's own radio switch (its settings' `enabled`) is honoured by
//! handing the lease back, so a UMSHNO radio switched off holds nothing.
//! The owner's switch in radiod (radio.set_enabled) is a different thing
//! and is not this service's to change: it is reported as `degraded`.
//!
//! Copyright (c) 2026 PocketOS authors.
//! SPDX-License-Identifier: Apache-2.0

use std::collections::HashMap;
use std::rc::Rc;
use std::time::Duration;

use serde_json::{Value, json};
use tokio::io::AsyncWriteExt;
use tokio::net::UnixStream;
use tokio::net::unix::OwnedWriteHalf;
use tokio::sync::mpsc;
use tokio::time::Instant;
use umsh_hal::{RxInfo, RxOrigin, Snr, TxError};
use umsh_radio_loraphy::{ControlRequest, DeviceSettings, RxFrame, TxRequest};

use crate::device::{DEVICE_CTL, REAL_CH};
use crate::ipc::{self, Refusal};
use crate::lora;
use crate::state::{Shared, word};
use crate::time::mono_ms;

const BACKOFF_MIN: Duration = Duration::from_millis(500);
const BACKOFF_MAX: Duration = Duration::from_secs(30);
/// How long past its computed airtime a transmit may take before its
/// outcome is called unknown and the radio taken back.
const TX_GRACE: Duration = Duration::from_secs(5);
/// A request radiod has not answered in this long ends the connection: a
/// radiod that is alive and answering nothing cannot be worked with.
const ANSWER_LIMIT: Duration = Duration::from_secs(15);

/// What the radio is to be, from UMSHNO's session, and the fixed parts of
/// the PHY that are not in [`DeviceSettings`].
#[derive(Clone, Copy)]
pub struct PhyFixed {
    /// SX126x 16-bit LoRa sync word (UMSH profiles: 0x1424).
    pub sync_word: u16,
    pub preamble: u16,
}

#[derive(Clone, Copy, Debug)]
enum Ask {
    Subscribe,
    Info,
    Status,
    Acquire,
    Release { then_close: bool },
    Configure(DeviceSettings),
    Send,
    Rssi(u32),
}

struct InFlight {
    request: TxRequest,
    /// radiod's id, once it has accepted the transmit.
    tx_id: Option<u64>,
    deadline: Instant,
}

/// One connection to radiod and everything that lives exactly as long.
struct Link {
    write: OwnedWriteHalf,
    next_id: u64,
    pending: HashMap<u64, (Ask, Instant)>,
    /// The profile radiod last accepted from this connection.
    applied: Option<DeviceSettings>,
    configuring: bool,
    inflight: Option<InFlight>,
    lease_retry: Option<Instant>,
    lease_backoff: Duration,
}

impl Link {
    async fn ask(&mut self, ask: Ask, method: &str, params: Value) -> bool {
        self.next_id += 1;
        let id = self.next_id;
        let frame = ipc::encode(&json!({ "id": id, "method": method, "params": params }));
        let written = tokio::time::timeout(ipc::SEND_TIMEOUT * 5, self.write.write_all(&frame))
            .await
            .is_ok_and(|r| r.is_ok());
        if written {
            self.pending
                .insert(id, (ask, Instant::now() + ANSWER_LIMIT));
        }
        written
    }

    fn oldest_deadline(&self) -> Option<Instant> {
        self.pending.values().map(|(_, at)| *at).min()
    }
}

pub struct Radiod {
    pub socket: String,
    pub shared: Rc<Shared>,
    pub fixed: PhyFixed,
    /// mesh.quiesce or mesh.resume changed what this task may hold.
    pub wake: Rc<tokio::sync::Notify>,
}

/// The settings UMSHNO's session asks for, latest first wins.
struct Wanted {
    settings: Option<DeviceSettings>,
    shutdown: bool,
}

impl Radiod {
    /// Serves the radio for as long as the service runs. Returns only when
    /// UMSHNO's device control asked for shutdown and the lease is back.
    pub async fn run(self) {
        let mut wanted = Wanted {
            settings: None,
            shutdown: false,
        };
        let mut backoff = BACKOFF_MIN;
        loop {
            if wanted.shutdown {
                DEVICE_CTL.shutdown_complete();
                return;
            }
            {
                let mut radio = self.shared.radio.borrow_mut();
                radio.connected = false;
                radio.lease_held = false;
                radio.lease_owner_id = None;
                radio.online = false;
                radio.profile = None;
            }
            match UnixStream::connect(&self.socket).await {
                Ok(stream) => {
                    backoff = BACKOFF_MIN;
                    self.shared.count(|c| c.radiod_connects += 1);
                    self.serve(stream, &mut wanted).await;
                    self.shared.count(|c| c.radiod_disconnects += 1);
                    if wanted.shutdown {
                        continue;
                    }
                    self.shared
                        .set_state(word::WAITING_FOR_RADIOD, "the radiod connection was lost");
                }
                Err(error) => {
                    self.shared.set_state(
                        word::WAITING_FOR_RADIOD,
                        format!("radiod is not answering at {} ({error})", self.socket),
                    );
                }
            }
            // While radiod is away a frame the MAC hands over cannot go
            // out: it is answered as failed at once, as a chip that cannot
            // transmit would answer, so the MAC is never left waiting.
            let until = Instant::now() + backoff;
            loop {
                tokio::select! {
                    () = tokio::time::sleep_until(until) => break,
                    request = DEVICE_CTL.next_request() => {
                        self.control_offline(request, &mut wanted);
                        if wanted.shutdown { break; }
                    }
                    request = REAL_CH.tx.receive() => {
                        self.shared.count(|c| c.tx_refused += 1);
                        REAL_CH.complete(&request, Err(TxError::Io(lora::radio_error())));
                    }
                }
            }
            backoff = (backoff * 2).min(BACKOFF_MAX);
        }
    }

    fn control_offline(&self, request: ControlRequest, wanted: &mut Wanted) {
        match request {
            ControlRequest::Settings(settings) => {
                wanted.shutdown = DEVICE_CTL.shutdown_requested();
                wanted.settings = Some(settings);
            }
            ControlRequest::Rssi(id) => DEVICE_CTL.answer_rssi(id, Err(())),
            ControlRequest::Temperature(id) => DEVICE_CTL.answer_temperature(id, None),
        }
    }

    async fn serve(&self, stream: UnixStream, wanted: &mut Wanted) {
        let (mut read, write) = stream.into_split();
        let (frames_tx, mut frames) = mpsc::channel::<Value>(64);
        let reader = tokio::task::spawn_local(async move {
            loop {
                match ipc::read_frame(&mut read).await {
                    Ok(value) => {
                        if frames_tx.send(value).await.is_err() {
                            return;
                        }
                    }
                    Err(_) => return,
                }
            }
        });
        self.shared.radio.borrow_mut().connected = true;
        let mut link = Link {
            write,
            next_id: 0,
            pending: HashMap::new(),
            applied: None,
            configuring: false,
            inflight: None,
            lease_retry: None,
            lease_backoff: BACKOFF_MIN,
        };
        let ok = link.ask(Ask::Subscribe, "radio.subscribe", json!({})).await
            && link.ask(Ask::Info, "radio.info", json!({})).await
            && link.ask(Ask::Status, "radio.status", json!({})).await;
        if ok && self.enabled(wanted) && !self.shared.quiesced.get() {
            self.shared
                .set_state(word::WAITING_FOR_LEASE, "asking radiod for the radio");
            link.ask(Ask::Acquire, "radio.acquire", json!({ "owner": "umshnod" }))
                .await;
        } else if ok {
            self.idle_reason(wanted);
        }
        let mut alive = ok;
        while alive {
            let tx_deadline = link.inflight.as_ref().map(|f| f.deadline);
            let answer_deadline = link.oldest_deadline();
            // A request is taken whenever it can be answered: one transmit
            // at a time, and not while a profile is being applied (each
            // bounded: the transmit's deadline, the answer limit). Whether
            // the radio can send it is decided in `transmit`, which fails it
            // at once when not: a request left waiting holds UMSHNO's MAC,
            // and with it a quiesce and a switch of engine (audit F-2).
            let can_take = link.inflight.is_none() && !link.configuring;
            tokio::select! {
                frame = frames.recv() => match frame {
                    Some(frame) => alive = self.frame(&mut link, frame, wanted).await,
                    None => alive = false,
                },
                request = DEVICE_CTL.next_request() => {
                    alive = self.control(&mut link, request, wanted).await;
                }
                request = REAL_CH.tx.receive(), if can_take => {
                    alive = self.transmit(&mut link, request).await;
                }
                () = self.wake.notified() => {
                    alive = self.holding(&mut link, wanted).await;
                }
                () = tokio::time::sleep_until(tx_deadline.unwrap_or_else(Instant::now)),
                    if tx_deadline.is_some() =>
                {
                    if let Some(flight) = link.inflight.take() {
                        crate::log::warn(format_args!(
                            "transmit tx_id {:?}: no completion by its deadline; outcome unknown",
                            flight.tx_id
                        ));
                        self.shared.count(|c| c.tx_unknown += 1);
                        REAL_CH.complete(&flight.request, Err(TxError::Io(lora::radio_error())));
                        self.activity_tx("unknown", flight.request.data.len());
                    }
                    self.reassess(&link);
                }
                () = tokio::time::sleep_until(link.lease_retry.unwrap_or_else(Instant::now)),
                    if link.lease_retry.is_some() =>
                {
                    link.lease_retry = None;
                    if self.enabled(wanted) && !self.shared.quiesced.get() {
                        alive = link.ask(Ask::Acquire, "radio.acquire", json!({ "owner": "umshnod" })).await;
                    }
                }
                () = tokio::time::sleep_until(answer_deadline.unwrap_or_else(Instant::now)),
                    if answer_deadline.is_some_and(|at| at <= Instant::now() + ANSWER_LIMIT) =>
                {
                    if answer_deadline.is_some_and(|at| at <= Instant::now()) {
                        crate::log::warn(format_args!("radiod did not answer within {ANSWER_LIMIT:?}; reconnecting"));
                        alive = false;
                    }
                }
            }
            if wanted.shutdown && link.inflight.is_none() {
                if self.shared.radio.borrow().lease_held {
                    link.ask(
                        Ask::Release { then_close: true },
                        "radio.release",
                        json!({}),
                    )
                    .await;
                    // The answer, or the connection's end, finishes it; a
                    // close also hands the lease back (client_gone).
                    let _ = tokio::time::timeout(Duration::from_secs(2), async {
                        while let Some(frame) = frames.recv().await {
                            if frame.get("id").is_some() {
                                break;
                            }
                        }
                    })
                    .await;
                }
                break;
            }
        }
        // Whatever was on its way has an outcome nobody will report now.
        if let Some(flight) = link.inflight.take() {
            self.shared.count(|c| c.tx_unknown += 1);
            REAL_CH.complete(&flight.request, Err(TxError::Io(lora::radio_error())));
        }
        reader.abort();
        let mut radio = self.shared.radio.borrow_mut();
        if radio.lease_held {
            radio.lease_held = false;
        }
        radio.online = false;
        radio.connected = false;
    }

    fn enabled(&self, wanted: &Wanted) -> bool {
        wanted.settings.is_none_or(|s| s.enabled)
    }

    fn idle_reason(&self, wanted: &Wanted) {
        if self.shared.quiesced.get() {
            self.shared.set_state(
                word::STOPPING,
                "quiesced: counters saved, the radio handed back",
            );
        } else if !self.enabled(wanted) {
            self.shared.set_state(
                word::DEGRADED,
                "UMSHNO's radio is switched off in its settings; the lease is handed back",
            );
        }
    }

    /// The online state, from what is known: lease, profile, radiod's word.
    fn reassess(&self, link: &Link) {
        if self.shared.quiesced.get() {
            self.shared.radio.borrow_mut().online = false;
            return;
        }
        let (lease, state) = {
            let radio = self.shared.radio.borrow();
            (radio.lease_held, radio.radio_state.clone())
        };
        if !lease || link.applied.is_none() {
            self.shared.radio.borrow_mut().online = false;
            return;
        }
        let (online, degraded) = match state.as_deref() {
            Some("off") => (false, Some("the radio is switched off")),
            // radiod still transmits in `error` (docs/api/radio.md); the
            // receiver is what is missing.
            Some("error") => (true, Some("radiod reports the radio is not receiving")),
            Some("rx" | "idle" | "tx") | None => (true, None),
            Some(_) => (
                false,
                Some("radiod reports a state this service does not know"),
            ),
        };
        self.shared.radio.borrow_mut().online = online;
        match degraded {
            Some(reason) => self.shared.set_state(word::DEGRADED, reason),
            None => self.shared.set_state(word::ONLINE, "receiving"),
        }
    }

    /// Holds the lease or hands it back as quiesce, resume and UMSHNO's
    /// own radio switch now ask. A transmit on the air finishes first.
    async fn holding(&self, link: &mut Link, wanted: &Wanted) -> bool {
        let lease = self.shared.radio.borrow().lease_held;
        let releasing = link
            .pending
            .values()
            .any(|(ask, _)| matches!(ask, Ask::Release { .. }));
        let acquiring = link
            .pending
            .values()
            .any(|(ask, _)| matches!(ask, Ask::Acquire));
        let want = self.enabled(wanted) && !self.shared.quiesced.get();
        if lease && !want && link.inflight.is_none() && !releasing {
            return link
                .ask(
                    Ask::Release { then_close: false },
                    "radio.release",
                    json!({}),
                )
                .await;
        }
        if !lease && want && !acquiring && link.lease_retry.is_none() {
            self.shared
                .set_state(word::WAITING_FOR_LEASE, "asking radiod for the radio");
            return link
                .ask(Ask::Acquire, "radio.acquire", json!({ "owner": "umshnod" }))
                .await;
        }
        if !lease && !want {
            self.idle_reason(wanted);
        }
        true
    }

    async fn frame(&self, link: &mut Link, frame: Value, wanted: &mut Wanted) -> bool {
        if let Some(id) = frame.get("id").and_then(Value::as_u64) {
            let Some((ask, _)) = link.pending.remove(&id) else {
                return true;
            };
            let answer = match (frame.get("result"), frame.get("error")) {
                (Some(result), _) => Ok(result.clone()),
                (None, Some(error)) => Err(Refusal::new(
                    error.get("code").and_then(Value::as_i64).unwrap_or(0),
                    error
                        .get("message")
                        .and_then(Value::as_str)
                        .unwrap_or("")
                        .to_string(),
                )),
                _ => Err(Refusal::new(0, "an answer with neither result nor error")),
            };
            return self.answered(link, ask, answer, wanted).await;
        }
        let Some(event) = frame.get("event").and_then(Value::as_str) else {
            return true;
        };
        let data = frame.get("data").cloned().unwrap_or(Value::Null);
        match event {
            "radio.rx" => self.received(link, &data),
            "radio.tx_done" => self.tx_done(link, &data),
            "radio.state" => {
                if let Some(state) = data.get("state").and_then(Value::as_str) {
                    self.shared.radio.borrow_mut().radio_state = Some(state.to_string());
                    self.reassess(link);
                }
            }
            "radio.lease" => {
                let held = data.get("held").and_then(Value::as_bool).unwrap_or(false);
                let owner = data.get("owner_id").and_then(Value::as_u64);
                let mine = self.shared.radio.borrow().lease_owner_id;
                let releasing = link
                    .pending
                    .values()
                    .any(|(ask, _)| matches!(ask, Ask::Release { .. }));
                if releasing {
                    // Our own release, announced before its answer.
                } else if self.shared.radio.borrow().lease_held && (!held || owner != mine) {
                    // Only radiod can end our lease (a restart closes the
                    // connection instead), so this is unexpected: say so
                    // and ask again, never take it.
                    self.shared.count(|c| c.lease_lost += 1);
                    {
                        let mut radio = self.shared.radio.borrow_mut();
                        radio.lease_held = false;
                        radio.online = false;
                    }
                    link.applied = None;
                    self.shared
                        .set_state(word::WAITING_FOR_LEASE, "the radio lease was lost");
                    link.lease_retry = Some(Instant::now() + link.lease_backoff);
                }
            }
            _ => {}
        }
        true
    }

    async fn answered(
        &self,
        link: &mut Link,
        ask: Ask,
        answer: Result<Value, Refusal>,
        wanted: &mut Wanted,
    ) -> bool {
        match (ask, answer) {
            (Ask::Info, Ok(info)) => {
                let mut radio = self.shared.radio.borrow_mut();
                radio.chip = info.get("chip").and_then(Value::as_str).map(String::from);
                radio.region = info
                    .get("capabilities")
                    .and_then(|c| c.get("region"))
                    .and_then(Value::as_str)
                    .map(String::from);
            }
            (Ask::Status, Ok(status)) => {
                let state = status
                    .get("state")
                    .and_then(Value::as_str)
                    .map(String::from);
                self.shared.radio.borrow_mut().radio_state = state;
            }
            (Ask::Acquire, Ok(lease)) => {
                link.lease_backoff = BACKOFF_MIN;
                self.shared.count(|c| c.lease_acquired += 1);
                {
                    let mut radio = self.shared.radio.borrow_mut();
                    radio.lease_held = true;
                    radio.lease_owner_id = lease.get("owner_id").and_then(Value::as_u64);
                }
                if !self.enabled(wanted) || self.shared.quiesced.get() {
                    return link
                        .ask(
                            Ask::Release { then_close: false },
                            "radio.release",
                            json!({}),
                        )
                        .await;
                }
                return self.configure(link, wanted).await;
            }
            (Ask::Acquire, Err(refusal)) => {
                self.shared.count(|c| c.lease_refused += 1);
                self.shared.set_state(
                    word::WAITING_FOR_LEASE,
                    format!("the radio is held by another service ({})", refusal.message),
                );
                link.lease_retry = Some(Instant::now() + link.lease_backoff);
                link.lease_backoff = (link.lease_backoff * 2).min(BACKOFF_MAX);
            }
            (Ask::Release { then_close }, _) => {
                {
                    let mut radio = self.shared.radio.borrow_mut();
                    radio.lease_held = false;
                    radio.lease_owner_id = None;
                    radio.online = false;
                    radio.profile = None;
                }
                link.applied = None;
                self.idle_reason(wanted);
                if then_close {
                    return false;
                }
            }
            (Ask::Configure(settings), Ok(profile)) => {
                link.configuring = false;
                link.applied = Some(settings);
                // As a chip's runner does once it is configured: UMSHNO's MAC
                // times acknowledgments, retries and backoff by a frame's
                // airtime at this modulation (audit F-4); the multiplexer
                // hands it on to the device node and the session.
                REAL_CH.note_modulation(
                    lora::sf(settings.sf),
                    lora::bw_hz(settings.bw),
                    lora::cr(settings.cr),
                    self.fixed.preamble,
                );
                self.shared.radio.borrow_mut().profile = Some(profile);
                // A newer profile arrived while this one was being applied.
                if wanted
                    .settings
                    .is_some_and(|w| !same_settings(&w, &settings))
                {
                    return self.configure(link, wanted).await;
                }
                self.reassess(link);
            }
            (Ask::Configure(_), Err(refusal)) => {
                link.configuring = false;
                self.shared.count(|c| c.profile_refused += 1);
                // The profile is UMSHNO's choice, so asking again with the
                // same numbers would be refused again: the lease is handed
                // back until the profile changes.
                self.shared.set_state(
                    word::ERROR,
                    format!(
                        "radiod refused this radio profile: {} (choose another profile)",
                        refusal.message
                    ),
                );
                link.applied = None;
                return link
                    .ask(
                        Ask::Release { then_close: false },
                        "radio.release",
                        json!({}),
                    )
                    .await;
            }
            (Ask::Send, Ok(accepted)) => {
                self.shared.count(|c| c.tx_accepted += 1);
                if let Some(flight) = &mut link.inflight {
                    flight.tx_id = accepted.get("tx_id").and_then(Value::as_u64);
                    let airtime = accepted
                        .get("airtime_ms")
                        .and_then(Value::as_f64)
                        .unwrap_or(0.0)
                        .max(0.0);
                    flight.deadline =
                        Instant::now() + Duration::from_millis(airtime as u64) + TX_GRACE;
                }
            }
            (Ask::Send, Err(refusal)) => {
                self.shared.count(|c| c.tx_refused += 1);
                if let Some(flight) = link.inflight.take() {
                    crate::log::warn(format_args!(
                        "radiod refused a transmit: {} ({})",
                        refusal.message, refusal.code
                    ));
                    REAL_CH.complete(&flight.request, Err(TxError::Io(lora::radio_error())));
                    self.activity_tx("refused", flight.request.data.len());
                }
                if refusal.code == ipc::code::POLICY {
                    // Not the lease holder after all: ask again.
                    self.shared.radio.borrow_mut().lease_held = false;
                    link.applied = None;
                    link.lease_retry = Some(Instant::now());
                }
                self.reassess(link);
            }
            (Ask::Rssi(id), answer) => {
                let sample = answer
                    .ok()
                    .and_then(|v| v.get("rssi_dbm").and_then(Value::as_f64))
                    .map(|dbm| dbm.round() as i16)
                    .ok_or(());
                DEVICE_CTL.answer_rssi(id, sample);
            }
            (Ask::Subscribe, Ok(_)) => {}
            (Ask::Subscribe | Ask::Info | Ask::Status, Err(refusal)) => {
                crate::log::warn(format_args!(
                    "radiod refused a request: {}",
                    refusal.message
                ));
            }
        }
        true
    }

    async fn configure(&self, link: &mut Link, wanted: &Wanted) -> bool {
        let Some(settings) = wanted.settings else {
            // UMSHNO's session has not said yet; it will.
            return true;
        };
        if link.inflight.is_some() || link.configuring {
            // Applied when the transmit or the earlier profile finishes.
            return true;
        }
        if !self.shared.radio.borrow().lease_held {
            return true;
        }
        let Some(params) = lora::configure_params(&settings, &self.fixed) else {
            self.shared.set_state(
                word::ERROR,
                "the radio profile cannot be expressed for radiod",
            );
            return true;
        };
        self.shared
            .set_state(word::CONFIGURING, "applying the radio profile");
        link.configuring = true;
        link.ask(Ask::Configure(settings), "radio.configure", params)
            .await
    }

    async fn control(&self, link: &mut Link, request: ControlRequest, wanted: &mut Wanted) -> bool {
        match request {
            ControlRequest::Settings(settings) => {
                let was_enabled = self.enabled(wanted);
                wanted.settings = Some(settings);
                if DEVICE_CTL.shutdown_requested() {
                    wanted.shutdown = true;
                    return true;
                }
                let lease_held = self.shared.radio.borrow().lease_held;
                if !settings.enabled && lease_held {
                    if link.inflight.is_none() {
                        return link
                            .ask(
                                Ask::Release { then_close: false },
                                "radio.release",
                                json!({}),
                            )
                            .await;
                    }
                    return true;
                }
                if settings.enabled && !was_enabled && !lease_held && !self.shared.quiesced.get() {
                    self.shared
                        .set_state(word::WAITING_FOR_LEASE, "asking radiod for the radio");
                    return link
                        .ask(Ask::Acquire, "radio.acquire", json!({ "owner": "umshnod" }))
                        .await;
                }
                if lease_held && link.applied.is_none_or(|a| !same_settings(&a, &settings)) {
                    return self.configure(link, wanted).await;
                }
                if !lease_held
                    && self.shared.state_word() == word::ERROR
                    && !self.shared.quiesced.get()
                {
                    // A new profile after a refused one: try again.
                    return link
                        .ask(Ask::Acquire, "radio.acquire", json!({ "owner": "umshnod" }))
                        .await;
                }
            }
            ControlRequest::Rssi(id) => {
                return link.ask(Ask::Rssi(id), "radio.rssi", json!({})).await;
            }
            ControlRequest::Temperature(id) => DEVICE_CTL.answer_temperature(id, None),
        }
        true
    }

    async fn transmit(&self, link: &mut Link, request: TxRequest) -> bool {
        self.shared.count(|c| c.tx_submitted += 1);
        if request.data.is_empty() {
            REAL_CH.complete(&request, Err(TxError::Io(lora::radio_error())));
            return true;
        }
        // The radio cannot take it now: the owner switched it off, the
        // lease is elsewhere or being asked for, no profile is applied, or
        // this engine is quiesced. Failed now, never held: UMSHNO's MAC drops
        // a frame its radio could not send (TxAbandonReason::RadioFault) and
        // sends nothing stale when the radio comes back. Its counter stays
        // spent, as for any frame that did not go out.
        if !self.shared.radio.borrow().online || self.shared.quiesced.get() {
            self.shared.count(|c| c.tx_unavailable += 1);
            REAL_CH.complete(&request, Err(TxError::Io(lora::radio_error())));
            self.activity_tx("unavailable", request.data.len());
            return true;
        }
        let payload_hex = hex(&request.data);
        link.inflight = Some(InFlight {
            request,
            tx_id: None,
            deadline: Instant::now() + ANSWER_LIMIT,
        });
        link.ask(
            Ask::Send,
            "radio.send_async",
            json!({ "payload_hex": payload_hex }),
        )
        .await
    }

    fn tx_done(&self, link: &mut Link, data: &Value) {
        let tx_id = data.get("tx_id").and_then(Value::as_u64);
        let ours = link
            .inflight
            .as_ref()
            .is_some_and(|f| f.tx_id.is_some() && f.tx_id == tx_id);
        if !ours {
            self.shared.count(|c| c.tx_done_unmatched += 1);
            return;
        }
        let Some(flight) = link.inflight.take() else {
            return;
        };
        let transmitted = data
            .get("transmitted")
            .and_then(Value::as_bool)
            .unwrap_or(false);
        let rx_resumed = data
            .get("rx_resumed")
            .and_then(Value::as_bool)
            .unwrap_or(true);
        let result = data
            .get("result")
            .and_then(Value::as_str)
            .unwrap_or(if transmitted { "ok" } else { "tx_failed" })
            .to_string();
        if let Some(state) = data.get("state").and_then(Value::as_str) {
            self.shared.radio.borrow_mut().radio_state = Some(state.to_string());
        }
        if transmitted {
            if rx_resumed {
                self.shared.count(|c| c.tx_ok += 1);
            } else {
                self.shared.count(|c| c.tx_rx_resume_failed += 1);
            }
            // The bytes went out: a fault in the receive path is not a
            // failed transmit, or the MAC would send it twice.
            REAL_CH.complete(&flight.request, Ok(()));
        } else {
            self.shared.count(|c| c.tx_failed += 1);
            REAL_CH.complete(&flight.request, Err(TxError::Io(lora::radio_error())));
        }
        self.activity_tx(&result, flight.request.data.len());
        self.reassess(link);
    }

    fn received(&self, link: &Link, data: &Value) {
        self.shared.count(|c| c.rx_events += 1);
        // radiod sends every subscriber every frame; while another client
        // holds the radio, or before this engine's profile is applied, what
        // arrives is on someone else's channel and not this protocol's to
        // take in (audit F-13). PacketShark observes radiod itself and is
        // not affected.
        if !self.shared.radio.borrow().lease_held
            || link.applied.is_none()
            || self.shared.quiesced.get()
        {
            self.shared.count(|c| c.rx_not_owned += 1);
            return;
        }
        let Some(bytes) = data
            .get("payload_hex")
            .and_then(Value::as_str)
            .and_then(unhex)
            .filter(|b| !b.is_empty() && b.len() <= umsh_radio_loraphy::MAX_PAYLOAD)
        else {
            self.shared.count(|c| c.rx_rejected += 1);
            return;
        };
        // radiod measures every reception (docs/api/radio.md, radio.rx); a
        // frame without its RSSI is not one this contract produces.
        let Some(rssi) = data.get("rssi_dbm").and_then(Value::as_f64) else {
            self.shared.count(|c| c.rx_rejected += 1);
            return;
        };
        let snr = data.get("snr_db").and_then(Value::as_f64).unwrap_or(0.0);
        let mut frame = RxFrame {
            data: Default::default(),
            info: RxInfo {
                len: bytes.len(),
                rssi: rssi.round().clamp(i16::MIN as f64, i16::MAX as f64) as i16,
                snr: Snr::from_centibels((snr * 10.0).round() as i16),
                lqi: None,
                origin: RxOrigin::Air,
                buffered: None,
            },
        };
        if frame.data.extend_from_slice(&bytes).is_err() {
            self.shared.count(|c| c.rx_rejected += 1);
            return;
        }
        if REAL_CH.rx.try_send(frame).is_ok() {
            REAL_CH.rx_waker.wake();
            self.shared.count(|c| c.rx_delivered += 1);
        } else {
            self.shared.count(|c| c.rx_dropped += 1);
        }
        let mut activity = json!({
            "kind": "rx",
            "payload_type": lora::frame_kind(&bytes),
            "bytes": bytes.len(),
            "mono_ms": data.get("mono_ms").and_then(Value::as_i64).unwrap_or_else(mono_ms),
            "rssi_dbm": rssi,
        });
        if let Some(snr) = data.get("snr_db").and_then(Value::as_f64) {
            activity["snr_db"] = json!(snr);
        }
        self.shared.hub.broadcast("mesh.activity", activity);
    }

    fn activity_tx(&self, result: &str, bytes: usize) {
        self.shared.hub.broadcast(
            "mesh.activity",
            json!({ "kind": "tx", "result": result, "bytes": bytes, "mono_ms": mono_ms() }),
        );
    }
}

fn same_settings(a: &DeviceSettings, b: &DeviceSettings) -> bool {
    a.enabled == b.enabled
        && a.freq_hz == b.freq_hz
        && a.power_dbm == b.power_dbm
        && lora::sf(a.sf) == lora::sf(b.sf)
        && lora::bw_hz(a.bw) == lora::bw_hz(b.bw)
        && lora::cr(a.cr) == lora::cr(b.cr)
}

pub fn hex(bytes: &[u8]) -> String {
    const DIGITS: &[u8; 16] = b"0123456789abcdef";
    let mut out = String::with_capacity(bytes.len() * 2);
    for &b in bytes {
        out.push(DIGITS[usize::from(b >> 4)] as char);
        out.push(DIGITS[usize::from(b & 15)] as char);
    }
    out
}

pub fn unhex(text: &str) -> Option<Vec<u8>> {
    if !text.len().is_multiple_of(2) {
        return None;
    }
    (0..text.len())
        .step_by(2)
        .map(|i| u8::from_str_radix(text.get(i..i + 2)?, 16).ok())
        .collect()
}
