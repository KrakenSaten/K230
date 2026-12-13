//! The node's events, turned into the mesh API's: one task that hands the
//! chat node what its device session sent (`pump`), takes the node's own
//! events off its queue, and tells subscribers.
//!
//! It runs when the node says events are waiting (the chat task's notify
//! hook, [`wake`]), at the node's own next deadline, and otherwise at most
//! every [`IDLE`]: no busy poll. Node and channel lists are compared with
//! what was last announced, at most once per [`DIFF_GAP`], so a burst of
//! peer changes costs one pass rather than one per change.
//!
//! Copyright (c) 2026 PocketOS authors.
//! SPDX-License-Identifier: Apache-2.0

use std::cell::RefCell;
use std::collections::{BTreeMap, BTreeSet};
use std::rc::Rc;
use std::sync::OnceLock;
use std::time::Duration;

use serde_json::{Value, json};
use tokio::sync::Notify;
use tokio::time::Instant;
use umsh_ux_communicator::model::{Node as _, NodeEvent};

use crate::device::Node;
use crate::slots::SlotMap;
use crate::state::Shared;
use crate::time::mono_ms;
use crate::view;

/// The longest the loop sleeps with nothing to do.
const IDLE: Duration = Duration::from_millis(250);
/// The shortest gap between two comparisons of the node or channel lists.
const DIFF_GAP: Duration = Duration::from_millis(500);

fn notify() -> &'static Notify {
    static WAKE: OnceLock<Notify> = OnceLock::new();
    WAKE.get_or_init(Notify::new)
}

/// The chat node has events waiting: run the loop now.
pub fn wake() {
    notify().notify_one();
}

/// What the loop last announced, to tell a change from a repeat.
#[derive(Default)]
struct Announced {
    nodes: BTreeMap<[u8; 32], Value>,
    /// By (chat, slot): a channel moved to another slot is one removed and
    /// one added.
    channels: BTreeMap<(u32, u8), Value>,
    primed: bool,
}

/// Settings outcomes, for a request that waits on one (mesh.set_name).
#[derive(Default)]
pub struct SettingsWatch {
    pub generation: std::cell::Cell<u64>,
    pub notify: Notify,
}

pub async fn run(
    node: &'static Node,
    shared: Rc<Shared>,
    settings: Rc<SettingsWatch>,
    slots: Rc<RefCell<SlotMap>>,
) {
    let mut announced = Announced::default();
    let mut nodes_dirty = true;
    let mut channels_dirty = true;
    let mut next_diff = Instant::now();
    loop {
        node.pump();
        if !shared.node_ready.get() && node.started() && node.primed() {
            shared.node_started();
        }
        while let Some(event) = node.next_event() {
            match event {
                NodeEvent::Arrived { chat, message }
                | NodeEvent::MessageChanged { chat, message }
                | NodeEvent::Settled { chat, message } => {
                    let held = node.held_channels();
                    slots.borrow_mut().reconcile(&held);
                    let index_slots = slots.borrow();
                    let index = view::ChannelIndex {
                        slots: &index_slots,
                        held: &held,
                    };
                    if let Some(found) = node.message(chat, message)
                        && let Some(value) =
                            view::message_json(node, chat, &found, Some(mono_ms()), &index)
                    {
                        shared
                            .hub
                            .broadcast("mesh.message", json!({ "message": value }));
                    }
                    if matches!(event, NodeEvent::Arrived { .. }) {
                        // A message is also a node heard.
                        nodes_dirty = true;
                    }
                }
                NodeEvent::ChatChanged(_) | NodeEvent::ChatRemoved(_) => channels_dirty = true,
                NodeEvent::PeerChanged(_)
                | NodeEvent::PeerRemoved(_)
                | NodeEvent::IdentitiesLearned
                | NodeEvent::RouteChanged(_) => nodes_dirty = true,
                NodeEvent::SettingsChanged | NodeEvent::SettingRefused(_) => {
                    settings.generation.set(settings.generation.get() + 1);
                    settings.notify.notify_waiters();
                }
                NodeEvent::Resync => {
                    nodes_dirty = true;
                    channels_dirty = true;
                }
                _ => {}
            }
        }
        if (nodes_dirty || channels_dirty) && Instant::now() >= next_diff && node.started() {
            if nodes_dirty {
                diff_nodes(node, &shared, &mut announced);
                nodes_dirty = false;
            }
            if channels_dirty {
                diff_channels(node, &shared, &mut announced, &slots);
                channels_dirty = false;
            }
            announced.primed = true;
            next_diff = Instant::now() + DIFF_GAP;
        }
        let mut sleep = IDLE;
        if nodes_dirty || channels_dirty {
            sleep = sleep.min(next_diff.saturating_duration_since(Instant::now()));
        }
        if let Some(at) = node.next_deadline() {
            let now = embassy_time::Instant::now().as_millis();
            sleep = sleep.min(Duration::from_millis(at.saturating_sub(now)));
        }
        tokio::select! {
            () = notify().notified() => {}
            () = tokio::time::sleep(sleep) => {}
        }
    }
}

fn diff_nodes(node: &Node, shared: &Shared, announced: &mut Announced) {
    let now = mono_ms();
    let current: BTreeMap<[u8; 32], Value> = node
        .known_nodes()
        .iter()
        .map(|known| (known.key, view::node_json(known, now)))
        .collect();
    if announced.primed {
        for (key, value) in &current {
            match announced.nodes.get(key) {
                None => shared.hub.broadcast(
                    "mesh.node",
                    json!({ "reason": "discovered", "node": value }),
                ),
                Some(before) if differs(before, value) => shared
                    .hub
                    .broadcast("mesh.node", json!({ "reason": "changed", "node": value })),
                Some(_) => {}
            }
        }
        let gone: BTreeSet<&[u8; 32]> = announced
            .nodes
            .keys()
            .filter(|key| !current.contains_key(*key))
            .collect();
        for key in gone {
            if let Some(before) = announced.nodes.get(key) {
                shared
                    .hub
                    .broadcast("mesh.node", json!({ "reason": "removed", "node": before }));
            }
        }
    }
    announced.nodes = current;
}

/// Two node shapes differ in something other than the time they were last
/// heard, which moves on its own (now - ago) and is not news.
fn differs(a: &Value, b: &Value) -> bool {
    let strip = |v: &Value| {
        let mut v = v.clone();
        if let Some(map) = v.as_object_mut() {
            map.remove("last_heard_mono_ms");
        }
        v
    };
    strip(a) != strip(b)
        || (a
            .get("last_heard_mono_ms")
            .and_then(Value::as_i64)
            .unwrap_or(0)
            - b.get("last_heard_mono_ms")
                .and_then(Value::as_i64)
                .unwrap_or(0))
        .abs()
            > 2000
}

fn diff_channels(
    node: &Node,
    shared: &Shared,
    announced: &mut Announced,
    slots: &RefCell<SlotMap>,
) {
    let held = node.held_channels();
    slots.borrow_mut().reconcile(&held);
    let slots = slots.borrow();
    let current: BTreeMap<(u32, u8), Value> = held
        .iter()
        .filter_map(|h| {
            let slot = slots.slot_of(h.chat)?;
            Some(((h.chat, slot), view::channel_json(node, h, slot)?))
        })
        .collect();
    if announced.primed {
        for (chat, value) in &current {
            if !announced.channels.contains_key(chat) {
                shared.hub.broadcast(
                    "mesh.channel",
                    json!({ "reason": "added", "channel": value }),
                );
            }
        }
        for (chat, value) in &announced.channels {
            if !current.contains_key(chat) {
                shared.hub.broadcast(
                    "mesh.channel",
                    json!({ "reason": "removed", "channel": value }),
                );
            }
        }
    }
    announced.channels = current;
}
