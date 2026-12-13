//! What the mesh API says about UMSHNO's nodes, channels and messages: the
//! shapes of docs/api/mesh.md, filled from UMSHNO's own model and nothing
//! else (docs/services/UMSHNOD.md, "What the API carries").
//!
//! The rules are meshcored's. A value that is not known is absent, never a
//! zero. A node is named by its whole public key. And a field whose meaning
//! is MeshCore's is not filled with something UMSH has that looks similar:
//! UMSH has no path hash, no hop-hash route, no advert hop count and no
//! channel hash byte, so none of those is ever reported. UMSH's own facts
//! go under their own names (`address`, `verified`, `heard_hops`,
//! `channel_id`, `saved`).
//!
//! Copyright (c) 2026 PocketOS authors.
//! SPDX-License-Identifier: Apache-2.0

use serde_json::{Map, Value, json};
use umsh_communicator::{HeldChannel, KnownNode};
use umsh_ux_communicator::model::{ChatKind, Delivery, Direction, Message, Node as _};

use crate::device::Node;
use crate::phy::hex;
use crate::text;
use crate::time::mono_ms;

/// The longest name kept for a remote node, as meshcored's clients expect.
pub const NAME_MAX: usize = 48;
/// The longest text accepted by mesh.send, direct or on a channel. UMSH
/// itself carries more (a message goes in parts); 160 keeps one limit for
/// RIFT's composer whichever engine runs, and is said in `text_limit`.
pub const TEXT_LIMIT: usize = 160;
/// The longest text of a remote message this API emits.
pub const REMOTE_TEXT_MAX: usize = 4096;

/// MeshCore's node types, which RIFT reads: 1 chat, 2 repeater. UMSH says
/// whether a node forwards others' frames; that, and nothing else, decides.
const TYPE_CHAT: u8 = 1;
const TYPE_REPEATER: u8 = 2;

pub fn key_hex(key: &[u8; 32]) -> String {
    hex(key)
}

/// A whole key from 64 hex characters.
pub fn key_from_hex(text: &str) -> Option<[u8; 32]> {
    if text.len() != 64 {
        return None;
    }
    let bytes = crate::phy::unhex(text)?;
    bytes.try_into().ok()
}

/// A UMSH address (Base58 of the key) as the key.
pub fn key_from_address(address: &str) -> Option<[u8; 32]> {
    umsh_core::base58::decode(address.as_bytes()).ok()
}

pub fn address(key: &[u8; 32]) -> String {
    umsh_core::base58::encode(key)
        .iter()
        .map(|&b| char::from(b))
        .collect()
}

/// One node, in mesh.nodes' shape.
pub fn node_json(node: &KnownNode, now_mono: i64) -> Value {
    let mut out = Map::new();
    out.insert("public_key".into(), json!(key_hex(&node.key)));
    // The first byte, as meshcored reports it: a fact about the key, which
    // RIFT shows as a short tag. UMSH routes on no such byte.
    out.insert("node_hash".into(), json!(format!("{:02x}", node.key[0])));
    out.insert("address".into(), json!(address(&node.key)));
    let shown = node.alias.as_deref().or(node.name.as_deref());
    if let Some(name) = shown {
        out.insert("name".into(), json!(text::remote(name, NAME_MAX)));
    }
    out.insert(
        "type".into(),
        json!(if node.forwards {
            TYPE_REPEATER
        } else {
            TYPE_CHAT
        }),
    );
    out.insert("saved".into(), json!(node.peer.is_some()));
    out.insert("verified".into(), json!(node.verified));
    if let Some(ago) = node.heard_ago_s {
        out.insert(
            "last_heard_mono_ms".into(),
            json!(now_mono - i64::from(ago) * 1000),
        );
    }
    // The learned route back, as UMSH holds it: its repeater count. The
    // route itself is UMSH repeater hints, not MeshCore path hashes, so no
    // path_hex is reported.
    match node.route_repeaters {
        Some(repeaters) => {
            out.insert("path_known".into(), json!(true));
            out.insert("hops".into(), json!(repeaters));
            out.insert("direct".into(), json!(repeaters == 0));
        }
        None => {
            out.insert("path_known".into(), json!(false));
        }
    }
    // How many radio links the last frame heard from it crossed: UMSH's
    // own count, under its own name.
    if let Some(hops) = node.hops {
        out.insert("heard_hops".into(), json!(hops));
    }
    if let Some(rssi) = node.rssi_dbm {
        out.insert("last_rssi_dbm".into(), json!(rssi));
    }
    if let Some(snr) = node.snr_centibels {
        out.insert("last_snr_db".into(), json!(f64::from(snr) / 10.0));
    }
    Value::Object(out)
}

pub fn nodes_json(nodes: &[KnownNode]) -> Value {
    let now = mono_ms();
    let list: Vec<Value> = nodes.iter().map(|n| node_json(n, now)).collect();
    json!({ "count": list.len(), "nodes": list })
}

/// One channel, in mesh.channels' shape. `slot` is the channel's chat id,
/// which stays the same for as long as the channel is held and is never
/// reused for another (UMSHNO's store hands chat ids out once).
pub fn channel_json(node: &Node, channel: &HeldChannel) -> Option<Value> {
    let summary = node.chat(channel.chat)?;
    let mut out = Map::new();
    out.insert("channel".into(), json!(channel.chat));
    out.insert("name".into(), json!(text::remote(&summary.name, 31)));
    // UMSH's two-byte channel identifier, which every frame on the channel
    // carries in the clear: four hex characters. It is a hint, as
    // MeshCore's one byte is; it is not the key.
    out.insert(
        "channel_id".into(),
        json!(format!(
            "{:02x}{:02x}",
            channel.channel_id[0], channel.channel_id[1]
        )),
    );
    // The one-byte hint a client keys a channel conversation on, as
    // meshcored's `channel_hash` is: here the first byte of UMSH's own
    // channel identifier, never MeshCore's SHA-256 byte. `channel_id` above
    // has both.
    out.insert(
        "channel_hash".into(),
        json!(format!("{:02x}", channel.channel_id[0])),
    );
    if let ChatKind::Channel { access } = summary.kind {
        let access = match access {
            umsh_ux_communicator::model::ChannelAccess::Private => "private",
            umsh_ux_communicator::model::ChannelAccess::Named => "named",
            umsh_ux_communicator::model::ChannelAccess::Clear => "clear",
        };
        out.insert("access".into(), json!(access));
    }
    if channel.public {
        // UMSH's own well-known `public` channel, known by its key, which
        // UMSHNO compares: never by the name.
        out.insert("well_known".into(), json!("public"));
    }
    out.insert("text_limit".into(), json!(TEXT_LIMIT));
    out.insert("ack_expected".into(), json!(false));
    Some(Value::Object(out))
}

pub fn channels_json(node: &Node, channels: &[HeldChannel]) -> Value {
    let list: Vec<Value> = channels
        .iter()
        .filter_map(|channel| channel_json(node, channel))
        .collect();
    json!({
        "count": list.len(),
        "max": umsh_ux_communicator::model::MAX_CHATS,
        "persistent": true,
        "channels": list,
    })
}

/// The whole public key of the peer at the other end of direct chat `chat`.
pub fn chat_peer_key(node: &Node, chat: u32) -> Option<[u8; 32]> {
    let member = node.chat_member(chat)?;
    key_from_address(member.address.as_deref()?)
}

fn state_word(message: &Message, channel: bool) -> &'static str {
    if message.direction == Direction::Inbound {
        return "received";
    }
    match message.delivery {
        Delivery::Delivered => {
            if channel {
                "sent_flood"
            } else {
                "acked"
            }
        }
        // Heard repeated by a repeater: on a channel that is all UMSH can
        // ever say, and it is not a delivery to anyone.
        Delivery::Flooded => "sent_flood",
        Delivery::Unconfirmed => {
            if channel {
                "sent_flood"
            } else {
                "no_ack"
            }
        }
        Delivery::Undelivered => "failed",
        Delivery::Sending | Delivery::Sent | Delivery::Confirming => {
            if channel {
                "sent_flood"
            } else {
                "sent"
            }
        }
    }
}

/// One message, in mesh.messages' shape, or `None` when its chat is gone.
pub fn message_json(
    node: &Node,
    chat: u32,
    message: &Message,
    seen_mono: Option<i64>,
) -> Option<Value> {
    let summary = node.chat(chat)?;
    let channel = matches!(summary.kind, ChatKind::Channel { .. });
    let mut out = Map::new();
    out.insert("id".into(), json!(message.id));
    out.insert(
        "direction".into(),
        json!(if message.direction == Direction::Inbound {
            "in"
        } else {
            "out"
        }),
    );
    if channel {
        out.insert("kind".into(), json!("channel"));
        out.insert("channel".into(), json!(chat));
        out.insert(
            "channel_name".into(),
            json!(text::remote(&summary.name, 31)),
        );
        if let Some(held) = node.held_channels().iter().find(|c| c.chat == chat) {
            out.insert(
                "channel_hash".into(),
                json!(format!("{:02x}", held.channel_id[0])),
            );
            out.insert(
                "channel_id".into(),
                json!(format!(
                    "{:02x}{:02x}",
                    held.channel_id[0], held.channel_id[1]
                )),
            );
        }
        if message.direction == Direction::Inbound
            && let Some(sender) = &message.sender
        {
            // A claim inside the frame, as on MeshCore: the name the
            // sender gave, not an identity.
            out.insert(
                "sender_name".into(),
                json!(text::remote(&sender.name, NAME_MAX)),
            );
        }
    } else {
        out.insert("kind".into(), json!("direct"));
        let key = chat_peer_key(node, chat)?;
        out.insert("peer_public_key".into(), json!(key_hex(&key)));
        out.insert(
            "peer_name".into(),
            json!(text::remote(&summary.name, NAME_MAX)),
        );
    }
    out.insert(
        "text".into(),
        json!(text::remote(&message.text, REMOTE_TEXT_MAX)),
    );
    if let Some(time) = message.time {
        out.insert("timestamp".into(), json!(time));
    }
    if let Some(at) = seen_mono {
        out.insert("mono_ms".into(), json!(at));
    }
    out.insert("state".into(), json!(state_word(message, channel)));
    let ack_expected = !channel && message.direction == Direction::Outbound;
    out.insert("ack_expected".into(), json!(ack_expected));
    if message.direction == Direction::Inbound
        && let Some(details) = node.details(chat, message.id)
    {
        if let Some(rssi) = details.rssi {
            out.insert("rssi_dbm".into(), json!(rssi));
        }
        if let Some(snr) = details.snr {
            out.insert("snr_db".into(), json!(f64::from(snr) / 10.0));
        }
        if let Some(hops) = details.hops {
            out.insert("heard_hops".into(), json!(hops));
        }
    }
    if message.edited {
        out.insert("edited".into(), json!(true));
    }
    Some(Value::Object(out))
}

/// The newest `limit` messages over every chat, oldest first.
pub fn messages_json(node: &Node, limit: usize) -> Value {
    let mut chats = umsh_ux_communicator::model::Chats::new();
    node.chats(&mut chats);
    let mut all: Vec<(u32, Value)> = Vec::new();
    let mut total = 0usize;
    for summary in chats.iter() {
        let chat = summary.id;
        let rows = node.rows(chat);
        total += rows;
        // Only the newest `limit` of each chat can be among the newest
        // `limit` of all.
        for row in rows.saturating_sub(limit)..rows {
            let Some(message) = node.row_message(chat, row) else {
                continue;
            };
            if message.deleted {
                continue;
            }
            if let Some(value) = message_json(node, chat, &message, None) {
                all.push((message.id, value));
            }
        }
    }
    all.sort_by_key(|(id, _)| *id);
    let start = all.len().saturating_sub(limit);
    let list: Vec<Value> = all.drain(start..).map(|(_, v)| v).collect();
    json!({
        "count": list.len(),
        "total": total,
        "persistent": true,
        "messages": list,
    })
}

/// The node's identity, as mesh.identity reports it: never the private key.
pub fn identity_json(node: &Node, public_key: &[u8; 32]) -> Value {
    json!({
        "public_key": key_hex(public_key),
        "node_hash": format!("{:02x}", public_key[0]),
        "address": address(public_key),
        "name": text::remote(&node.device_name(), NAME_MAX),
        "name_source": "stored",
        "name_max": NAME_NAME_MAX,
    })
}

/// The most bytes a UMSHNO device name holds here.
pub const NAME_NAME_MAX: usize = 24;
