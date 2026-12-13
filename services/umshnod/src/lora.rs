//! UMSHNO's LoRa parameters in radiod's words: the conversions between the
//! `lora-phy` types UMSHNO's radio channel carries and the numbers
//! radio.configure takes (docs/api/radio.md).
//!
//! Copyright (c) 2026 PocketOS authors.
//! SPDX-License-Identifier: Apache-2.0

use lora_phy::mod_params::{Bandwidth, CodingRate, RadioError, SpreadingFactor};
use serde_json::{Value, json};
use umsh_radio_loraphy::DeviceSettings;

use crate::phy::PhyFixed;

pub fn sf(sf: SpreadingFactor) -> u8 {
    match sf {
        SpreadingFactor::_5 => 5,
        SpreadingFactor::_6 => 6,
        SpreadingFactor::_7 => 7,
        SpreadingFactor::_8 => 8,
        SpreadingFactor::_9 => 9,
        SpreadingFactor::_10 => 10,
        SpreadingFactor::_11 => 11,
        SpreadingFactor::_12 => 12,
    }
}

pub fn bw_hz(bw: Bandwidth) -> u32 {
    match bw {
        Bandwidth::_7KHz => 7_810,
        Bandwidth::_10KHz => 10_420,
        Bandwidth::_15KHz => 15_630,
        Bandwidth::_20KHz => 20_830,
        Bandwidth::_31KHz => 31_250,
        Bandwidth::_41KHz => 41_670,
        Bandwidth::_62KHz => 62_500,
        Bandwidth::_125KHz => 125_000,
        Bandwidth::_250KHz => 250_000,
        Bandwidth::_500KHz => 500_000,
    }
}

/// The coding-rate denominator: 5 for 4/5 through 8 for 4/8.
pub fn cr(cr: CodingRate) -> u8 {
    match cr {
        CodingRate::_4_5 => 5,
        CodingRate::_4_6 => 6,
        CodingRate::_4_7 => 7,
        CodingRate::_4_8 => 8,
    }
}

/// The one-byte sync word RadioLib (and so radiod) takes for an SX126x
/// register value, when the register is one RadioLib can write: RadioLib
/// writes `0xS4T4` for byte `0xST`. UMSH's `0x1424` is RadioLib's `0x12`,
/// the same private sync word MeshCore uses.
pub fn radiolib_sync_word(register: u16) -> Option<u8> {
    if register & 0x0F0F != 0x0404 {
        return None;
    }
    Some(((register >> 8) as u8 & 0xF0) | ((register as u8 & 0xF0) >> 4))
}

/// radio.configure's params for `settings`; `None` when radiod could not
/// be asked for them exactly.
pub fn configure_params(settings: &DeviceSettings, fixed: &PhyFixed) -> Option<Value> {
    let sync_word = radiolib_sync_word(fixed.sync_word)?;
    Some(json!({
        "frequency_mhz": f64::from(settings.freq_hz) / 1_000_000.0,
        "bandwidth_khz": f64::from(bw_hz(settings.bw)) / 1000.0,
        "spreading_factor": sf(settings.sf),
        "coding_rate": cr(settings.cr),
        "sync_word": sync_word,
        "preamble_length": fixed.preamble,
        "tx_power_dbm": settings.power_dbm,
        "crc": true,
    }))
}

/// A maximum-size frame's airtime at this modulation, in milliseconds: the
/// frame time UMSHNO's MAC is given before radiod has applied a profile.
pub fn max_frame_ms(sf: u8, bw_hz: u32, cr_denom: u8, preamble: u16) -> u32 {
    umsh_ulcp::airtime::lora_airtime_ms_with_preamble(
        sf,
        bw_hz,
        cr_denom,
        umsh_radio_loraphy::MAX_PAYLOAD,
        preamble,
    )
}

/// What a failed transmit is reported to UMSHNO's MAC as: the radio could
/// not send it. The MAC treats it as a frame lost on the medium.
pub fn radio_error() -> RadioError {
    RadioError::TransmitTimeout
}

/// A received frame's kind, from the UMSH packet header's type field, for
/// the activity feed. Read from the clear header alone: nothing is
/// decrypted or verified here, and a frame that is not UMSH is "other".
pub fn frame_kind(frame: &[u8]) -> &'static str {
    match umsh_core::PacketHeader::parse(frame) {
        Ok(header) => match header.packet_type() {
            umsh_core::PacketType::Broadcast => "broadcast",
            umsh_core::PacketType::MacAck => "ack",
            umsh_core::PacketType::Unicast | umsh_core::PacketType::UnicastAckReq => "unicast",
            umsh_core::PacketType::BlindUnicast | umsh_core::PacketType::BlindUnicastAckReq => {
                "blind_unicast"
            }
            umsh_core::PacketType::Multicast => "multicast",
            _ => "other",
        },
        Err(_) => "other",
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// UMSH's EU narrow plan, at the preamble UMSHNO transmits: a maximum
    /// frame is about 2.3 s (audit F-4), not the 800 ms stand-in.
    #[test]
    fn a_maximum_frame_on_the_eu_narrow_plan_is_about_2_3_s() {
        let ms = max_frame_ms(8, 62_500, 8, 32);
        assert!((2200..=2400).contains(&ms), "{ms}");
    }

    /// What UMSHNO's MAC reads once the PHY notes the modulation radiod
    /// applied: the airtime at that modulation, not the fallback it was
    /// given.
    #[test]
    fn the_mac_times_frames_at_the_modulation_noted() {
        use embassy_sync::blocking_mutex::raw::CriticalSectionRawMutex;
        use umsh_hal::Radio as _;
        static CH: umsh_radio_loraphy::Channels<CriticalSectionRawMutex, 4, 2> =
            umsh_radio_loraphy::Channels::new();
        let radio = umsh_radio_loraphy::LoraphyRadio::new(&CH, 800);
        assert_eq!(
            radio.t_frame_ms(),
            800,
            "the fallback until a profile is applied"
        );
        CH.note_modulation(8, 62_500, 8, 32);
        assert_eq!(radio.t_frame_ms(), max_frame_ms(8, 62_500, 8, 32));
        assert_eq!(radio.spreading_factor(), Some(8));
    }

    #[test]
    fn umsh_sync_word_is_radiolib_0x12() {
        assert_eq!(radiolib_sync_word(0x1424), Some(0x12));
        assert_eq!(radiolib_sync_word(0x3444), Some(0x34));
        assert_eq!(radiolib_sync_word(0x1234), None);
    }
}
