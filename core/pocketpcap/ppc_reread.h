/*
 * A saved capture's session record, read back (R5, "reopen"; ADR-016
 * amendment 6, accepted 2026-12-02; docs/apps/packetshark/REOPEN.md).
 *
 * The record (ppc_report.h, schema `doors.packetshark.session`) is written
 * by the helper beside its capture. When a saved capture is reopened, the
 * helper - confined, never the shell - reads it back for what the packets
 * alone cannot say: how the capture was made (medium, interface, stored
 * bytes, when, why it stopped), how much of it was seen (losses, counted
 * only, held, what expired before SAVE) and how many marks it had. Only
 * those figures are taken; nothing of the record is passed on as text but
 * an interface name that is a plain one and a UTC time of a fixed form.
 *
 * A record is taken only when every rule holds: it is JSON of the schema,
 * of a version this build knows (1 to 5; version 1 has no loss scope, and
 * version 5 names its capture's format, which must be the file name's:
 * .pcapng or .pcap), and it names the capture it is beside. Anything else is said for what it is
 * and the capture opens without it. Whether it matches the file's packets
 * and size is the caller's to check (ppc_reread_matches).
 *
 * Pure C over cJSON; no file, clock or socket (tests/ppc_reread_test.c).
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PPC_REREAD_H
#define PPC_REREAD_H

#include "ppc_proto.h"

#include <stddef.h>
#include <stdint.h>

/* What became of the record. Part of protocol 10 (`reopened`). */
enum ppc_rr {
    PPC_RR_NONE = 0,  /* there is none beside the capture */
    PPC_RR_OK,        /* read, and it is the capture's */
    PPC_RR_BAD,       /* not JSON of the schema, or a field out of its form */
    PPC_RR_NEWER,     /* a schema version this build does not know */
    PPC_RR_OTHER,     /* it names another capture */
    PPC_RR_MISMATCH,  /* it names this one, but its packets or size are not the file's */
    PPC_RR_TOOLARGE,  /* larger than any record can be */
    PPC_RR_UNREADABLE,/* there, but not a file the helper may read */
    PPC_RR_COUNT
};

#define PPC_RR_KEEP_UNKNOWN 0xffu
#define PPC_RR_UNKNOWN 0xffu     /* cfilter, live, promisc: the record does not say */

struct ppc_reread {
    uint8_t status;          /* enum ppc_rr */
    uint8_t version;         /* schema_version, 0 when not read */
    uint8_t air;             /* medium "air" */
    uint8_t keep;            /* enum ppc_keep, or PPC_RR_KEEP_UNKNOWN */
    uint8_t losses_known;
    uint8_t stopped_by;      /* enum ppc_reason, PPC_REASON_NONE when not known */
    char iface[PPC_IFACE_MAX]; /* a plain name, or "" */
    uint8_t have_gw;         /* the device's own gateway then (records since protocol 19) */
    uint8_t gw[4];
    char started_utc[24];    /* "2026-12-01T10:00:00Z", or "" */
    char stopped_utc[24];    /* the same, or "" */
    uint64_t start_wall_s;   /* started_utc as seconds since 1970; 0 when not known */
    uint64_t stop_wall_s;
    uint8_t cfilter;         /* enum ppc_cfilter, or PPC_RR_UNKNOWN (audit H2) */
    uint8_t live;            /* 1 an interface, 0 a replay or the generator, or PPC_RR_UNKNOWN */
    uint8_t promisc;         /* 0, 1 or PPC_RR_UNKNOWN */
    uint64_t kernel_dropped; /* packets.kernel_dropped and interface_dropped, when live */
    uint64_t interface_dropped;
    uint64_t duration_ms;
    uint64_t frames_seen;
    uint64_t frames_lost;
    uint64_t counted_only;
    uint64_t held;
    uint64_t records_expired;
    uint64_t bytes_expired;
    uint64_t capture_packets;
    uint64_t capture_bytes;
    uint32_t marks;
};

/* Read a record of len bytes (not NUL-terminated) that should be the one of
 * capture `pcap` ("capture-X.pcapng" or "capture-X.pcap"). Fills out
 * (zeroed first) and returns its status. */
enum ppc_rr ppc_reread_parse(const char *buf, size_t len, const char *pcap, struct ppc_reread *out);
/* Whether the record's packets and size are the file's as read. Sets
 * PPC_RR_MISMATCH when not; 1 when they are. */
int ppc_reread_matches(struct ppc_reread *r, uint64_t packets, uint64_t bytes);
/* The status's word in protocol 10: "none", "ok", "bad", "newer", "other",
 * "mismatch", "toolarge", "unreadable". */
const char *ppc_rr_name(unsigned status);
/* "YYYY-MM-DDTHH:MM:SSZ" as seconds since 1970, or 0 when it is not one. */
uint64_t ppc_utc_seconds(const char *utc);
int ppc_rr_parse(const char *word);

#endif
