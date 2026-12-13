//! The mesh.* methods this service answers (docs/api/mesh.md, the UMSH
//! profile in docs/services/UMSHNOD.md), and the socket they are answered
//! on.
//!
//! Every method answers at once from what UMSHNO's chat node holds, except
//! the three that wait on an outcome that is the point of asking: a rename
//! and a radio change (the device session's word that it applied them) and
//! mesh.quiesce (the frame counters on disk). Each of those waits is
//! bounded, and only the connection that asked waits: every other client
//! is answered meanwhile.
//!
//! Copyright (c) 2026 PocketOS authors.
//! SPDX-License-Identifier: Apache-2.0

use std::cell::Cell;
use std::path::Path;
use std::rc::Rc;
use std::time::Duration;

use serde_json::{Value, json};
use tokio::net::{UnixListener, UnixStream};
use tokio::sync::{Notify, mpsc};
use umsh_ulcp::profiles::VETTED;
use umsh_ux_communicator::model::{ChannelEntry, Node as _};

use crate::device::{DeviceConfig, Node};
use crate::events::SettingsWatch;
use crate::ipc::{self, Refusal, code};
use crate::state::{Shared, word};
use crate::text;
use crate::view;

/// The API version this service speaks, as meshcored's.
pub const API_VERSION: u32 = 0;
/// How long a rename or a radio change waits for the session's word.
const SETTING_WAIT: Duration = Duration::from_secs(3);
/// How long mesh.quiesce waits for the counters and the radio.
const QUIESCE_WAIT: Duration = Duration::from_secs(10);

pub struct Ctx {
    pub node: &'static Node,
    pub shared: Rc<Shared>,
    pub settings: Rc<SettingsWatch>,
    pub public_key: [u8; 32],
    pub config: DeviceConfig,
    /// Wakes the radio task when mesh.quiesce or mesh.resume changed what
    /// it may hold.
    pub radio_wake: Rc<Notify>,
    pub umshno_rev: &'static str,
    /// The slot each held channel is reported under (crate::slots).
    pub slots: Rc<std::cell::RefCell<crate::slots::SlotMap>>,
    quiescing: Cell<bool>,
}

impl Ctx {
    // Each is one of the daemon's shared pieces, built in main and handed
    // over once; a struct to carry them would only rename this list.
    #[allow(clippy::too_many_arguments)]
    pub fn new(
        node: &'static Node,
        shared: Rc<Shared>,
        settings: Rc<SettingsWatch>,
        public_key: [u8; 32],
        config: DeviceConfig,
        radio_wake: Rc<Notify>,
        umshno_rev: &'static str,
        slots: Rc<std::cell::RefCell<crate::slots::SlotMap>>,
    ) -> Self {
        Self {
            node,
            shared,
            settings,
            public_key,
            config,
            radio_wake,
            umshno_rev,
            slots,
            quiescing: Cell::new(false),
        }
    }
}

type Answer = Result<Value, Refusal>;

fn invalid(message: impl Into<String>) -> Refusal {
    Refusal::new(code::INVALID_PARAMS, message)
}

/// Serves the socket at `path` for as long as the service runs.
pub async fn serve(path: &Path, ctx: Rc<Ctx>) -> std::io::Result<()> {
    // A socket file left by an earlier run is in the way of bind. Only one
    // umshnod can hold the state directory, so whatever left it is gone.
    let _ = std::fs::remove_file(path);
    let listener = UnixListener::bind(path)?;
    {
        use std::os::unix::fs::PermissionsExt as _;
        std::fs::set_permissions(path, std::fs::Permissions::from_mode(0o660))?;
    }
    loop {
        let (stream, _) = listener.accept().await?;
        let ctx = ctx.clone();
        tokio::task::spawn_local(async move { connection(stream, ctx).await });
    }
}

async fn connection(stream: UnixStream, ctx: Rc<Ctx>) {
    let (mut read, write) = stream.into_split();
    let (tx, rx) = mpsc::channel(ipc::CLIENT_QUEUE);
    let client = ctx.shared.hub.add(tx);
    let writer = tokio::task::spawn_local(ipc::writer(write, rx, client.clone()));
    loop {
        if client.dropped.get() {
            break;
        }
        let request = match ipc::read_frame(&mut read).await {
            Ok(request) => request,
            Err(_) => break,
        };
        let id = request.get("id").cloned().unwrap_or(Value::Null);
        let Some(method) = request.get("method").and_then(Value::as_str) else {
            client.send(ipc::response(&id, Err(invalid("no method"))));
            continue;
        };
        let params = request.get("params").cloned().unwrap_or_else(|| json!({}));
        if !params.is_object() {
            client.send(ipc::response(&id, Err(invalid("params is not an object"))));
            continue;
        }
        let answer = match method {
            "mesh.subscribe" => {
                client.subscribed.set(true);
                Ok(json!({ "subscribed": true, "rx_log": false }))
            }
            "mesh.unsubscribe" => {
                client.subscribed.set(false);
                Ok(json!({ "subscribed": false }))
            }
            _ => handle(&ctx, method, &params).await,
        };
        client.send(ipc::response(&id, answer));
    }
    ctx.shared.hub.remove(client.id);
    client.dropped.set(true);
    writer.abort();
}

pub async fn handle(ctx: &Ctx, method: &str, params: &Value) -> Answer {
    match method {
        "mesh.info" => Ok(info(ctx)),
        "mesh.status" => Ok(status(ctx)),
        "mesh.identity" => Ok(view::identity_json(ctx.node, &ctx.public_key)),
        "mesh.set_name" => set_name(ctx, params).await,
        "mesh.nodes" => Ok(view::nodes_json(&ctx.node.known_nodes())),
        "mesh.node" => node(ctx, params),
        "mesh.node_remove" => node_remove(ctx, params),
        "mesh.channels" => {
            let held = held_now(ctx);
            let slots = ctx.slots.borrow();
            Ok(view::channels_json(
                ctx.node,
                &view::ChannelIndex {
                    slots: &slots,
                    held: &held,
                },
            ))
        }
        "mesh.channel" => channel(ctx, params),
        "mesh.channel_add" => channel_add(ctx, params),
        "mesh.channel_remove" => channel_remove(ctx, params),
        "mesh.messages" => messages(ctx, params),
        "mesh.send" => send(ctx, params),
        "mesh.advert" => advert(ctx, params),
        "mesh.radio" => Ok(radio(ctx)),
        "mesh.set_radio" => set_radio(ctx, params).await,
        "mesh.quiesce" => quiesce(ctx).await,
        "mesh.resume" => resume(ctx),
        // MeshCore's, which UMSH has no meaning for: refused by name, so a
        // client that asks anyway is told rather than left guessing.
        "mesh.path_hash"
        | "mesh.set_path_hash"
        | "mesh.path_preview"
        | "mesh.node_reset_path"
        | "mesh.app_send"
        | "mesh.app_inbox"
        | "mesh.discover"
        | "mesh.discovered"
        | "mesh.remote_login"
        | "mesh.remote_request"
        | "mesh.remote_cli"
        | "mesh.remote_logout"
        | "mesh.remote_session" => Err(Refusal::new(
            code::UNSUPPORTED,
            format!("{method} is MeshCore's; the UMSHNO engine has no such thing"),
        )),
        _ => Err(Refusal::new(
            code::UNKNOWN_METHOD,
            format!("unknown method {method}"),
        )),
    }
}

fn info(ctx: &Ctx) -> Value {
    json!({
        "service": "umshnod",
        "api_version": API_VERSION,
        "version": env!("CARGO_PKG_VERSION"),
        "build": option_env!("UMSHNOD_BUILD").unwrap_or("dev"),
        "protocol": "umsh",
        "engine": "umshno",
        "source": { "umshno_commit": ctx.umshno_rev },
        "radiod_socket": ctx.shared.radiod_socket,
        "capabilities": {
            // What this engine does, each said explicitly: a client offers
            // an operation only on an explicit true (docs/api/mesh.md).
            "direct_messages": true,
            "channel_messages": true,
            "channel_add_by_name": true,
            "channel_add_by_key": false,
            "node_remove": true,
            "set_name": true,
            "advert": true,
            "advert_zero_hop": false,
            "resend": true,
            "radio_profiles": true,
            "quiesce": true,
            "persistent_messages": true,
            "manual_path_preview": false,
            "explicit_direct_send": false,
            "path_hash": false,
            "path_reset": false,
            "repeater_control": false,
            "rx_log": false,
            "app_datagrams": false,
        },
    })
}

fn status(ctx: &Ctx) -> Value {
    let mut out = ctx.shared.status();
    out.insert("nodes".into(), json!(ctx.node.known_nodes().len()));
    out.insert("clients".into(), json!(ctx.shared.hub.count()));
    out.insert("subscribers".into(), json!(ctx.shared.hub.subscribers()));
    let stats = ctx.node.statistics();
    let mut umsh = serde_json::Map::new();
    let mut put = |name: &str, value: Option<u32>| {
        if let Some(value) = value {
            umsh.insert(name.into(), json!(value));
        }
    };
    put("heard", stats.heard);
    put("sent", stats.sent);
    put("accepted", stats.accepted);
    put("bad_crc", stats.bad_crc);
    put("forwarded", stats.forwarded);
    put("channel_busy", stats.channel_busy);
    out.insert("umsh".into(), json!(umsh));
    Value::Object(out)
}

async fn wait_settings(ctx: &Ctx, before: u64) {
    let _ = tokio::time::timeout(SETTING_WAIT, async {
        while ctx.settings.generation.get() == before {
            ctx.settings.notify.notified().await;
        }
    })
    .await;
}

async fn set_name(ctx: &Ctx, params: &Value) -> Answer {
    let name = params
        .get("name")
        .and_then(Value::as_str)
        .ok_or_else(|| invalid("name is required"))?;
    if let Some(why) = text::refuse_name(name, view::NAME_NAME_MAX) {
        return Err(invalid(why));
    }
    let before = ctx.settings.generation.get();
    ctx.node.set_name(name);
    crate::events::wake();
    wait_settings(ctx, before).await;
    let applied = ctx.node.device_name().as_str() == name;
    let mut out = view::identity_json(ctx.node, &ctx.public_key);
    // The device session keeps its settings (snapshot.bin) when it applies
    // them; applied is what this service can see of that.
    out["persisted"] = json!(applied);
    Ok(out)
}

fn find_node(ctx: &Ctx, text: &str, whole: bool) -> Result<umsh_communicator::KnownNode, Refusal> {
    let lower = text.to_ascii_lowercase();
    if lower.len() < 2
        || lower.len() > 64
        || !lower.len().is_multiple_of(2)
        || !lower.bytes().all(|b| b.is_ascii_hexdigit())
    {
        return Err(invalid("node is 2 to 64 hex characters"));
    }
    if whole && lower.len() != 64 {
        return Err(invalid("a whole public key is 64 hex characters"));
    }
    let mut found = ctx
        .node
        .known_nodes()
        .into_iter()
        .filter(|node| view::key_hex(&node.key).starts_with(&lower));
    let first = found.next().ok_or_else(|| invalid("no node matches"))?;
    if found.next().is_some() {
        return Err(invalid("more than one node matches; give more of the key"));
    }
    Ok(first)
}

fn node(ctx: &Ctx, params: &Value) -> Answer {
    let text = params
        .get("node")
        .and_then(Value::as_str)
        .ok_or_else(|| invalid("node is required"))?;
    let found = find_node(ctx, text, false)?;
    Ok(view::node_json(&found, crate::time::mono_ms()))
}

fn node_remove(ctx: &Ctx, params: &Value) -> Answer {
    let text = params
        .get("node")
        .and_then(Value::as_str)
        .ok_or_else(|| invalid("node is required"))?;
    let found = find_node(ctx, text, true)?;
    let Some(peer) = found.peer else {
        // UMSHNO keeps heard nodes as its own cache and ages them itself;
        // only a saved contact is the reader's to forget.
        return Err(invalid("only a saved contact can be forgotten on UMSHNO"));
    };
    let before = view::node_json(&found, crate::time::mono_ms());
    ctx.node.forget_peer(peer);
    crate::events::wake();
    Ok(json!({ "removed": true, "persisted": true, "node": before }))
}

/// The channels held now, with the slot map brought in line with them.
pub fn held_now(ctx: &Ctx) -> Vec<umsh_communicator::HeldChannel> {
    let held = ctx.node.held_channels();
    ctx.slots.borrow_mut().reconcile(&held);
    held
}

/// The slot `params.channel` names, and the chat it maps to now.
fn slot(ctx: &Ctx, params: &Value) -> Result<(u8, umsh_communicator::HeldChannel), Refusal> {
    let slot = params
        .get("channel")
        .and_then(Value::as_u64)
        .filter(|&s| s < crate::slots::SLOTS as u64)
        .ok_or_else(|| invalid("channel is a slot, 0 to 7"))?;
    let held = held_now(ctx);
    let chat = ctx
        .slots
        .borrow()
        .chat_of(slot)
        .ok_or_else(|| invalid("no channel holds that slot"))?;
    let channel = held
        .into_iter()
        .find(|c| c.chat == chat)
        .ok_or_else(|| invalid("no channel holds that slot"))?;
    Ok((slot as u8, channel))
}

fn channel(ctx: &Ctx, params: &Value) -> Answer {
    let (slot, held) = slot(ctx, params)?;
    view::channel_json(ctx.node, &held, slot).ok_or_else(|| invalid("no channel holds that slot"))
}

fn channel_add(ctx: &Ctx, params: &Value) -> Answer {
    if params.get("key").is_some() {
        return Err(invalid(
            "a UMSH channel is joined by its name, or by a UMSH channel link in `invite`; \
             MeshCore keys are not UMSH keys",
        ));
    }
    let text = match (params.get("invite"), params.get("name")) {
        (Some(invite), _) => invite
            .as_str()
            .ok_or_else(|| invalid("invite is a string"))?
            .to_string(),
        (None, Some(name)) => {
            let name = name.as_str().ok_or_else(|| invalid("name is a string"))?;
            // UMSH derives a named channel's key from the name exactly as
            // given, ASCII-lowercased (umsh-crypto derive_named_channel_key):
            // nothing is added or taken away here, or the channel would be
            // another one (audit F-6). 31 bytes is RIFT's limit; UMSHNO's
            // store keeps 32.
            let name = name.trim();
            if name.is_empty() || name.len() > 31 || name.chars().any(char::is_control) {
                return Err(invalid("name is 1 to 31 bytes, no control characters"));
            }
            if !name.is_ascii() || name.contains(':') {
                return Err(invalid("a UMSH channel name is ASCII, with no ':'"));
            }
            name.to_string()
        }
        (None, None) => return Err(invalid("name or invite is required")),
    };
    // Capacity before anything is joined: a channel this API could not name
    // would be held and invisible (audit F-1).
    let before = held_now(ctx);
    if ctx.slots.borrow().free_slots() == 0 {
        return Err(Refusal::new(
            code::BUSY,
            format!(
                "all {} channel slots are in use; leave a channel first",
                crate::slots::SLOTS
            ),
        ));
    }
    match ctx.node.inspect_channel(&text) {
        ChannelEntry::Named | ChannelEntry::Private => {}
        ChannelEntry::Empty | ChannelEntry::Invalid | ChannelEntry::Partial { .. } => {
            return Err(invalid("not a channel name or a whole UMSH channel link"));
        }
    }
    let summary = ctx
        .node
        .add_channel(&text)
        .ok_or_else(|| Refusal::new(code::BUSY, "no room for another channel, or already held"))?;
    crate::events::wake();
    if before.iter().any(|h| h.chat == summary.id) {
        return Err(Refusal::new(
            code::INVALID_PARAMS,
            "that channel is joined already",
        ));
    }
    let held = held_now(ctx);
    let channel = held
        .iter()
        .find(|h| h.chat == summary.id)
        .ok_or_else(|| Refusal::new(code::BACKEND, "the channel did not stay"))?;
    let slot = ctx
        .slots
        .borrow()
        .slot_of(summary.id)
        .ok_or_else(|| Refusal::new(code::BUSY, "joined, but no channel slot was free"))?;
    view::channel_json(ctx.node, channel, slot)
        .ok_or_else(|| Refusal::new(code::BACKEND, "the channel did not stay"))
}

fn channel_remove(ctx: &Ctx, params: &Value) -> Answer {
    let (slot, held) = slot(ctx, params)?;
    let before = view::channel_json(ctx.node, &held, slot);
    ctx.node.leave_channel(held.chat);
    // The slot is freed now, so its next channel never meets this one's
    // messages under it.
    let after = held_now(ctx);
    crate::events::wake();
    // For a few seconds after a start UMSHNO's chats know the device's
    // channels by tag alone, until its task loop hands them the device
    // node's keys; a leave then returns before changing anything. Said,
    // not reported as done.
    if after.iter().any(|h| h.chat == held.chat) {
        return Err(Refusal::new(
            code::BUSY,
            "UMSHNO is still loading this channel; nothing was changed, try again in a few seconds",
        ));
    }
    Ok(json!({ "removed": true, "channel": slot, "key_forgotten": true, "was": before }))
}

fn messages(ctx: &Ctx, params: &Value) -> Answer {
    let limit = match params.get("limit") {
        None => 256,
        Some(v) => v
            .as_u64()
            .filter(|&n| (1..=1024).contains(&n))
            .ok_or_else(|| invalid("limit is 1 to 1024"))? as usize,
    };
    let held = held_now(ctx);
    let slots = ctx.slots.borrow();
    Ok(view::messages_json(
        ctx.node,
        limit,
        &view::ChannelIndex {
            slots: &slots,
            held: &held,
        },
    ))
}

fn transmit_refusal(ctx: &Ctx) -> Option<Refusal> {
    if ctx.shared.quiesced.get() || ctx.quiescing.get() {
        return Some(Refusal::new(code::BUSY, "the UMSHNO engine is stopping"));
    }
    if !ctx.shared.node_ready.get() {
        return Some(Refusal::new(
            code::BUSY,
            "the UMSHNO node is still starting",
        ));
    }
    let radio = ctx.shared.radio.borrow();
    if !radio.online {
        return Some(Refusal::new(
            code::BUSY,
            format!("the radio is not available ({})", ctx.shared.state_word()),
        ));
    }
    None
}

fn send(ctx: &Ctx, params: &Value) -> Answer {
    if let Some(id) = params.get("resend") {
        let others = ["to", "channel", "text", "via"];
        if others.iter().any(|k| params.get(*k).is_some()) {
            return Err(invalid("resend goes alone"));
        }
        let id = id
            .as_u64()
            .and_then(|v| u32::try_from(v).ok())
            .ok_or_else(|| invalid("resend is a message id"))?;
        if let Some(refusal) = transmit_refusal(ctx) {
            return Err(refusal);
        }
        let chat = find_message_chat(ctx, id).ok_or_else(|| invalid("no such message"))?;
        if !ctx.node.retry(chat, id) {
            return Err(invalid("that message cannot be sent again"));
        }
        crate::events::wake();
        return Ok(
            json!({ "accepted": true, "message_id": id, "resent": true, "ack_expected": true, "route": "auto" }),
        );
    }
    if params.get("via").is_some() {
        return Err(Refusal::new(
            code::UNSUPPORTED,
            "explicit routes are MeshCore's; the UMSHNO engine routes for itself",
        ));
    }
    let text = params
        .get("text")
        .and_then(Value::as_str)
        .ok_or_else(|| invalid("text is required"))?;
    if let Some(why) = text::refuse_outbound(text, view::TEXT_LIMIT) {
        return Err(invalid(why));
    }
    let chat = match (params.get("to"), params.get("channel")) {
        (Some(_), Some(_)) => return Err(invalid("give to or channel, not both")),
        (None, None) => return Err(invalid("give to or channel")),
        (Some(to), None) => {
            let to = to.as_str().ok_or_else(|| invalid("to is a public key"))?;
            // A direct conversation is with a whole key, never a prefix:
            // two nodes can share any prefix (ADR-020, T-Deck audit U-3).
            let key = view::key_from_hex(&to.to_ascii_lowercase())
                .ok_or_else(|| invalid("to is a whole public key, 64 hex characters"))?;
            direct_chat(ctx, &key)?
        }
        (None, Some(_)) => slot(ctx, params)?.1.chat,
    };
    if let Some(refusal) = transmit_refusal(ctx) {
        return Err(refusal);
    }
    // UMSHNO composes a message only once its device node has measured
    // what one frame carries; after a start that takes a moment.
    match ctx.node.max_body_len(chat) {
        None => {
            return Err(Refusal::new(
                code::BUSY,
                "UMSHNO has not yet measured what a frame carries; try again in a moment",
            ));
        }
        Some(limit) if text.len() > limit => {
            return Err(invalid(format!(
                "text is longer than UMSHNO carries here ({limit} bytes)"
            )));
        }
        Some(_) => {}
    }
    let sent = ctx.node.send(chat, text, None, false).ok_or_else(|| {
        Refusal::new(code::BACKEND, "the UMSHNO node had no room for the message")
    })?;
    crate::events::wake();
    let channel = params.get("channel").is_some();
    let mut out = json!({
        "accepted": true,
        "message_id": sent.id,
        "route": if channel { "flood" } else { "auto" },
        "ack_expected": !channel,
    });
    if channel {
        out["channel"] = params["channel"].clone();
    }
    Ok(out)
}

/// The direct chat with the node whose whole key is `key`, made if there is
/// none yet. The node has to be one this device knows: its key is all a
/// message needs, but a chat with a node nobody has heard would have
/// nothing to call it.
fn direct_chat(ctx: &Ctx, key: &[u8; 32]) -> Result<u32, Refusal> {
    let address = view::address(key);
    if let Some(chat) = ctx.node.find_direct_chat(&address) {
        return Ok(chat);
    }
    let known = ctx
        .node
        .known_nodes()
        .into_iter()
        .find(|node| &node.key == key)
        .ok_or_else(|| invalid("no node with that key is known here"))?;
    let member = ctx
        .node
        .known_member(&address)
        .ok_or_else(|| invalid("no node with that key is known here"))?;
    let name = known
        .alias
        .as_deref()
        .or(known.name.as_deref())
        .unwrap_or(&address[..4.min(address.len())])
        .to_string();
    ctx.node
        .direct_chat(&address, &name, &member.sender.avatar)
        .map(|summary| summary.id)
        .ok_or_else(|| Refusal::new(code::BUSY, "no room for another conversation"))
}

fn find_message_chat(ctx: &Ctx, id: u32) -> Option<u32> {
    let mut chats = umsh_ux_communicator::model::Chats::new();
    ctx.node.chats(&mut chats);
    chats
        .iter()
        .map(|summary| summary.id)
        .find(|&chat| ctx.node.message(chat, id).is_some())
}

fn advert(ctx: &Ctx, params: &Value) -> Answer {
    match params.get("zero_hop") {
        None | Some(Value::Bool(false)) => {}
        Some(Value::Bool(true)) => {
            return Err(Refusal::new(
                code::UNSUPPORTED,
                "a zero-hop advert is MeshCore's; UMSHNO adverts one way",
            ));
        }
        Some(_) => return Err(invalid("zero_hop is a boolean")),
    }
    if let Some(refusal) = transmit_refusal(ctx) {
        return Err(refusal);
    }
    if !umsh_ulcp_runtime::device_node::request_beacon(
        umsh_ulcp_runtime::device_node::BeaconTrigger::Button,
    ) {
        return Err(Refusal::new(
            code::BUSY,
            "an advert is already waiting to go",
        ));
    }
    Ok(json!({ "accepted": true, "route": "flood" }))
}

fn radio(ctx: &Ctx) -> Value {
    let settings = ctx.node.radio();
    let current = match settings.profile {
        umsh_ux_communicator::model::Profile::Vetted(index) => Some(index),
        umsh_ux_communicator::model::Profile::Custom => None,
    };
    let profiles: Vec<Value> = VETTED
        .iter()
        .enumerate()
        .map(|(index, p)| {
            json!({
                "index": index,
                "id": p.id,
                "name": p.name,
                "frequency_khz": p.freq_khz,
                "bandwidth_hz": p.bw_hz,
                "spreading_factor": p.sf,
                "coding_rate": p.cr_denom,
                "duty_limit": p.duty_limit,
                "allowed": crate::device::allowed_profile(&ctx.config, p),
            })
        })
        .collect();
    let mut out = json!({
        "settings": {
            "enabled": settings.enabled,
            "frequency_khz": settings.frequency_khz,
            "bandwidth_hz": settings.bandwidth_hz,
            "spreading_factor": settings.spreading_factor,
            "coding_rate": settings.coding_rate,
            "tx_power_dbm": settings.transmit_power,
        },
        "profiles": profiles,
        "region": {
            "frequency_khz_min": ctx.config.freq_khz_min,
            "frequency_khz_max": ctx.config.freq_khz_max,
            "tx_power_dbm_max": ctx.config.max_tx_power_dbm,
        },
    });
    if let Some(index) = current {
        out["settings"]["profile"] = json!(index);
        if let Some(p) = VETTED.get(index) {
            out["settings"]["profile_id"] = json!(p.id);
            out["settings"]["profile_name"] = json!(p.name);
        }
    }
    out
}

async fn set_radio(ctx: &Ctx, params: &Value) -> Answer {
    let profile = params.get("profile");
    let enabled = params.get("enabled");
    if profile.is_none() && enabled.is_none() {
        return Err(invalid("give profile or enabled"));
    }
    let index = match profile {
        None => None,
        Some(Value::String(id)) => Some(
            VETTED
                .iter()
                .position(|p| p.id == id)
                .ok_or_else(|| invalid("no vetted profile has that id"))?,
        ),
        Some(v) => Some(
            v.as_u64()
                .map(|n| n as usize)
                .filter(|&n| n < VETTED.len())
                .ok_or_else(|| invalid("profile is an index or an id"))?,
        ),
    };
    if let Some(index) = index
        && !crate::device::allowed_profile(&ctx.config, &VETTED[index])
    {
        return Err(Refusal::new(
            code::POLICY,
            format!(
                "{} is outside radiod's region ({}-{} kHz)",
                VETTED[index].name, ctx.config.freq_khz_min, ctx.config.freq_khz_max
            ),
        ));
    }
    let enabled = match enabled {
        None => None,
        Some(Value::Bool(on)) => Some(*on),
        Some(_) => return Err(invalid("enabled is a boolean")),
    };
    let before = ctx.settings.generation.get();
    if let Some(index) = index {
        ctx.node.set_profile(index);
    }
    if let Some(on) = enabled {
        ctx.node.set_radio_enabled(on);
    }
    crate::events::wake();
    wait_settings(ctx, before).await;
    Ok(radio(ctx))
}

/// Prepares this engine to be stopped for another: nothing more is taken
/// to transmit, the frames already queued go out or are given up, the
/// frame counters reach the disk, and the radio lease is handed back.
/// `counters_persisted: false` means the switch must not go ahead.
async fn quiesce(ctx: &Ctx) -> Answer {
    if ctx.quiescing.replace(true) {
        return Err(Refusal::new(code::BUSY, "already quiescing"));
    }
    ctx.shared
        .set_state(word::STOPPING, "quiescing: saving the frame counters");
    let flushed = tokio::time::timeout(
        QUIESCE_WAIT,
        umsh_ulcp_runtime::device_node::prepare_for_dfu(),
    )
    .await
    .is_ok_and(|r| r.is_ok());
    ctx.shared.quiesced.set(true);
    ctx.radio_wake.notify_one();
    let released = tokio::time::timeout(QUIESCE_WAIT, async {
        loop {
            if !ctx.shared.radio.borrow().lease_held {
                return;
            }
            tokio::time::sleep(Duration::from_millis(50)).await;
        }
    })
    .await
    .is_ok();
    ctx.quiescing.set(false);
    if !flushed {
        crate::log::error(format_args!(
            "quiesce: the frame counters could not be saved"
        ));
    }
    ctx.shared.set_state(
        word::STOPPING,
        if flushed {
            "quiesced: counters saved, the radio handed back"
        } else {
            "quiesce failed: the frame counters were not saved"
        },
    );
    Ok(json!({
        "quiesced": true,
        "counters_persisted": flushed,
        "lease_released": released,
    }))
}

fn resume(ctx: &Ctx) -> Answer {
    if !ctx.shared.quiesced.replace(false) {
        return Ok(json!({ "resumed": false }));
    }
    ctx.shared.set_state(
        word::WAITING_FOR_LEASE,
        "resumed: asking radiod for the radio",
    );
    ctx.radio_wake.notify_one();
    Ok(json!({ "resumed": true }))
}

/// [`serve`] over an owned path, for a spawned task.
pub async fn serve_owned(path: std::path::PathBuf, ctx: Rc<Ctx>) -> std::io::Result<()> {
    serve(&path, ctx).await
}
