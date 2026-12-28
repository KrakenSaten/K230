/*
 * PacketShark AIR's words (protocol 8; docs/apps/packetshark/WIFI_MONITOR.md;
 * ADR-016 amendment 4): the channel plans setup offers, and the text of the
 * NEARBY page and of LIVE's line, from the model alone. No LVGL: tested on
 * the host (tests/psk_air_test.c).
 *
 * Stations are shown only by pseudonym, as "STA-3FA21C" (rule 24); a probe
 * request's names are never shown (rule 26).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PSK_AIR_H
#define PSK_AIR_H

#include "psk_model.h"

#include <stdbool.h>
#include <stddef.h>

/* The drivers whose monitor mode was verified on hardware: setup offers AIR
 * for an interface of one of these (the tuner checks again, rule 22). */
bool psk_air_driver_ok(const char *driver);
/* 1 for the tuner's monitor interface, psk-mon0, on a verified driver. Seen
 * by setup, no capture runs (setup shows only then), so a tuner killed
 * outright left it: setup offers it as the AIR adapter, and a capture on it
 * recovers the adapter, put back as the next wlanN when it ends (ADR-016
 * amendment 4, rule 27). */
bool psk_air_stale_monitor(const char *name, const char *driver);

/* The channel plans setup cycles through (rule 28). */
#define PSK_AIR_PLANS 9u
const char *psk_air_plan_label(unsigned i);
/* 0, or -1 for an index out of range. */
int psk_air_plan_of(unsigned i, struct ppc_air_plan *p);

/* LIVE's line, under NEARBY: "6 ACCESS POINTS · 12 STATIONS · CH 36".
 * Returns its severity (PSK_SEV_*): a tuner that failed or ended is a
 * warning. */
unsigned psk_air_summary(const struct psk_model *m, char *buf, size_t buflen);

/* The NEARBY page's four figures and their captions. */
#define PSK_AIR_CELLS 4u
const char *psk_air_cell_caption(unsigned i);
const char *psk_air_cell(const struct psk_model *m, unsigned i, char *buf, size_t buflen);
/* Its line under the figures: probes, joins, leaves, encrypted share. */
const char *psk_air_mix(const struct psk_model *m, char *buf, size_t buflen);
/* What the page can tell: the plan, how much of the time each channel was
 * listened to, the pseudonyms. */
const char *psk_air_note(const struct psk_model *m, char *buf, size_t buflen);

/* W2 (ADR-016 amendment 17). How well an access point is heard: "HEARD 61%",
 * "TOO SHORT TO TELL" under PSK_AIR_HEARD_MIN beacons due, "" on a
 * replay, whose listening time is not known. */
#define PSK_AIR_HEARD_MIN 10u
#define PSK_AIR_RETRY_MIN 100u /* data frames heard before a share of them is said */
const char *psk_air_heard(const struct psk_model *m, const struct ppc_evt_air_bss *b, char *buf, size_t buflen);
/* A fact's title, what else it can be, and what it is of: "EXAMPLE-NET · CH 1 TO CH 6". */
const char *psk_air_fact_title(unsigned kind);
const char *psk_air_fact_doubt(unsigned kind);
const char *psk_air_fact_what(const struct psk_model *m, const struct ppc_evt_air_fact *f, char *buf, size_t buflen);

/* An access point's two lines: "DOORS-LAB · CH 1 · WPA2/3", then
 * "-48 dBm · 2 STATIONS · 120 FRAMES"; a hidden one says so. */
void psk_air_bss_lines(const struct psk_model *m, unsigned i, char *l1, size_t n1, char *l2, size_t n2);
/* A station's two lines: "STA-3FA21C · RANDOMISED", then
 * "WITH DOORS-LAB · -60 dBm · 42 FRAMES". */
void psk_air_sta_lines(const struct psk_model *m, unsigned i, char *l1, size_t n1, char *l2, size_t n2);
/* A channel's line: "CH 36 · 5180 MHz · 149 FRAMES · 12% AIRTIME · 0.8 S LISTENED". */
void psk_air_ch_line(const struct psk_model *m, unsigned i, char *buf, size_t buflen);
/* The filter a row's tap sets in PACKETS: "host:<mac>". */
const char *psk_air_bss_filter(const struct psk_model *m, unsigned i);
const char *psk_air_sta_filter(const struct psk_model *m, unsigned i);
/* A pseudonym as shown ("STA-3FA21C"), or the MAC as written. */
const char *psk_air_name(const char *mac, char *buf, size_t buflen);

#endif
