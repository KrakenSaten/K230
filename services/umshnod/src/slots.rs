//! The channel slots this service reports: a small, stable number per
//! channel held, as `mesh.channels` names a channel (docs/api/mesh.md, "The
//! slot is the identity, not the position") and as RIFT keeps it (0 to 7,
//! `RIFT_MAX_CHANNELS`).
//!
//! UMSHNO names a channel by its chat id, which its store hands out once and
//! never reuses, reserved in blocks of 64 per mount: after a restart the next
//! channel joined is chat 64, then 128, ... (audit F-1). Those ids are kept
//! here, inside the service; what leaves is the slot. The map is persisted
//! (`channel-slots.v1`), so a channel keeps its slot across restarts, and so
//! do RIFT's conversation keys built on it.
//!
//! - A channel held and not mapped takes a free slot: one never used if there
//!   is one, else the one freed longest ago, so a slot is not handed to a new
//!   channel while a free one has a cleaner past.
//! - A slot whose chat is no longer held (left), or now holds a different
//!   channel identifier, is freed. Messages of a chat with no slot are not
//!   reported as a channel's (`unlisted`), so a left channel's history is
//!   never shown under the channel that takes its slot next.
//! - More channels held than slots: the rest are reported as `unlisted`,
//!   never dropped or truncated, and joining another is refused before
//!   anything is joined.
//!
//! Copyright (c) 2026 PocketOS authors.
//! SPDX-License-Identifier: Apache-2.0

use std::fs;
use std::io::Write as _;
use std::path::{Path, PathBuf};

use umsh_communicator::HeldChannel;

/// The slots a client has: RIFT's `RIFT_MAX_CHANNELS`.
pub const SLOTS: usize = 8;
const FILE: &str = "channel-slots.v1";

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Slot {
    /// Free since `freed` (0: never used).
    Free {
        freed: u64,
    },
    Used {
        chat: u32,
        channel_id: [u8; 2],
    },
}

#[derive(Debug)]
pub struct SlotMap {
    path: PathBuf,
    slots: [Slot; SLOTS],
    /// Orders frees, for "freed longest ago".
    seq: u64,
    /// Held channels that have no slot, by chat id.
    unlisted: Vec<u32>,
    /// The last write of the file failed; the map in memory is the one in use.
    pub persist_failed: bool,
}

impl SlotMap {
    /// The map kept in `dir`, or an empty one. A file that cannot be read is
    /// logged and left as it is; the map is then rebuilt from the channels
    /// held, in chat order, and written beside it only when it changes.
    pub fn load(dir: &Path) -> Self {
        let path = dir.join(FILE);
        let mut map = Self {
            path,
            slots: [Slot::Free { freed: 0 }; SLOTS],
            seq: 0,
            unlisted: Vec::new(),
            persist_failed: false,
        };
        let Ok(text) = fs::read_to_string(&map.path) else {
            return map;
        };
        for line in text
            .lines()
            .map(str::trim)
            .filter(|l| !l.is_empty() && !l.starts_with('#'))
        {
            if !map.parse_line(line) {
                crate::log::warn(format_args!(
                    "{}: a line this build does not read: {line}",
                    FILE
                ));
            }
        }
        map
    }

    fn parse_line(&mut self, line: &str) -> bool {
        let words: Vec<&str> = line.split_whitespace().collect();
        match words.as_slice() {
            ["seq", n] => n.parse().map(|n| self.seq = n).is_ok(),
            ["used", slot, chat, id] => {
                let (Ok(slot), Ok(chat)) = (slot.parse::<usize>(), chat.parse::<u32>()) else {
                    return false;
                };
                let Some(id) = parse_id(id) else { return false };
                if slot >= SLOTS || self.slot_of(chat).is_some() {
                    return false;
                }
                self.slots[slot] = Slot::Used {
                    chat,
                    channel_id: id,
                };
                true
            }
            ["free", slot, freed] => {
                let (Ok(slot), Ok(freed)) = (slot.parse::<usize>(), freed.parse::<u64>()) else {
                    return false;
                };
                if slot >= SLOTS {
                    return false;
                }
                self.slots[slot] = Slot::Free { freed };
                true
            }
            _ => false,
        }
    }

    pub fn slot_of(&self, chat: u32) -> Option<u8> {
        self.slots
            .iter()
            .position(|s| matches!(s, Slot::Used { chat: c, .. } if *c == chat))
            .map(|i| i as u8)
    }

    pub fn chat_of(&self, slot: u64) -> Option<u32> {
        match self.slots.get(usize::try_from(slot).ok()?)? {
            Slot::Used { chat, .. } => Some(*chat),
            Slot::Free { .. } => None,
        }
    }

    pub fn free_slots(&self) -> usize {
        self.slots
            .iter()
            .filter(|s| matches!(s, Slot::Free { .. }))
            .count()
    }

    /// Held channels with no slot, by chat id.
    pub fn unlisted(&self) -> &[u32] {
        &self.unlisted
    }

    /// Brings the map in line with the channels held now; writes it when it
    /// changed. Returns whether it changed.
    pub fn reconcile(&mut self, held: &[HeldChannel]) -> bool {
        let before = self.slots;
        for slot in &mut self.slots {
            if let Slot::Used { chat, channel_id } = *slot {
                let still = held
                    .iter()
                    .any(|h| h.chat == chat && h.channel_id == channel_id);
                if !still {
                    self.seq += 1;
                    *slot = Slot::Free { freed: self.seq };
                }
            }
        }
        let mut order: Vec<&HeldChannel> = held.iter().collect();
        order.sort_by_key(|h| h.chat);
        self.unlisted.clear();
        for h in order {
            if self.slot_of(h.chat).is_some() {
                continue;
            }
            let pick = self
                .slots
                .iter()
                .enumerate()
                .filter_map(|(i, s)| match s {
                    Slot::Free { freed } => Some((*freed, i)),
                    Slot::Used { .. } => None,
                })
                .min();
            match pick {
                Some((_, i)) => {
                    self.slots[i] = Slot::Used {
                        chat: h.chat,
                        channel_id: h.channel_id,
                    };
                }
                None => self.unlisted.push(h.chat),
            }
        }
        let changed = before != self.slots;
        if changed {
            match self.write() {
                Ok(()) => self.persist_failed = false,
                Err(error) => {
                    self.persist_failed = true;
                    crate::log::error(format_args!(
                        "{} could not be written ({error}); channel slots hold for this run only",
                        FILE
                    ));
                }
            }
        }
        changed
    }

    fn write(&self) -> std::io::Result<()> {
        let mut text = String::from("# umshnod channel slots: slot -> UMSHNO chat (ADR-020)\n");
        text.push_str(&format!("seq {}\n", self.seq));
        for (i, slot) in self.slots.iter().enumerate() {
            match slot {
                Slot::Used { chat, channel_id } => text.push_str(&format!(
                    "used {i} {chat} {:02x}{:02x}\n",
                    channel_id[0], channel_id[1]
                )),
                Slot::Free { freed } => text.push_str(&format!("free {i} {freed}\n")),
            }
        }
        let staged = self.path.with_extension("v1.new");
        {
            let mut file = fs::File::create(&staged)?;
            file.write_all(text.as_bytes())?;
            file.sync_all()?;
        }
        fs::rename(&staged, &self.path)?;
        if let Some(dir) = self.path.parent() {
            crate::device::sync_dir(dir);
        }
        Ok(())
    }
}

fn parse_id(text: &str) -> Option<[u8; 2]> {
    let bytes = crate::phy::unhex(text)?;
    bytes.try_into().ok()
}

#[cfg(test)]
mod tests {
    use super::*;

    fn held(chat: u32, id: u8) -> HeldChannel {
        HeldChannel {
            chat,
            channel_id: [id, 0x5a],
            public: chat == 0,
        }
    }

    fn dir(name: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("umshnod-slots-{name}-{}", std::process::id()));
        let _ = fs::remove_dir_all(&d);
        fs::create_dir_all(&d).unwrap();
        d
    }

    #[test]
    fn first_run_keeps_chat_order_and_slots_survive_a_restart() {
        let d = dir("restart");
        let mut map = SlotMap::load(&d);
        map.reconcile(&[held(0, 1), held(1, 2), held(2, 3)]);
        assert_eq!(
            (map.slot_of(0), map.slot_of(1), map.slot_of(2)),
            (Some(0), Some(1), Some(2))
        );
        // A restart: the next channel is chat 64, then 128 (UMSHNO's blocks).
        let mut map = SlotMap::load(&d);
        map.reconcile(&[held(0, 1), held(1, 2), held(2, 3), held(64, 4)]);
        assert_eq!(map.slot_of(64), Some(3));
        assert_eq!(
            map.slot_of(2),
            Some(2),
            "a channel keeps its slot across restarts"
        );
        let mut map = SlotMap::load(&d);
        map.reconcile(&[
            held(0, 1),
            held(1, 2),
            held(2, 3),
            held(64, 4),
            held(128, 5),
        ]);
        assert_eq!(map.slot_of(128), Some(4));
        assert_eq!(map.chat_of(4), Some(128));
    }

    #[test]
    fn a_freed_slot_is_reused_last_and_never_carries_the_old_chat() {
        let d = dir("reuse");
        let mut map = SlotMap::load(&d);
        map.reconcile(&[held(0, 1), held(1, 2), held(2, 3)]);
        // Leave chat 2: its slot is freed, and a never-used one is preferred.
        map.reconcile(&[held(0, 1), held(1, 2)]);
        assert_eq!(map.slot_of(2), None);
        map.reconcile(&[held(0, 1), held(1, 2), held(64, 9)]);
        assert_eq!(map.slot_of(64), Some(3), "a never-used slot first");
        assert_eq!(map.chat_of(2), None);
    }

    #[test]
    fn a_different_channel_under_a_mapped_chat_id_is_not_the_same_channel() {
        let d = dir("identity");
        let mut map = SlotMap::load(&d);
        map.reconcile(&[held(5, 1)]);
        map.reconcile(&[held(5, 7)]);
        assert_eq!(
            map.slot_of(5),
            Some(1),
            "re-slotted, not kept under the old identity"
        );
        assert_eq!(map.chat_of(0), None);
    }

    #[test]
    fn past_capacity_channels_are_unlisted_not_dropped() {
        let d = dir("full");
        let mut map = SlotMap::load(&d);
        let many: Vec<HeldChannel> = (0..10).map(|i| held(i * 64, i as u8)).collect();
        map.reconcile(&many);
        assert_eq!(map.free_slots(), 0);
        assert_eq!(map.unlisted(), &[512, 576]);
    }

    #[test]
    fn an_unreadable_line_is_skipped_and_the_rest_kept() {
        let d = dir("bad");
        fs::write(
            d.join(FILE),
            "seq 3\nused 0 0 0101\nused 9 1 0202\nnonsense\nfree 1 2\n",
        )
        .unwrap();
        let map = SlotMap::load(&d);
        assert_eq!(map.slot_of(0), Some(0));
        assert_eq!(map.slot_of(1), None);
    }
}
