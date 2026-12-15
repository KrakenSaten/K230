/*
 * PacketShark's session summary (R1.1; docs/apps/PACKETSHARK.md §4f): what
 * a stopped capture amounts to, in a few lines on LIVE above its panels -
 * how long and why it stopped, how much of it was seen, who and what it
 * saw, what is worth a look, its marks, what it could not see, and what
 * SAVE writes (the capture and its session record) or wrote.
 *
 * Words from the model's figures alone: the same totals LIVE, the network
 * overview and NEARBY already show, and the lists the helper last sent. No
 * new protocol but the record's outcome (protocol 9). No verdict: findings
 * are counted and named as the overview names them, AIR draws none.
 *
 * Pure C, no LVGL (tests/psk_summary_test.c).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PSK_SUMMARY_H
#define PSK_SUMMARY_H

#include "psk_model.h"

#include <stdbool.h>
#include <stdint.h>

enum psk_sum_line {
    PSK_SUM_DURATION = 0, /* "04:13 · STOPPED BY YOU" */
    PSK_SUM_COVERAGE,     /* "NO LOSS COUNTED · 48 417 PACKETS" / "! 312 LOST (0.6%) · ..." */
    PSK_SUM_SEEN,         /* "14 DEVICES · 1 DHCP SERVER" / "6 NETWORKS · 12 DEVICES BY PSEUDONYM" */
    PSK_SUM_PORT,         /* PORT: "SW-ACCESS-12 · Gi1/0/14 · VLAN 20" / "NOTHING HEARD FROM A SWITCH IN 04:13 ..."; "" for AIR */
    PSK_SUM_FLOWS,        /* FLOW: "118 FLOWS · 14 HOSTS · 3.1 MB · PEAK 4.2 MBIT/S" / "NONE SEEN"; "" for AIR */
    PSK_SUM_FINDINGS,     /* "2 TO CHECK · 3 NOTES · 41 IN PACKETS" and the first two named */
    PSK_SUM_MARKS,        /* "2 MARKS · THE NEWEST AT 03:10" / "NONE" */
    PSK_SUM_LIMITS,       /* "SWITCH PORT VIEW · LOSS BEFORE CAPTURE NOT COUNTED · HEADERS ONLY" */
    PSK_SUM_RECORD,       /* "ON SAVE: THE CAPTURE (PCAPNG) AND THIS SUMMARY (JSON)" / "capture-...json · 17 KB" */
    PSK_SUM_LINES
};

/* What the model does not carry: the setup the capture was started with. */
struct psk_sum_setup {
    bool full;          /* stored bytes FULL */
    unsigned cfilter;   /* enum ppc_cfilter the capture was started with */
    bool simulated;     /* a synthetic or replayed source */
    /* R5: a saved capture reopened; ro is what its record said once the
     * file has been read (NULL until then). How it was seen comes from the
     * record, never from the replay, which loses nothing of a file. */
    bool reopened;
    const struct ppc_evt_reopened *ro;
};

struct psk_sum {
    char caption[PSK_SUM_LINES][16];  /* "DURATION", "COVERAGE", ... */
    char text[PSK_SUM_LINES][160];
    uint8_t sev[PSK_SUM_LINES];       /* enum psk_sev */
};

/* The lines of a stopped (or saving) capture. */
void psk_summary(const struct psk_model *m, const struct psk_sum_setup *s, struct psk_sum *out);

/* What became of a reopened capture's record (R5), as words: "RECORD READ
 * (SCHEMA 2)", "NO RECORD", "RECORD OF ANOTHER CAPTURE", ... */
const char *psk_reopen_record_text(unsigned rec, unsigned version, char *buf, size_t buflen);

/* Why a session record was not written, as a sentence in upper case. */
const char *psk_record_fail_text(const char *code);

#endif
